#include "FmDxService.h"
#include "AudioPlayer.h"
#include "OwrxService.h"
#include "WiFiManager.h"
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_transport.h>
#include <esp_transport_ssl.h>
#include <esp_transport_tcp.h>
#include <esp_transport_ws.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <time.h>

namespace {
constexpr size_t MAX_SERVERS = 600;
constexpr size_t BODY_LIMIT = 768 * 1024;
constexpr uint32_t CATALOG_CACHE_MS = 30 * 60 * 1000;
portMUX_TYPE stateLock = portMUX_INITIALIZER_UNLOCKED;
FmDxSnapshot state;
FmDxServer *servers = nullptr;
uint32_t requestRevision = 0, tuneAt = 0, requestedFrequency = 0;
bool loadCatalog = false;
TaskHandle_t task = nullptr;

void Status(const char *text) {
    static char previous[64] = {};
    if (strcmp(previous, text)) {
        strlcpy(previous, text, sizeof(previous));
        Serial.printf("[FM-DX] %s\n", text);
    }
    portENTER_CRITICAL(&stateLock);
    strlcpy(state.status, text, sizeof(state.status));
    portEXIT_CRITICAL(&stateLock);
}

struct Socket {
    esp_transport_handle_t parent = nullptr, ws = nullptr;
    // Buffers remain valid for the lifetime of the transport.
    char host[160] = {}, path[224] = {};
    void Close() {
        if (ws) { esp_transport_close(ws); esp_transport_destroy(ws); ws = nullptr; }
        if (parent) { esp_transport_destroy(parent); parent = nullptr; }
    }
    bool Open(const char *url, const char *endpoint) {
        Serial.printf("[FM-DX] Open %s%s\n", url, endpoint);
        Close();
        bool secure = strncmp(url, "https://", 8) == 0;
        if (!secure && strncmp(url, "http://", 7) != 0) return false;
        const char *authority = url + (secure ? 8 : 7);
        const char *slash = strchr(authority, '/');
        size_t length = slash ? size_t(slash - authority) : strlen(authority);
        if (!length || length >= sizeof(host) || memchr(authority, '@', length)) return false;
        memcpy(host, authority, length); host[length] = 0;
        int port = secure ? 443 : 80;
        char *colon = strchr(host, ':');
        if (colon) { *colon++ = 0; port = atoi(colon); if (port < 1 || port > 65535) return false; }
        strlcpy(path, slash ? slash : "", sizeof(path));
        size_t n = strlen(path);
        while (n && path[n - 1] == '/') path[--n] = 0;
        if (n + strlen(endpoint) >= sizeof(path)) return false;
        strlcat(path, endpoint, sizeof(path));
        parent = secure ? esp_transport_ssl_init() : esp_transport_tcp_init();
        if (!parent) return false;
        if (secure) esp_transport_ssl_crt_bundle_attach(parent, esp_crt_bundle_attach);
        ws = esp_transport_ws_init(parent);
        if (!ws) { Close(); return false; }
        esp_transport_ws_set_path(ws, path);
        esp_transport_ws_set_user_agent(ws, "Waveshare-FMDX/1.0");
        if (esp_transport_connect(ws, host, port, 5000) < 0) {
            Serial.printf("[FM-DX] %s upgrade failed: HTTP %d\n", endpoint,
                          esp_transport_ws_get_upgrade_request_status(ws));
            Close(); return false;
        }
        Serial.printf("[FM-DX] %s connected\n", endpoint);
        return true;
    }
    bool Text(const char *text) {
        // IDF 5.5 masks the payload IN PLACE despite its const char* signature.
        // A string literal is in flash and would cause StoreProhibited/reset.
        char writable[256];
        const size_t length = strlen(text);
        if (length >= sizeof(writable)) return false;
        memcpy(writable, text, length);
        return ws && esp_transport_ws_send_raw(ws,
            static_cast<ws_transport_opcodes_t>(WS_TRANSPORT_OPCODES_TEXT | WS_TRANSPORT_OPCODES_FIN),
            writable, length, 500) == static_cast<int>(length);
    }
};

void ParseStatus(const char *data, size_t length) {
    cJSON *root = cJSON_ParseWithLength(data, length);
    if (!root) return;
    const cJSON *freq = cJSON_GetObjectItemCaseSensitive(root, "freq");
    const cJSON *sig = cJSON_GetObjectItemCaseSensitive(root, "sig");
    const cJSON *ps = cJSON_GetObjectItemCaseSensitive(root, "ps");
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(root, "st");
    double mhz = cJSON_IsString(freq) ? atof(freq->valuestring) :
                 cJSON_IsNumber(freq) ? freq->valuedouble : 0;
    portENTER_CRITICAL(&stateLock);
    if (std::isfinite(mhz) && mhz >= 65 && mhz <= 108) {
        state.frequencyKhz = lround(mhz * 1000);
        state.haveFrequency = true;
    }
    if (cJSON_IsNumber(sig) && std::isfinite(sig->valuedouble)) state.signalDbf = sig->valuedouble;
    if (cJSON_IsString(ps)) strlcpy(state.station, ps->valuestring, sizeof(state.station));
    if (cJSON_IsBool(st)) state.stereo = cJSON_IsTrue(st);
    portEXIT_CRITICAL(&stateLock);
    cJSON_Delete(root);
}

// The API body lives in PSRAM. Parse one entry at a time: parsing the entire
// 500+ server catalogue into a cJSON tree would exhaust internal heap.
struct Body { char *data; size_t used = 0; bool overflow = false; };
esp_err_t HttpEvent(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA || event->data_len <= 0) return ESP_OK;
    Body *body = static_cast<Body *>(event->user_data);
    if (body->used + event->data_len >= BODY_LIMIT) { body->overflow = true; return ESP_FAIL; }
    memcpy(body->data + body->used, event->data, event->data_len);
    body->used += event->data_len; body->data[body->used] = 0;
    return ESP_OK;
}

