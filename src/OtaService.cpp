#include "OtaService.h"
#include "ScreenPower.h"
#include "AudioPlayer.h"
#include "FmDxService.h"
#include "OwrxService.h"
#include <cJSON.h>
#include <Arduino.h>
#include <Update.h>
#include <WiFi.h>
#include <esp_http_server.h>
#include <esp_ota_ops.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <cctype>

namespace {
constexpr uint32_t WINDOW_MS=5*60*1000;
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
OtaStatus state;
enum class Request {None,Open,Close};
Request request=Request::None;
uint32_t openedAt=0;
std::atomic<uint32_t> restartAt{0};
httpd_handle_t server=nullptr;

const char PAGE[] PROGMEM=R"HTML(<!doctype html><html lang="en"><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Radio update</title>
<style>body{background:#06151e;color:#e2edf2;font:18px system-ui;max-width:480px;margin:8vh auto;padding:24px}
h1{color:#a4dcf0}label{display:block;margin-top:24px}input,button{box-sizing:border-box;width:100%;padding:14px;margin-top:8px;background:#0b202b;color:#e2edf2;border:1px solid #386776;border-radius:10px;font:inherit}
button{color:#80eed0;cursor:pointer}progress{width:100%;margin-top:24px;accent-color:#80eed0}small{color:#8ca3b2}</style>
<h1>Wi-Fi firmware update</h1><small>Enter the code shown on the device and select its firmware file.</small>
<form id="form"><label>Update code<input id="code" maxlength="8" autocomplete="off" autocapitalize="characters" required></label>
<label>Firmware (.bin)<input id="file" type="file" accept=".bin" required></label><button id="send">Upload firmware</button></form>
<progress id="bar" max="100" value="0"></progress><p id="status">Ready.</p>
<script>document.getElementById('form').onsubmit=async function(e){e.preventDefault();
var f=document.getElementById('file').files[0],c=document.getElementById('code').value.trim().toUpperCase();
var status=document.getElementById('status'),btn=document.getElementById('send');
if(!f||!/^[0-9A-F]{8}$/.test(c)){status.textContent='Enter the eight-character code from the device.';return;}
btn.disabled=true;status.textContent='Checking update code...';
try{var check=await fetch('/check',{headers:{'X-Update-Code':c},cache:'no-store'});
if(!check.ok){status.textContent=(await check.json()).message;btn.disabled=false;return;}}
catch(e){status.textContent='Cannot reach the device. Open UPDATE and retry.';btn.disabled=false;return;}
var xhr=new XMLHttpRequest();xhr.open('POST','/update');
xhr.setRequestHeader('Content-Type','application/octet-stream');xhr.setRequestHeader('X-Update-Code',c);
xhr.setRequestHeader('X-Firmware-Size',String(f.size));
xhr.upload.onprogress=function(e){if(e.lengthComputable)document.getElementById('bar').value=Math.round(e.loaded/e.total*100);};
xhr.onload=function(){btn.disabled=false;try{status.textContent=JSON.parse(xhr.responseText).message;}catch(e){status.textContent='Update failed. Check the device and retry.';}};
xhr.onerror=function(){btn.disabled=false;status.textContent='Connection lost. Check the device before retrying.';};
status.textContent='Uploading. Keep the device powered on.';xhr.send(f);};</script></html>)HTML";

void Message(const char *message) {
    portENTER_CRITICAL(&lock);strlcpy(state.message,message,sizeof(state.message));portEXIT_CRITICAL(&lock);
    Serial.printf("[OTA] %s\n",message);
}
esp_err_t Json(httpd_req_t *req,const char *status,const char *message,bool close=false) {
    char body[192];snprintf(body,sizeof(body),"{\"message\":\"%s\"}",message);
    httpd_resp_set_status(req,status);httpd_resp_set_type(req,"application/json");
    httpd_resp_set_hdr(req,"Cache-Control","no-store");
    if(close)httpd_resp_set_hdr(req,"Connection","close");
    const auto result=httpd_resp_send(req,body,HTTPD_RESP_USE_STRLEN);
    return close?ESP_FAIL:result;
}
bool Authorized(httpd_req_t *req) {
    OtaStatus s;OtaService_GetStatus(s);
    if(!s.open||httpd_req_get_hdr_value_len(req,"X-Update-Code")!=8)return false;
    char code[9];
    if(httpd_req_get_hdr_value_str(req,"X-Update-Code",code,sizeof(code))!=ESP_OK)return false;
    unsigned diff=0;
    for(unsigned i=0;i<8;++i)diff|=unsigned(std::toupper(uint8_t(code[i]))^s.code[i]);
    return diff==0;
}
esp_err_t Check(httpd_req_t *req) {
    return Authorized(req)?Json(req,"200 OK","Ready"):Json(req,"401 Unauthorized","Wrong or expired update code.");
}
esp_err_t Root(httpd_req_t *req) {
    httpd_resp_set_type(req,"text/html");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    return httpd_resp_send(req,PAGE,HTTPD_RESP_USE_STRLEN);
}
esp_err_t Diagnostics(httpd_req_t *req) {
    if(!Authorized(req))return Json(req,"401 Unauthorized","Wrong or expired update code.");
    OwrxSnapshot s;Owrx_GetSnapshot(s);
    cJSON *root=cJSON_CreateObject();if(!root)return Json(req,"500 Internal Server Error","Memory unavailable");
    cJSON_AddStringToObject(root,"build","SDR server selector");
    const auto &server=OWRX_SERVERS[s.serverIndex];
    cJSON_AddStringToObject(root,"server",server.id);cJSON_AddStringToObject(root,"serverName",server.name);cJSON_AddStringToObject(root,"serverHost",server.host);
    cJSON_AddNumberToObject(root,"serverPort",server.port);cJSON_AddBoolToObject(root,"serverSecure",server.secure);
    cJSON_AddStringToObject(root,"status",s.status);cJSON_AddBoolToObject(root,"enabled",s.enabled);cJSON_AddBoolToObject(root,"connected",s.connected);cJSON_AddBoolToObject(root,"configured",s.haveConfig);
    cJSON_AddNumberToObject(root,"rxBytes",s.rxBytes);cJSON_AddNumberToObject(root,"textFrames",s.textFrames);cJSON_AddNumberToObject(root,"binaryFrames",s.binaryFrames);cJSON_AddNumberToObject(root,"audioSamples",s.audioSamples);
    cJSON_AddNumberToObject(root,"lastRead",s.lastRead);cJSON_AddNumberToObject(root,"lastOpcode",s.lastOpcode);cJSON_AddNumberToObject(root,"profiles",s.profileCount);cJSON_AddNumberToObject(root,"freeHeap",ESP.getFreeHeap());
    cJSON_AddNumberToObject(root,"frequency",s.frequency);cJSON_AddNumberToObject(root,"minimum",s.minimum);cJSON_AddNumberToObject(root,"maximum",s.maximum);
    cJSON_AddStringToObject(root,"profile",s.profileId);cJSON_AddStringToObject(root,"profileName",s.profileName);cJSON_AddStringToObject(root,"mode",s.mode);
    uint32_t queued=0;uint64_t dropped=0;AudioPlayer_GetPcmStats(queued,dropped);
    cJSON_AddNumberToObject(root,"pcmQueuedBytes",queued);cJSON_AddNumberToObject(root,"pcmDroppedBytes",double(dropped));
    cJSON_AddStringToObject(root,"lastText",s.lastText);
    char *body=cJSON_PrintUnformatted(root);cJSON_Delete(root);
    if(!body)return Json(req,"500 Internal Server Error","Memory unavailable");
    httpd_resp_set_type(req,"application/json");httpd_resp_set_hdr(req,"Cache-Control","no-store");
    const auto result=httpd_resp_send(req,body,HTTPD_RESP_USE_STRLEN);cJSON_free(body);return result;
}
// Local maintenance commands, available only in the authenticated UPDATE
// window. This allows real device tests over Wi-Fi when USB is unavailable.
esp_err_t SdrCommand(httpd_req_t *req) {
    if(!Authorized(req))return Json(req,"401 Unauthorized","Wrong or expired update code.",true);
    OtaStatus ota;OtaService_GetStatus(ota);if(ota.updating)return Json(req,"409 Conflict","Firmware update in progress.",true);
    if(!req->content_len||req->content_len>255)return Json(req,"400 Bad Request","Invalid command size.",true);
    char body[256];size_t received=0;
    while(received<req->content_len){const int n=httpd_req_recv(req,body+received,req->content_len-received);if(n<=0)return Json(req,"400 Bad Request","Incomplete command.",true);received+=n;}
    body[received]=0;cJSON *root=cJSON_Parse(body);
    const auto action=cJSON_GetObjectItem(root,"action"),value=cJSON_GetObjectItem(root,"value");
    bool accepted=false;
    if(cJSON_IsString(action)){
        if(!strcmp(action->valuestring,"connect")){Owrx_SetEnabled(true);accepted=true;}
        else if(!strcmp(action->valuestring,"disconnect")){Owrx_SetEnabled(false);accepted=true;}
        else if(!strcmp(action->valuestring,"tune")&&cJSON_IsNumber(value)&&value->valuedouble>=0&&value->valuedouble<=UINT32_MAX){Owrx_Tune(uint32_t(value->valuedouble));accepted=true;}
        else if(!strcmp(action->valuestring,"server")&&cJSON_IsString(value)){
            for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(!strcmp(OWRX_SERVERS[i].id,value->valuestring)){accepted=Owrx_SelectServer(i);break;}
        }
        else if(!strcmp(action->valuestring,"mode")&&cJSON_IsString(value)){
            for(const char *mode:{"am","nfm","wfm","usb","lsb"})if(!strcmp(value->valuestring,mode)){Owrx_SetMode(mode);accepted=true;break;}
        }else if(!strcmp(action->valuestring,"profile")&&cJSON_IsString(value)){
            for(unsigned i=0;i<96;++i){OwrxProfile p;if(!Owrx_GetProfile(i,p))break;if(!strcmp(p.id,value->valuestring)){Owrx_SelectProfile(i);accepted=true;break;}}
        }
    }
    cJSON_Delete(root);
    return accepted?Json(req,"200 OK","Command accepted."):Json(req,"400 Bad Request","Unknown SDR command or value.");
}
esp_err_t Upload(httpd_req_t *req) {
    if(!Authorized(req))return Json(req,"401 Unauthorized","Wrong or expired update code.",true);
    char type[64]={};
    httpd_req_get_hdr_value_str(req,"Content-Type",type,sizeof(type));
    if(strcmp(type,"application/octet-stream"))
        return Json(req,"415 Unsupported Media Type","Refresh the update page and retry.",true);
    const auto next=esp_ota_get_next_update_partition(nullptr);
    if(!next||!req->content_len||req->content_len>next->size)
        return Json(req,"400 Bad Request","Invalid firmware size.",true);
    char length[24]={},md5[33]={};
    if(httpd_req_get_hdr_value_len(req,"X-Firmware-Size")) {
        if(httpd_req_get_hdr_value_str(req,"X-Firmware-Size",length,sizeof(length))!=ESP_OK||
           strtoul(length,nullptr,10)!=req->content_len)
            return Json(req,"400 Bad Request","Firmware size does not match.",true);
    }
    const size_t md5Length=httpd_req_get_hdr_value_len(req,"X-Firmware-MD5");
    if(md5Length) {
        if(md5Length!=32||httpd_req_get_hdr_value_str(req,"X-Firmware-MD5",md5,sizeof(md5))!=ESP_OK)
            return Json(req,"400 Bad Request","Invalid firmware checksum.",true);
        for(unsigned i=0;i<32;++i)if(!std::isxdigit(uint8_t(md5[i])))
            return Json(req,"400 Bad Request","Invalid firmware checksum.",true);
    }
    portENTER_CRITICAL(&lock);
    const bool reserved=state.open&&!state.updating;
    if(reserved){state.updating=true;state.progress=0;}
    portEXIT_CRITICAL(&lock);
    if(!reserved)return Json(req,"409 Conflict","Update window is busy or closed.",true);
    FmDx_SetEnabled(false);AudioPlayer_Stop();
    const auto fail=[&](const char *message) {
        if(Update.isRunning())Update.abort();
        portENTER_CRITICAL(&lock);state.updating=false;portEXIT_CRITICAL(&lock);
        Message(message);
        return Json(req,"400 Bad Request",message,true);
    };
    if(!Update.begin(req->content_len,U_FLASH))return fail("Could not start update. Retry.");
    if(md5Length&&!Update.setMD5(md5))return fail("Invalid firmware checksum.");
    Message("Receiving firmware...");
    uint8_t buffer[1460];
    size_t received=0;uint32_t lastDataAt=millis();
    while(received<req->content_len) {
        const size_t wanted=std::min(sizeof(buffer),req->content_len-received);
        const int count=httpd_req_recv(req,reinterpret_cast<char *>(buffer),wanted);
        if(count==HTTPD_SOCK_ERR_TIMEOUT&&uint32_t(millis()-lastDataAt)<8000)continue;
        if(count<=0)return fail("Upload interrupted. You can retry.");
        if(Update.write(buffer,count)!=size_t(count))return fail("Invalid firmware or write failure.");
        received+=count;lastDataAt=millis();
        portENTER_CRITICAL(&lock);state.progress=uint64_t(received)*100/req->content_len;portEXIT_CRITICAL(&lock);
        vTaskDelay(1);
    }
    // Commit only after every advertised byte has arrived and the image verifies.
    if(!Update.end())return fail("Firmware verification failed.");
    portENTER_CRITICAL(&lock);state.progress=100;portEXIT_CRITICAL(&lock);
    Message("Update complete. Restarting...");
    const auto result=Json(req,"200 OK","Update complete. The device is restarting.");
    restartAt.store(millis()+1500);
    return result;
}
bool EndWindow(const char *message) {
    portENTER_CRITICAL(&lock);
    const bool busy=state.updating;
    if(!busy){state.open=false;state.code[0]=0;}
    portEXIT_CRITICAL(&lock);
    if(busy)return false;
    if(server){httpd_stop(server);server=nullptr;}
    ScreenPower_KeepAwake(false);
    Message(message);
    return true;
}
bool StartServer() {
    httpd_config_t config=HTTPD_DEFAULT_CONFIG();
    config.stack_size=8192;config.task_priority=1;config.core_id=0;
    config.max_uri_handlers=5;config.max_open_sockets=3;config.lru_purge_enable=true;
    config.recv_wait_timeout=2;config.send_wait_timeout=2;
    if(httpd_start(&server,&config)!=ESP_OK){server=nullptr;return false;}
    httpd_uri_t root={};root.uri="/";root.method=HTTP_GET;root.handler=Root;
    httpd_uri_t check={};check.uri="/check";check.method=HTTP_GET;check.handler=Check;
    httpd_uri_t upload={};upload.uri="/update";upload.method=HTTP_POST;upload.handler=Upload;
    httpd_uri_t diagnostics={};diagnostics.uri="/status";diagnostics.method=HTTP_GET;diagnostics.handler=Diagnostics;
    httpd_uri_t command={};command.uri="/sdr";command.method=HTTP_POST;command.handler=SdrCommand;
    if(httpd_register_uri_handler(server,&root)!=ESP_OK||httpd_register_uri_handler(server,&check)!=ESP_OK||
       httpd_register_uri_handler(server,&upload)!=ESP_OK||httpd_register_uri_handler(server,&diagnostics)!=ESP_OK||httpd_register_uri_handler(server,&command)!=ESP_OK) {
        httpd_stop(server);server=nullptr;return false;
    }
    return true;
}
} // namespace
void OtaService_Init() {
    const auto partition=esp_ota_get_running_partition();
    Serial.printf("[OTA] Running partition %s; closed until UPDATE is opened\n",partition?partition->label:"?");
}
void OtaService_Loop() {
    const auto restart=restartAt.load();
    if(restart&&int32_t(millis()-restart)>=0)ESP.restart();
    Request action;OtaStatus s;
    portENTER_CRITICAL(&lock);action=request;request=Request::None;s=state;portEXIT_CRITICAL(&lock);
    if(action==Request::Close&&!s.updating)EndWindow("Update window closed");
    else if(action==Request::Open&&!s.updating) {
        if(WiFi.status()!=WL_CONNECTED)Message("Connect to Wi-Fi, then open UPDATE");
        else {
            if(server&&!EndWindow("Opening update window"))return;
            char code[9];snprintf(code,sizeof(code),"%08lX",static_cast<unsigned long>(esp_random()));
            const auto ip=WiFi.localIP().toString();
            portENTER_CRITICAL(&lock);
            openedAt=millis();state.open=true;state.updating=false;state.progress=0;
            strlcpy(state.ip,ip.c_str(),sizeof(state.ip));strlcpy(state.code,code,sizeof(state.code));
            portEXIT_CRITICAL(&lock);
            if(StartServer()) {
                ScreenPower_KeepAwake(true);Message("Open this address on your PC");
                Serial.printf("[OTA SESSION] IP=%s CODE=%s\n",ip.c_str(),code);
            } else EndWindow("Could not start update server");
        }
    }
    portENTER_CRITICAL(&lock);s=state;portEXIT_CRITICAL(&lock);
    if(s.open&&!s.updating&&!restartAt.load()) {
        if(WiFi.status()!=WL_CONNECTED||WiFi.localIP().toString()!=s.ip)EndWindow("Network changed. Open UPDATE again");
        else if(uint32_t(millis()-openedAt)>=WINDOW_MS)EndWindow("Update window expired");
    }
}
void OtaService_Open(){portENTER_CRITICAL(&lock);request=Request::Open;portEXIT_CRITICAL(&lock);}
void OtaService_Close(){portENTER_CRITICAL(&lock);request=Request::Close;portEXIT_CRITICAL(&lock);}
void OtaService_GetStatus(OtaStatus &out) {
    portENTER_CRITICAL(&lock);
    out=state;const uint32_t elapsed=millis()-openedAt;
    out.remainingSeconds=state.open&&elapsed<WINDOW_MS?(WINDOW_MS-elapsed+999)/1000:0;
    portEXIT_CRITICAL(&lock);
}
void OtaService_ProcessConsole() {
    static char line[64];static unsigned used=0;
    while(Serial.available()) {
        const int c=Serial.read();
        if(c=='\r')continue;
        if(c!='\n'){if(used<sizeof(line)-1)line[used++]=char(c);else used=0;continue;}
        line[used]=0;used=0;
        if(!strcmp(line,"OTA OPEN"))OtaService_Open();
        else if(!strcmp(line,"OTA CLOSE"))OtaService_Close();
        else if(!strcmp(line,"DISPLAY SLEEP"))ScreenPower_RequestSleep();
        else if(!strcmp(line,"DISPLAY WAKE"))ScreenPower_RequestWake();
        else if(!strcmp(line,"AUDIO PLAY"))AudioPlayer_Play();
        else if(!strcmp(line,"AUDIO STOP"))AudioPlayer_Stop();
        else if(!strcmp(line,"STATUS")) {
            ScreenPowerStatus screen;ScreenPower_GetStatus(screen);
            FmDxSnapshot fm;FmDx_GetSnapshot(fm);
            OtaStatus ota;OtaService_GetStatus(ota);
            const auto run=esp_ota_get_running_partition(),boot=esp_ota_get_boot_partition();
            Serial.printf("[Status] screen=%u%% dimmed=%u imu=%u touchWakes=%lu motionWakes=%lu radio=%u playing=%u bitrate=%lu fmdx=%u\n",
                screen.brightness,screen.dimmed,screen.motionAvailable,(unsigned long)screen.touchWakes,
                (unsigned long)screen.motionWakes,AudioPlayer_IsPlaybackRequested(),AudioPlayer_IsPlaying(),
                (unsigned long)AudioPlayer_GetBitRate(),fm.connected);
            Serial.printf("[OTA status] open=%u updating=%u running=%s boot=%s\n",
                ota.open,ota.updating,run?run->label:"?",boot?boot->label:"?");
        }
    }
}
