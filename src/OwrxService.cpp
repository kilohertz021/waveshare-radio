#include "OwrxService.h"
#include "OwrxAdpcm.h"
#include "OwrxTuningState.h"
#include "AudioPlayer.h"
#include "FmDxService.h"
#include "WiFiManager.h"
#include <Arduino.h>
#include <Preferences.h>
#include <cJSON.h>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_transport_ssl.h>
#include <esp_transport_tcp.h>
#include <esp_transport_ws.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <time.h>

namespace {
constexpr unsigned MAX_PROFILES=96,MAX_MESSAGE=65536;
portMUX_TYPE lock=portMUX_INITIALIZER_UNLOCKED;
OwrxSnapshot state;
OwrxProfile *profiles=nullptr;
TaskHandle_t task=nullptr;
uint32_t revision=0,controls=0,profileRequests=0;
char desiredProfile[128]={};
bool initialized=false;
SemaphoreHandle_t settingsMutex=nullptr;
struct SettingsGuard {
    SettingsGuard(){if(settingsMutex)xSemaphoreTake(settingsMutex,portMAX_DELAY);}
    ~SettingsGuard(){if(settingsMutex)xSemaphoreGive(settingsMutex);}
};

void ProfileKey(char (&key)[16],unsigned server,bool name=false){snprintf(key,sizeof(key),"%c_%s",name?'n':'p',OWRX_SERVERS[server].id);}
void ReadProfile(Preferences &preferences,unsigned server,char (&id)[128],char (&name)[96]){
    char key[16];ProfileKey(key,server);auto stored=preferences.getString(key,"");
    ProfileKey(key,server,true);auto label=preferences.getString(key,"Select band");
    // Migrate the original single-server settings without deleting them.
    if(server==0&&stored.isEmpty()){stored=preferences.getString("profile","");label=preferences.getString("name","Select band");}
    strlcpy(id,stored.c_str(),sizeof(id));strlcpy(name,label.c_str(),sizeof(name));
}

bool Analog(const char *mode) {
    return mode&&(!strcmp(mode,"am")||!strcmp(mode,"nfm")||!strcmp(mode,"wfm")||!strcmp(mode,"usb")||!strcmp(mode,"lsb"));
}
void Status(const char *text) {
    bool changed;
    portENTER_CRITICAL(&lock);changed=strcmp(state.status,text)!=0;
    strlcpy(state.status,text,sizeof(state.status));portEXIT_CRITICAL(&lock);
    if(changed)Serial.printf("[SDR] %s\n",text);
}
struct Socket {
    esp_transport_handle_t parent=nullptr,ws=nullptr;
    void Close(){if(ws){esp_transport_close(ws);esp_transport_destroy(ws);ws=nullptr;}if(parent){esp_transport_destroy(parent);parent=nullptr;}}
    bool Open(const OwrxServer &server){
        Close();parent=server.secure?esp_transport_ssl_init():esp_transport_tcp_init();if(!parent)return false;
        if(server.secure)esp_transport_ssl_crt_bundle_attach(parent,esp_crt_bundle_attach);
        ws=esp_transport_ws_init(parent);if(!ws){Close();return false;}
        esp_transport_ws_set_path(ws,"/ws/");
        esp_transport_ws_set_user_agent(ws,"Waveshare-SDR/1.0");
        if(esp_transport_connect(ws,server.host,server.port,5000)<0){Close();return false;}
        return true;
    }
    bool Text(const char *text){
        const size_t n=strlen(text);if(n>=512||!ws||!parent)return false;
        // OpenWebRX's nonblocking frame reader loses its header if the payload
        // arrives separately. IDF send_raw writes header and payload separately;
        // send one complete masked frame in a single TLS record instead.
        char frame[520];size_t header=0;frame[header++]=char(0x81);
        if(n<126)frame[header++]=char(0x80|n);
        else{frame[header++]=char(0x80|126);frame[header++]=char(n>>8);frame[header++]=char(n&255);}
        uint8_t mask[4];esp_fill_random(mask,sizeof(mask));
        memcpy(frame+header,mask,sizeof(mask));header+=sizeof(mask);
        for(size_t i=0;i<n;++i)frame[header+i]=char(uint8_t(text[i])^mask[i%4]);
        return esp_transport_write(parent,frame,header+n,1000)==int(header+n);
    }
};
// A profile list can contain many entries. Parse one object at a time, keeping
// the JSON tree bounded in internal RAM while the transport buffer is in PSRAM.
void ParseProfiles(const char *json,uint32_t expectedRevision) {
    const char *p=strstr(json,"\"value\"");if(!p||!(p=strchr(p,'[')))return;
    unsigned count=0;
    while((p=strchr(p,'{'))&&count<MAX_PROFILES){
        const char *end=nullptr;cJSON *entry=cJSON_ParseWithOpts(p,&end,false);
        if(!entry||!end){cJSON_Delete(entry);break;}
        const auto id=cJSON_GetObjectItem(entry,"id"),name=cJSON_GetObjectItem(entry,"name");
        if(cJSON_IsString(id)&&cJSON_IsString(name)) {
            OwrxProfile item;strlcpy(item.id,id->valuestring,sizeof(item.id));strlcpy(item.name,name->valuestring,sizeof(item.name));
            portENTER_CRITICAL(&lock);profiles[count]=item;portEXIT_CRITICAL(&lock);++count;
        }
        cJSON_Delete(entry);p=end;
    }
    portENTER_CRITICAL(&lock);
    if(revision==expectedRevision){
        state.profileCount=count;++state.profilesRevision;
        for(unsigned i=0;i<count;++i)if(!strcmp(profiles[i].id,state.profileId))strlcpy(state.profileName,profiles[i].name,sizeof(state.profileName));
    }
    portEXIT_CRITICAL(&lock);
    Serial.printf("[SDR] %u receiver profiles\n",count);
}
void Worker(void *) {
    Socket socket;
    auto buffer=static_cast<char *>(heap_caps_malloc(MAX_MESSAGE+1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    auto pcm=static_cast<int16_t *>(heap_caps_malloc(4096,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    profiles=static_cast<OwrxProfile *>(heap_caps_calloc(MAX_PROFILES,sizeof(OwrxProfile),MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
    if(!buffer||!pcm||!profiles){free(buffer);free(pcm);free(profiles);profiles=nullptr;portENTER_CRITICAL(&lock);state.enabled=false;portEXIT_CRITICAL(&lock);Status("SDR memory unavailable");task=nullptr;vTaskDelete(nullptr);return;}
    OwrxAdpcm decoder;
    OwrxTuningState tuning;
    uint32_t activeRevision=UINT32_MAX,playbackRevision=0,lease=0,rate=0;
    uint32_t lastAttempt=0,lastAudio=0,lastControl=0,sentControls=UINT32_MAX;
    uint32_t configAt=0,sentProfileRequest=UINT32_MAX;
    bool live=false,configured=false,compressed=true,dspStarted=false;
    char currentProfile[128]={},sentProfile[128]={};
    char sdrId[80]={},profileId[80]={};
    size_t used=0,frameUsed=0;int messageOpcode=0;
    auto release=[&](){AudioPlayer_EndExternalMp3(lease);lease=0;rate=0;};
    while(true) {
        OwrxSnapshot s;uint32_t r,c,pRequest;char want[128];
        portENTER_CRITICAL(&lock);s=state;r=revision;c=controls;pRequest=profileRequests;strlcpy(want,desiredProfile,sizeof(want));portEXIT_CRITICAL(&lock);
        const auto &server=OWRX_SERVERS[s.serverIndex];
        const bool revoked=r==activeRevision&&((lease&&!AudioPlayer_HasExternalSource(lease))||
            (s.enabled&&playbackRevision!=AudioPlayer_GetControlRevision()));
        if(revoked){portENTER_CRITICAL(&lock);if(revision==r)state.enabled=false;s.enabled=false;portEXIT_CRITICAL(&lock);}
        if(r!=activeRevision||!s.enabled||!WiFi_IsConnected()||revoked) {
            socket.Close();release();live=false;configured=false;used=frameUsed=0;
            portENTER_CRITICAL(&lock);state.connected=false;portEXIT_CRITICAL(&lock);
            if(r!=activeRevision){activeRevision=r;lastAttempt=0;playbackRevision=AudioPlayer_GetControlRevision();}
            Status(!s.enabled?"Disconnected":"Waiting for Wi-Fi");
        }
        if(s.enabled&&WiFi_IsConnected()&&(!server.secure||time(nullptr)>1700000000)) {
            if(!live&&(!lastAttempt||uint32_t(millis()-lastAttempt)>10000)) {
                Status("Connecting...");configured=false;dspStarted=false;used=frameUsed=0;currentProfile[0]=sentProfile[0]=sdrId[0]=profileId[0]=0;sentControls=UINT32_MAX;
                tuning=OwrxTuningState{};decoder=OwrxAdpcm{};sentProfileRequest=UINT32_MAX;
                live=socket.Open(server)&&socket.Text("SERVER DE CLIENT client=waveshare type=receiver")&&
                    socket.Text("{\"type\":\"connectionproperties\",\"params\":{\"output_rate\":12000,\"hd_output_rate\":48000}}");
                lastAttempt=lastAudio=millis();
                if(!live){socket.Close();Status("Connection failed. Retrying...");}
                else Status("Waiting for receiver...");
            }
            if(live) {
                if(configured&&want[0]&&strcmp(want,currentProfile)&&(strcmp(want,sentProfile)||pRequest!=sentProfileRequest)) {
                    char command[256];snprintf(command,sizeof(command),"{\"type\":\"selectprofile\",\"params\":{\"profile\":\"%s\"}}",want);
                    live=socket.Text(command);strlcpy(sentProfile,want,sizeof(sentProfile));sentProfileRequest=pRequest;configured=false;release();
                    portENTER_CRITICAL(&lock);state.connected=false;portEXIT_CRITICAL(&lock);Status("Changing band...");lastAudio=millis();
                }
                if(configured&&c!=sentControls&&uint32_t(millis()-lastControl)>=150&&uint32_t(millis()-configAt)>=100) {
                    int low=-4000,high=4000;
                    if(!strcmp(s.mode,"usb")){low=300;high=2700;}
                    if(!strcmp(s.mode,"lsb")){low=-2700;high=-300;}
                    if(!strcmp(s.mode,"wfm")){low=-75000;high=75000;}
                    char command[300];snprintf(command,sizeof(command),"{\"type\":\"dspcontrol\",\"params\":{\"mod\":\"%s\",\"low_cut\":%d,\"high_cut\":%d,\"offset_freq\":%ld,\"squelch_level\":-150}}",s.mode,low,high,long(int64_t(s.frequency)-tuning.center));
                    live=socket.Text(command);
                    if(live&&!dspStarted){live=socket.Text("{\"type\":\"dspcontrol\",\"action\":\"start\"}");dspStarted=live;}
                    sentControls=c;lastControl=millis();
                }
                for(unsigned reads=0;live&&reads<16&&esp_transport_poll_read(socket.ws,0)>0;++reads) {
                    const int n=esp_transport_read(socket.ws,buffer+used,MAX_MESSAGE-used,100);
                    const int op=esp_transport_ws_get_read_opcode(socket.ws)&15;
                    portENTER_CRITICAL(&lock);state.lastRead=n;state.lastOpcode=op;if(n>0)state.rxBytes+=n;portEXIT_CRITICAL(&lock);
                    if(n<0||op==WS_TRANSPORT_OPCODES_CLOSE){live=false;break;}
                    if(n<=0||op==WS_TRANSPORT_OPCODES_PING||op==WS_TRANSPORT_OPCODES_PONG)continue;
                    if(!used&&op!=WS_TRANSPORT_OPCODES_CONT)messageOpcode=op;
                    used+=n;frameUsed+=n;
                    if(used>=MAX_MESSAGE){Status("Receiver message too large");live=false;break;}
                    if(frameUsed<size_t(esp_transport_ws_get_read_payload_len(socket.ws)))continue;
                    frameUsed=0;if(!esp_transport_ws_get_fin_flag(socket.ws))continue;
                    buffer[used]=0;
                    portENTER_CRITICAL(&lock);
                    const bool current=revision==activeRevision;
                    if(messageOpcode==WS_TRANSPORT_OPCODES_TEXT){++state.textFrames;strlcpy(state.lastText,buffer,sizeof(state.lastText));}
                    else if(messageOpcode==WS_TRANSPORT_OPCODES_BINARY)++state.binaryFrames;
                    portEXIT_CRITICAL(&lock);
                    if(!current){live=false;break;}
                    if(messageOpcode==WS_TRANSPORT_OPCODES_TEXT&&buffer[0]=='{') {
                        // Profiles are the only large control message.
                        if(strstr(buffer,"\"profiles\"")&&strstr(buffer,"\"value\""))ParseProfiles(buffer,activeRevision);
                        else {
                            cJSON *root=cJSON_ParseWithLength(buffer,used);
                            const auto type=cJSON_GetObjectItem(root,"type"),value=cJSON_GetObjectItem(root,"value");
                            if(cJSON_IsString(type)&&!strcmp(type->valuestring,"config")&&cJSON_IsObject(value)) {
                                auto item=cJSON_GetObjectItem(value,"audio_compression");if(cJSON_IsString(item))compressed=!strcmp(item->valuestring,"adpcm");
                                OwrxConfigPatch patch;
                                auto number=[&](const char *key,uint32_t &out){const auto v=cJSON_GetObjectItem(value,key);if(!cJSON_IsNumber(v)||!std::isfinite(v->valuedouble)||v->valuedouble<0||v->valuedouble>UINT32_MAX)return false;out=uint32_t(v->valuedouble);return true;};
                                patch.hasCenter=number("center_freq",patch.center);
                                patch.hasBandwidth=number("samp_rate",patch.bandwidth);
                                patch.hasFrequency=number("start_freq",patch.frequency);
                                item=cJSON_GetObjectItem(value,"start_offset_freq");
                                if(cJSON_IsNumber(item)&&std::isfinite(item->valuedouble)&&item->valuedouble>=INT32_MIN&&item->valuedouble<=INT32_MAX){patch.hasOffset=true;patch.offset=int32_t(item->valuedouble);}
                                const auto sid=cJSON_GetObjectItem(value,"sdr_id"),pid=cJSON_GetObjectItem(value,"profile_id");
                                const auto mod=cJSON_GetObjectItem(value,"start_mod"),step=cJSON_GetObjectItem(value,"tuning_step");
                                const bool newSdr=cJSON_IsString(sid)&&sdrId[0]&&strcmp(sdrId,sid->valuestring);
                                if(cJSON_IsString(sid))strlcpy(sdrId,sid->valuestring,sizeof(sdrId));
                                if(cJSON_IsString(pid))strlcpy(profileId,pid->valuestring,sizeof(profileId));
                                const bool relevant=patch.hasCenter||patch.hasBandwidth||patch.hasFrequency||patch.hasOffset||cJSON_IsString(sid)||cJSON_IsString(pid)||cJSON_IsString(mod)||cJSON_IsNumber(step);
                                if(relevant){
                                    // Preserve the user's live tuning between differential server updates.
                                    portENTER_CRITICAL(&lock);tuning.frequency=state.frequency;portEXIT_CRITICAL(&lock);
                                    tuning.Apply(patch);
                                    snprintf(currentProfile,sizeof(currentProfile),"%s|%s",sdrId,profileId);
                                    portENTER_CRITICAL(&lock);
                                    if(revision!=activeRevision){portEXIT_CRITICAL(&lock);cJSON_Delete(root);live=false;break;}
                                    if(tuning.Ready()){state.minimum=tuning.Minimum();state.maximum=tuning.Maximum();state.frequency=tuning.frequency;state.haveConfig=true;}
                                    if(cJSON_IsString(mod)&&Analog(mod->valuestring))strlcpy(state.mode,mod->valuestring,sizeof(state.mode));
                                    if(cJSON_IsNumber(step)&&step->valuedouble>=100&&step->valuedouble<=100000)state.step=uint32_t(step->valuedouble);
                                    strlcpy(state.profileId,currentProfile,sizeof(state.profileId));
                                    for(unsigned i=0;i<state.profileCount;++i)if(!strcmp(profiles[i].id,currentProfile))strlcpy(state.profileName,profiles[i].name,sizeof(state.profileName));
                                    ++controls;portEXIT_CRITICAL(&lock);
                                    configured=tuning.Ready();configAt=millis();sentControls=UINT32_MAX;
                                    if(newSdr)dspStarted=false;
                                }
                            } else if(cJSON_IsString(type)&&!strcmp(type->valuestring,"smeter")&&cJSON_IsNumber(value)&&value->valuedouble>0) {
                                portENTER_CRITICAL(&lock);state.signal=10*log10(value->valuedouble);portEXIT_CRITICAL(&lock);
                            }
                            cJSON_Delete(root);
                        }
                    } else if(messageOpcode==WS_TRANSPORT_OPCODES_BINARY&&used>1&&(buffer[0]==2||buffer[0]==4)) {
                        const uint32_t sampleRate=buffer[0]==4?48000:12000;
                        if(rate&&rate!=sampleRate)release();
                        size_t produced=0;
                        auto feed=[&](){
                            if(!produced)return true;
                            // Even while a profile is changing, consume compressed
                            // bytes so ADPCM state stays synchronized with the server.
                            if(!configured){produced=0;return true;}
                            portENTER_CRITICAL(&lock);const bool allowed=state.enabled&&revision==activeRevision;portEXIT_CRITICAL(&lock);
                            if(!allowed)return false;
                            if(!lease){lease=AudioPlayer_BeginExternalPcm(playbackRevision,sampleRate);rate=sampleRate;}
                            if(!lease)return false;
                            const bool ok=AudioPlayer_FeedExternalPcm(lease,reinterpret_cast<uint8_t *>(pcm),produced*2)==produced*2;
                            if(ok){portENTER_CRITICAL(&lock);state.audioSamples+=produced;state.connected=true;portEXIT_CRITICAL(&lock);}
                            produced=0;return ok;
                        };
                        for(size_t i=1;i<used&&live;++i) {
                            if(compressed){int16_t samples[2];const unsigned count=decoder.Push(uint8_t(buffer[i]),samples);for(unsigned j=0;j<count;++j)pcm[produced++]=samples[j];}
                            else if(i+1<used){pcm[produced++]=int16_t(uint16_t(uint8_t(buffer[i]))|uint16_t(uint8_t(buffer[i+1]))<<8);++i;}
                            if(produced>=2046)live=feed();
                        }
                        if(live)live=feed();lastAudio=millis();
                        if(live)Status("Connected");else Status("Audio interrupted. Retrying...");
                    }
                    used=0;
                }
                if(uint32_t(millis()-lastAudio)>20000){Status("No receiver audio. Retrying...");live=false;}
                if(!live){socket.Close();release();configured=false;used=frameUsed=0;lastAttempt=millis();portENTER_CRITICAL(&lock);state.connected=false;portEXIT_CRITICAL(&lock);}
            }
        } else if(s.enabled&&WiFi_IsConnected())Status("Waiting for clock sync");
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
} // namespace
void Owrx_Init(){
    if(initialized)return;
    settingsMutex=xSemaphoreCreateMutex();
    unsigned server=0;char profile[128]={},name[96]="Select band";
    Preferences preferences;
    if(preferences.begin("sdr",true)){
        const auto id=preferences.getString("server",OWRX_SERVERS[0].id);
        for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(id==OWRX_SERVERS[i].id){server=i;break;}
        ReadProfile(preferences,server,profile,name);
    }
    portENTER_CRITICAL(&lock);state.serverIndex=server;
    strlcpy(desiredProfile,profile,sizeof(desiredProfile));strlcpy(state.profileName,name,sizeof(state.profileName));
    initialized=true;portEXIT_CRITICAL(&lock);
}
void Owrx_GetSnapshot(OwrxSnapshot &out){portENTER_CRITICAL(&lock);out=state;portEXIT_CRITICAL(&lock);}
bool Owrx_SelectServer(unsigned index){
    if(index>=OWRX_SERVER_COUNT)return false;
    Owrx_Init();SettingsGuard settings;OwrxSnapshot before;Owrx_GetSnapshot(before);
    if(before.serverIndex==index){if(!before.enabled)Owrx_SetEnabled(true);return true;}
    if(!task&&xTaskCreatePinnedToCore(Worker,"OWRX",8192,nullptr,1,&task,0)!=pdPASS){Status("SDR task could not start");return false;}
    char profile[128]={},name[96]="Select band";
    Preferences preferences;
    if(preferences.begin("sdr",false)){
        ReadProfile(preferences,index,profile,name);preferences.putString("server",OWRX_SERVERS[index].id);
    }
    portENTER_CRITICAL(&lock);
    state.serverIndex=index;state.enabled=true;state.connected=false;state.haveConfig=false;
    state.profileCount=0;++state.profilesRevision;state.profileId[0]=0;
    state.frequency=state.minimum=state.maximum=0;state.signal=-150;state.step=1000;
    strlcpy(state.mode,"am",sizeof(state.mode));strlcpy(state.profileName,name,sizeof(state.profileName));
    strlcpy(desiredProfile,profile,sizeof(desiredProfile));++revision;++controls;++profileRequests;
    portEXIT_CRITICAL(&lock);
    FmDx_SetEnabled(false);return true;
}
void Owrx_SetEnabled(bool enabled) {
    Owrx_Init();
    if(enabled)FmDx_SetEnabled(false);
    if(enabled&&!task&&xTaskCreatePinnedToCore(Worker,"OWRX",8192,nullptr,1,&task,0)!=pdPASS){Status("SDR task could not start");return;}
    portENTER_CRITICAL(&lock);state.enabled=enabled;++revision;portEXIT_CRITICAL(&lock);
}
void Owrx_Tune(uint32_t frequency){portENTER_CRITICAL(&lock);state.frequency=std::min(state.maximum,std::max(state.minimum,frequency));++controls;portEXIT_CRITICAL(&lock);}
void Owrx_SetMode(const char *mode){if(!Analog(mode))return;portENTER_CRITICAL(&lock);strlcpy(state.mode,mode,sizeof(state.mode));++controls;portEXIT_CRITICAL(&lock);}
void Owrx_SetStep(uint32_t step){if(step<100||step>100000)return;portENTER_CRITICAL(&lock);state.step=step;portEXIT_CRITICAL(&lock);}
bool Owrx_GetProfile(unsigned index,OwrxProfile &out){portENTER_CRITICAL(&lock);const bool ok=profiles&&index<state.profileCount;if(ok)out=profiles[index];portEXIT_CRITICAL(&lock);return ok;}
void Owrx_SelectProfile(unsigned index){
    Owrx_Init();SettingsGuard settings;OwrxProfile chosen;unsigned server;
    portENTER_CRITICAL(&lock);
    if(!profiles||index>=state.profileCount){portEXIT_CRITICAL(&lock);return;}
    chosen=profiles[index];server=state.serverIndex;
    strlcpy(desiredProfile,chosen.id,sizeof(desiredProfile));strlcpy(state.profileName,chosen.name,sizeof(state.profileName));++profileRequests;
    portEXIT_CRITICAL(&lock);
    // Commit this explicit selection before another server can replace it.
    // The network worker never writes stale snapshots back over newer choices.
    Preferences preferences;
    if(preferences.begin("sdr",false)){
        char key[16];ProfileKey(key,server);preferences.putString(key,chosen.id);
        ProfileKey(key,server,true);preferences.putString(key,chosen.name);
    }
}