bool ReadDirectory(FmDxServer *out, uint16_t &count) {
    Body body{static_cast<char *>(heap_caps_malloc(BODY_LIMIT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))};
    if (!body.data) return false;
    body.data[0] = 0;
    esp_http_client_config_t config = {};
    config.url = "https://servers.fmdx.org/api/";
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.timeout_ms = 20000;
    config.buffer_size = 1024;
    config.disable_auto_redirect = true;
    config.event_handler = HttpEvent; config.user_data = &body;
    config.user_agent = "Waveshare-FMDX/1.0";
    auto http = esp_http_client_init(&config);
    esp_err_t result = http ? esp_http_client_perform(http) : ESP_FAIL;
    int code = http ? esp_http_client_get_status_code(http) : 0;
    if (http) esp_http_client_cleanup(http);
    bool valid = result == ESP_OK && code == 200 && !body.overflow;
    char *array = valid ? strstr(body.data, "\"dataset\"") : nullptr;
    array = array ? strchr(array, '[') : nullptr;
    count = 1;
    bool ended = false, quoted = false, escaped = false;
    unsigned depth = 0;
    char *start = nullptr;
    if (array) for (char *p = array + 1; *p; ++p) {
        if (quoted) {
            if (escaped) escaped = false;
            else if (*p == '\\') escaped = true;
            else if (*p == '"') quoted = false;
            continue;
        }
        if (*p == '"') { quoted = true; continue; }
        if (*p == '{') { if (!depth) start = p; ++depth; }
        else if (*p == '}' && depth && --depth == 0 && start) {
            const size_t len = p - start + 1;
            cJSON *row = len < 16384 ? cJSON_ParseWithLength(start, len) : nullptr;
            auto url = cJSON_GetObjectItemCaseSensitive(row, "url");
            auto name = cJSON_GetObjectItemCaseSensitive(row, "name");
            auto status = cJSON_GetObjectItemCaseSensitive(row, "status");
            if (count < MAX_SERVERS && cJSON_IsNumber(status) && status->valueint == 1 &&
                cJSON_IsString(url) && cJSON_IsString(name) &&
                strlen(url->valuestring) < sizeof(out[0].url) &&
                (!strncmp(url->valuestring, "https://", 8) || !strncmp(url->valuestring, "http://", 7))) {
                // Own receiver is already permanently first.
                if (!strstr(url->valuestring, "kilohertz")) {
                    strlcpy(out[count].url, url->valuestring, sizeof(out[count].url));
                    strlcpy(out[count].name, name->valuestring, sizeof(out[count].name));
                    // This display font is Latin; avoid control characters in names.
                    for (char *s = out[count].name; *s; ++s) if (uint8_t(*s) < 32) *s = ' ';
                    ++count;
                }
            }
            cJSON_Delete(row); start = nullptr;
        } else if (*p == ']' && !depth) { ended = true; break; }
    }
    free(body.data);
    if (!valid || !ended) return false;
    std::sort(out + 1, out + count, [](const FmDxServer &a, const FmDxServer &b) {
        return strcasecmp(a.name, b.name) < 0;
    });
    return true;
}

void Worker(void *) {
    Socket control, sound;
    char *buffer = static_cast<char *>(heap_caps_malloc(16384, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!buffer) { Status("Not enough memory"); vTaskDelete(nullptr); return; }
    char *textBuffer = buffer + 8192;
    uint32_t activeRevision = UINT32_MAX, lease = 0, lastTry = 0, lastSound = 0, lastCatalog = 0;
    uint32_t lastTune = 0, lastTuneTime = 0, lastTuneSentAt = 0;
    uint32_t playbackRevision = 0;
    bool live = false, attempted = false;
    size_t textUsed = 0, textFrameUsed = 0;
    while (true) {
        FmDxSnapshot s;
        uint32_t revision, tune, tuneTime;
        bool catalog;
        portENTER_CRITICAL(&stateLock);
        s = state; revision = requestRevision; tune = requestedFrequency; tuneTime = tuneAt;
        catalog = loadCatalog; loadCatalog = false;
        portEXIT_CRITICAL(&stateLock);

        const bool revoked = activeRevision == revision &&
            ((lease && !AudioPlayer_HasExternalSource(lease)) ||
             (s.enabled && playbackRevision != AudioPlayer_GetControlRevision()));
        if (revoked) {
            portENTER_CRITICAL(&stateLock);
            if (requestRevision == revision) state.enabled = false;
            s.enabled = false;
            portEXIT_CRITICAL(&stateLock);
        }
        if (activeRevision != revision || !s.enabled || !WiFi_IsConnected() || revoked) {
            if (live || control.ws || sound.ws) { control.Close(); sound.Close(); }
            live = false; textUsed = 0; textFrameUsed = 0;
            AudioPlayer_EndExternalMp3(lease); lease = 0;
            portENTER_CRITICAL(&stateLock); state.connected = false; portEXIT_CRITICAL(&stateLock);
            if (activeRevision != revision) {
                attempted = false; activeRevision = revision; lastTune = 0;
                playbackRevision = AudioPlayer_GetControlRevision();
            }
            if (!s.enabled) Status("Disconnected");
            else if (!WiFi_IsConnected()) Status("Waiting for Wi-Fi");
        }
        if (catalog) {
            bool ok = servers && lastCatalog && millis() - lastCatalog < CATALOG_CACHE_MS;
            if (!ok && WiFi_IsConnected() && time(nullptr) > 1577836800) {
                auto next = static_cast<FmDxServer *>(heap_caps_calloc(MAX_SERVERS, sizeof(FmDxServer),
                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
                uint16_t count = 1;
                if (next) {
                    next[0] = FmDxSnapshot{}.server;
                    ok = ReadDirectory(next, count);
                    if (ok) {
                        portENTER_CRITICAL(&stateLock);
                        auto previous = servers; servers = next; state.serverCount = count;
                        ++state.catalogRevision;
                        portEXIT_CRITICAL(&stateLock);
                        free(previous); lastCatalog = millis();
                    } else free(next);
                }
            }
            portENTER_CRITICAL(&stateLock);
            state.catalogLoading = false;
            strlcpy(state.catalogStatus, ok ? "Online servers / FMDX.org" : "List unavailable. Try again.",
                    sizeof(state.catalogStatus));
            portEXIT_CRITICAL(&stateLock);
        }
        if (s.enabled && WiFi_IsConnected() && time(nullptr) > 1577836800) {
            if (!live && (!attempted || millis() - lastTry >= 8000)) {
                attempted = true;
                Status("Connecting...");
                // Keep ordinary radio playing throughout DNS/TLS/WS setup.
                // Only the first received MP3 bytes acquire the audio output.
                AudioPlayer_EndExternalMp3(lease);
                lease = 0;
                Status("Connecting control...");
                bool ok = control.Open(s.server.url, "/text");
                if (ok) {
                    Status("Connecting audio...");
                    ok = sound.Open(s.server.url, "/audio") &&
                         sound.Text("{\"type\":\"fallback\",\"data\":\"mp3\"}");
                }
                portENTER_CRITICAL(&stateLock);
                bool cancelled = requestRevision != revision || !state.enabled;
                portEXIT_CRITICAL(&stateLock);
                if (cancelled || playbackRevision != AudioPlayer_GetControlRevision()) ok = false;
                if (!ok) {
                    control.Close(); sound.Close();
                    Status("Connection failed. Retrying...");
                } else {
                    live = true; textUsed = 0; textFrameUsed = 0; lastSound = millis();
                    portENTER_CRITICAL(&stateLock);
                    state.connected = true; state.haveFrequency = false; state.station[0] = 0;
                    portEXIT_CRITICAL(&stateLock);
                    Status("Receiving...");
                }
                lastTry = millis();
            }
            if (live) {
                // Keep a rotating dial audible while moving, with a bounded
                // command rate instead of waiting for the finger to stop.
                if (tune && (tune != lastTune || tuneTime != lastTuneTime) &&
                    uint32_t(millis() - lastTuneSentAt) >= 200) {
                    char command[24]; snprintf(command, sizeof(command), "T%lu", (unsigned long)tune);
                    live = control.Text(command); lastTune = tune; lastTuneTime = tuneTime;
                    lastTuneSentAt = millis();
                }
                // Read audio first. Large WS messages are consumed in bounded pieces.
                for (unsigned i = 0; live && i < 8 && esp_transport_poll_read(sound.ws, 0) > 0; ++i) {
                    int n = esp_transport_read(sound.ws, buffer, 8191, 100);
                    int opcode = esp_transport_ws_get_read_opcode(sound.ws) & 0x0F;
                    if (n < 0 || opcode == WS_TRANSPORT_OPCODES_CLOSE) {
                        live = false; Status("Connection lost. Retrying..."); break;
                    }
                    if (n > 0 && (opcode == WS_TRANSPORT_OPCODES_BINARY || opcode == WS_TRANSPORT_OPCODES_CONT)) {
                        if (!lease) {
                            lease = AudioPlayer_BeginExternalMp3(playbackRevision);
                            if (!lease) { live = false; Status("Playback request changed"); break; }
                            Serial.printf("[FM-DX] First MP3 data: %d bytes; output acquired\n", n);
                        }
                        if (AudioPlayer_FeedExternalMp3(lease, reinterpret_cast<uint8_t *>(buffer), n) != size_t(n)) {
                            // Do not silently drop compressed bytes: start a clean stream.
                            live = false; Status("Audio buffer full. Retrying..."); break;
                        }
                        lastSound = millis(); Status("Connected");
                    }
                }
                // Server text JSON is normally one frame (<2KB), but may span reads.
                if (live && esp_transport_poll_read(control.ws, 0) > 0) {
                    int n = esp_transport_read(control.ws, textBuffer + textUsed, 8191 - textUsed, 100);
                    int opcode = esp_transport_ws_get_read_opcode(control.ws) & 0x0F;
                    if (n < 0 || opcode == WS_TRANSPORT_OPCODES_CLOSE) {
                        live = false; Status("Connection lost. Retrying...");
                    }
                    else if (n > 0 && (opcode == WS_TRANSPORT_OPCODES_TEXT || opcode == WS_TRANSPORT_OPCODES_CONT)) {
                        textUsed += n;
                        textFrameUsed += n;
                        if (textFrameUsed >= size_t(esp_transport_ws_get_read_payload_len(control.ws))) {
                            textFrameUsed = 0;
                            if (esp_transport_ws_get_fin_flag(control.ws)) {
                                textBuffer[textUsed] = 0; ParseStatus(textBuffer, textUsed); textUsed = 0;
                            }
                        }
                        if (textUsed == 8191) { textUsed = 0; live = false; }
                    }
                }
                if (millis() - lastSound > 12000) { live = false; Status("No MP3 audio. Retrying..."); }
                if (!live) {
                    control.Close(); sound.Close(); textUsed = 0; lastTry = millis();
                    portENTER_CRITICAL(&stateLock); state.connected = false; portEXIT_CRITICAL(&stateLock);
                }
            }
        } else if (s.enabled && WiFi_IsConnected()) Status("Waiting for clock sync");
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
} // namespace

void FmDx_Init() {
    if (!task && xTaskCreatePinnedToCore(Worker, "FMDX", 8192, nullptr, 1, &task, 0) != pdPASS)
        Status("FM-DX task could not start");
}
void FmDx_GetSnapshot(FmDxSnapshot &out) {
    portENTER_CRITICAL(&stateLock); out = state; portEXIT_CRITICAL(&stateLock);
}
void FmDx_SetEnabled(bool enabled) {
    if(enabled)Owrx_SetEnabled(false);
    portENTER_CRITICAL(&stateLock);
    state.enabled = enabled; ++requestRevision;
    if (!enabled) requestedFrequency = 0;
    portEXIT_CRITICAL(&stateLock);
}
void FmDx_Tune(uint32_t frequencyKhz) {
    if (frequencyKhz < 65000 || frequencyKhz > 108000) return;
    portENTER_CRITICAL(&stateLock);
    requestedFrequency = frequencyKhz; tuneAt = millis();
    if (!state.connected) { state.frequencyKhz = frequencyKhz; state.haveFrequency = true; }
    portEXIT_CRITICAL(&stateLock);
}
void FmDx_LoadServers() {
    FmDx_SetEnabled(false);
    portENTER_CRITICAL(&stateLock);
    if (!state.catalogLoading) { state.catalogLoading = true; loadCatalog = true; }
    portEXIT_CRITICAL(&stateLock);
}
bool FmDx_GetServer(uint16_t index, FmDxServer &out) {
    bool ok;
    portENTER_CRITICAL(&stateLock);
    ok = index < state.serverCount;
    if (ok) out = servers ? servers[index] : FmDxSnapshot{}.server;
    portEXIT_CRITICAL(&stateLock);
    return ok;
}
void FmDx_SelectServer(uint16_t index) {
    FmDxServer server;
    if (!FmDx_GetServer(index, server)) return;
    portENTER_CRITICAL(&stateLock);
    state.server = server; state.enabled = false; state.connected = false;
    state.haveFrequency = false; state.station[0] = 0;
    ++requestRevision; requestedFrequency = 0;
    portEXIT_CRITICAL(&stateLock);
}
