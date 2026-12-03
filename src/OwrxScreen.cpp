#include "OwrxScreen.h"
#include "OwrxService.h"
#include "FmDxDial.h"
#include "fonts.h"
#include <Arduino.h>
#include <cmath>
#include <algorithm>

namespace {
constexpr uint32_t BG=0x06151E,PANEL=0x0B202B,OUTLINE=0x234551,MINT=0x80EED0,ICE=0xA4DCF0,MUTED=0x8CA3B2;
constexpr int DIAL_SENSITIVITY_PERCENT=85;
constexpr int DIAL_STEP_SCALED=20*100; // Original 2 degrees per step, with fractional accumulation.
lv_obj_t *screen,*statusLabel,*frequencyLabel,*signalLabel,*serverLabel,*profileLabel,*modeLabel,*stepLabel,*powerLabel;
lv_obj_t *menu,*list,*menuTitle,*pageLabel,*tuneOverlay,*tuneFrequency,*dot;
bool active=false,pressed=false,tuning=false;uint32_t releasedAt=0;int angle=0,remainder=0;
unsigned menuKind=0,menuPage=0;uint16_t profilesRevision=0;
unsigned countryServer=0;
const char *modes[]={"am","nfm","wfm","usb","lsb"};
const char *modeNames[]={"AM","NFM","WFM","USB","LSB"};
constexpr uint32_t steps[]={100,1000,5000,10000,100000};
const char *stepNames[]={"100 Hz","1 kHz","5 kHz","10 kHz","100 kHz"};
lv_color_t C(uint32_t c){return lv_color_hex(c);}
lv_obj_t *Label(lv_obj_t *p,const char *text,int x,int y,int width,const lv_font_t *font,uint32_t color){
    auto o=lv_label_create(p);lv_obj_set_pos(o,x,y);lv_obj_set_width(o,width);
    lv_obj_set_style_text_font(o,font,0);lv_obj_set_style_text_color(o,C(color),0);lv_obj_set_style_text_align(o,LV_TEXT_ALIGN_CENTER,0);
    lv_label_set_text(o,text);return o;
}
lv_obj_t *Button(lv_obj_t *p,const char *text,int x,int y,int w,int h,lv_event_cb_t cb,void *data=nullptr){
    auto b=lv_btn_create(p);lv_obj_set_pos(b,x,y);lv_obj_set_size(b,w,h);lv_obj_clear_flag(b,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(b,C(PANEL),0);lv_obj_set_style_bg_color(b,C(OUTLINE),LV_STATE_PRESSED);
    lv_obj_set_style_border_color(b,C(ICE),0);lv_obj_set_style_border_width(b,1,0);lv_obj_set_style_radius(b,12,0);
    lv_obj_set_style_shadow_width(b,0,0);lv_obj_set_style_pad_all(b,0,0);
    auto label=Label(b,text,0,0,w-10,&lv_font_montserrat_14,ICE);lv_label_set_long_mode(label,LV_LABEL_LONG_DOT);lv_obj_center(label);
    if(cb)lv_obj_add_event_cb(b,cb,LV_EVENT_CLICKED,data);return b;
}
void FormatFrequency(lv_obj_t *label,uint32_t hz){char text[32];snprintf(text,sizeof(text),"%lu.%04lu",(unsigned long)(hz/1000000),(unsigned long)((hz%1000000)/100));lv_label_set_text(label,text);}
bool FirstCountry(unsigned index){
    for(unsigned i=0;i<index;++i)if(!strcmp(OWRX_SERVERS[i].countryCode,OWRX_SERVERS[index].countryCode))return false;
    return true;
}
unsigned CountryCount(){unsigned count=0;for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(FirstCountry(i))++count;return count;}
unsigned CountryServer(unsigned ordinal){
    for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(FirstCountry(i)&&ordinal--==0)return i;
    return 0;
}
unsigned CountryServerCount(){
    unsigned count=0;for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(!strcmp(OWRX_SERVERS[i].countryCode,OWRX_SERVERS[countryServer].countryCode))++count;return count;
}
unsigned ServerInCountry(unsigned ordinal){
    for(unsigned i=0;i<OWRX_SERVER_COUNT;++i)if(!strcmp(OWRX_SERVERS[i].countryCode,OWRX_SERVERS[countryServer].countryCode)&&ordinal--==0)return i;
    return 0;
}
void RebuildMenu();
void Select(lv_event_t *e){
    const auto index=unsigned(reinterpret_cast<uintptr_t>(lv_event_get_user_data(e)));
    if(menuKind==3){countryServer=CountryServer(index);menuKind=4;menuPage=0;RebuildMenu();return;}
    if(menuKind==0)Owrx_SelectProfile(index);
    else if(menuKind==1)Owrx_SetMode(modes[index]);
    else if(menuKind==2)Owrx_SetStep(steps[index]);
    else if(menuKind==4)Owrx_SelectServer(ServerInCountry(index));
    lv_obj_add_flag(menu,LV_OBJ_FLAG_HIDDEN);OwrxScreen_Refresh();
}
void RebuildMenu(){
    OwrxSnapshot s;Owrx_GetSnapshot(s);
    const unsigned count=menuKind==0?s.profileCount:menuKind==3?CountryCount():menuKind==4?CountryServerCount():5;
    constexpr unsigned perPage=4;const unsigned pages=std::max(1u,(count+perPage-1)/perPage);
    if(menuPage>=pages)menuPage=0;lv_obj_clean(list);
    lv_label_set_text(menuTitle,menuKind==0?"SDR BANDS":menuKind==1?"RECEIVE MODE":menuKind==2?"TUNING STEP":menuKind==3?"COUNTRIES":OWRX_SERVERS[countryServer].country);
    if(!count)Label(list,"Connect to load bands",0,40,246,&lv_font_montserrat_14,MUTED);
    for(unsigned i=menuPage*perPage;i<count&&i<(menuPage+1)*perPage;++i){
        OwrxProfile profile;const char *name;char serverText[160];
        if(menuKind==0){if(!Owrx_GetProfile(i,profile))continue;name=profile.name;
            // Keep the meaningful profile name visible on the small screen.
            if(!strncmp(name,"SDRplay RSP1B HF ",17))name+=17;
            else if(!strncmp(name,"RTL-SDR VHF-UHF ",16))name+=16;
        }else if(menuKind==3)name=OWRX_SERVERS[CountryServer(i)].country;
        else if(menuKind==4){
            const unsigned index=ServerInCountry(i);const auto &server=OWRX_SERVERS[index];
            snprintf(serverText,sizeof(serverText),"%s%s\n%s",index==s.serverIndex?"* ":"",server.name,server.city);name=serverText;
        }else name=menuKind==1?modeNames[i]:stepNames[i];
        auto row=Button(list,name,0,(i%perPage)*43,246,39,Select,reinterpret_cast<void *>(uintptr_t(i)));
        if(menuKind==4){auto label=lv_obj_get_child(row,0);lv_obj_set_height(label,34);lv_obj_set_style_text_line_space(label,1,0);lv_obj_center(label);}
    }
    char text[24];snprintf(text,sizeof(text),"%u / %u",menuPage+1,pages);lv_label_set_text(pageLabel,text);profilesRevision=s.profilesRevision;
}
void OpenMenu(unsigned kind){menuKind=kind;menuPage=0;RebuildMenu();lv_obj_clear_flag(menu,LV_OBJ_FLAG_HIDDEN);}
void PositionDot(int a){const float r=float(a)*3.14159265358979323846f/1800;lv_obj_set_pos(dot,176+std::lround(173*cosf(r)),176+std::lround(173*sinf(r)));}
void RimEvent(lv_event_t *event){
    const auto code=lv_event_get_code(event);
    if(code==LV_EVENT_HIT_TEST){auto info=static_cast<lv_hit_test_info_t *>(lv_event_get_param(event));info->res=info->res&&FmDxDial::IsRim(info->point->x,info->point->y);return;}
    if(code==LV_EVENT_RELEASED||code==LV_EVENT_PRESS_LOST){if(pressed){pressed=false;releasedAt=millis();}return;}
    if((code!=LV_EVENT_PRESSED&&code!=LV_EVENT_PRESSING)||!active||lv_disp_get_scr_prev(nullptr)||!lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN))return;
    const auto input=lv_indev_get_act();if(!input)return;lv_point_t p;lv_indev_get_point(input,&p);
    if(!FmDxDial::IsRim(p.x,p.y)&&!pressed)return;
    const int a=std::lround(atan2f(float(p.y-180),float(p.x-180))*1800/3.14159265358979323846f);
    if(!pressed){pressed=true;tuning=true;angle=a;remainder=0;lv_obj_clear_flag(tuneOverlay,LV_OBJ_FLAG_HIDDEN);}
    else {const int delta=FmDxDial::Delta(a,angle);angle=a;
        if(delta<=600&&delta>=-600){remainder+=delta*DIAL_SENSITIVITY_PERCENT;const int ticks=remainder/DIAL_STEP_SCALED;remainder%=DIAL_STEP_SCALED;
            if(ticks){OwrxSnapshot s;Owrx_GetSnapshot(s);int64_t hz=int64_t(s.frequency)+int64_t(ticks)*s.step;hz=std::min<int64_t>(s.maximum,std::max<int64_t>(s.minimum,hz));Owrx_Tune(uint32_t(hz));}}
        else remainder=0;
    }
    PositionDot(a);OwrxSnapshot s;Owrx_GetSnapshot(s);FormatFrequency(tuneFrequency,s.frequency);FormatFrequency(frequencyLabel,s.frequency);
}
void Tick(lv_timer_t *){if(tuning&&!pressed&&uint32_t(millis()-releasedAt)>=1000){tuning=false;lv_obj_add_flag(tuneOverlay,LV_OBJ_FLAG_HIDDEN);}}
void Ring(lv_obj_t *parent){auto arc=lv_arc_create(parent);lv_obj_remove_style_all(arc);lv_obj_set_size(arc,352,352);lv_obj_center(arc);lv_arc_set_bg_angles(arc,0,360);lv_obj_set_style_arc_color(arc,C(OUTLINE),LV_PART_MAIN);lv_obj_set_style_arc_width(arc,2,LV_PART_MAIN);lv_obj_set_style_arc_opa(arc,LV_OPA_TRANSP,LV_PART_INDICATOR);lv_obj_remove_style(arc,nullptr,LV_PART_KNOB);lv_obj_clear_flag(arc,LV_OBJ_FLAG_CLICKABLE);}
} // namespace
lv_obj_t *OwrxScreen_Create(){
    Owrx_Init();
    screen=lv_obj_create(nullptr);lv_obj_clear_flag(screen,LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_bg_color(screen,C(BG),0);
    Label(screen,"SDR",80,28,200,&lv_font_montserrat_20,ICE);
    auto server=Button(screen,"Select server",70,56,220,30,[](lv_event_t *){OpenMenu(3);});serverLabel=lv_obj_get_child(server,0);
    auto band=Button(screen,"Select band",70,92,220,30,[](lv_event_t *){OpenMenu(0);});profileLabel=lv_obj_get_child(band,0);
    statusLabel=Label(screen,"Disconnected",40,129,280,&lv_font_montserrat_14,MUTED);
    frequencyLabel=Label(screen,"27.2050",28,150,304,&ui_font_k2_50,MINT);
    signalLabel=Label(screen,"MHz",50,210,260,&lv_font_montserrat_14,MUTED);
    auto mode=Button(screen,"AM",77,230,87,33,[](lv_event_t *){OpenMenu(1);});modeLabel=lv_obj_get_child(mode,0);
    auto step=Button(screen,"1 kHz",176,230,107,33,[](lv_event_t *){OpenMenu(2);});stepLabel=lv_obj_get_child(step,0);
    auto power=Button(screen,"CONNECT",90,277,180,38,[](lv_event_t *){OwrxSnapshot s;Owrx_GetSnapshot(s);Owrx_SetEnabled(!s.enabled);OwrxScreen_Refresh();});powerLabel=lv_obj_get_child(power,0);
    Ring(screen);
    auto rim=lv_obj_create(screen);lv_obj_remove_style_all(rim);lv_obj_set_size(rim,360,360);lv_obj_set_pos(rim,0,0);lv_obj_clear_flag(rim,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(rim,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_ADV_HITTEST);lv_obj_add_event_cb(rim,RimEvent,LV_EVENT_ALL,nullptr);
    tuneOverlay=lv_obj_create(screen);lv_obj_remove_style_all(tuneOverlay);lv_obj_set_size(tuneOverlay,360,360);lv_obj_set_style_bg_color(tuneOverlay,C(BG),0);lv_obj_set_style_bg_opa(tuneOverlay,LV_OPA_COVER,0);lv_obj_clear_flag(tuneOverlay,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(tuneOverlay,LV_OBJ_FLAG_HIDDEN);
    Ring(tuneOverlay);Label(tuneOverlay,"TUNE SDR",70,96,220,&lv_font_montserrat_18,ICE);
    tuneFrequency=Label(tuneOverlay,"",18,151,324,&ui_font_k2_50,MINT);Label(tuneOverlay,"MHz",90,221,180,&lv_font_montserrat_16,MUTED);
    dot=lv_obj_create(tuneOverlay);lv_obj_remove_style_all(dot);lv_obj_set_size(dot,8,8);lv_obj_clear_flag(dot,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);lv_obj_set_style_radius(dot,LV_RADIUS_CIRCLE,0);lv_obj_set_style_bg_color(dot,C(MINT),0);lv_obj_set_style_bg_opa(dot,LV_OPA_COVER,0);lv_obj_set_style_shadow_color(dot,C(MINT),0);lv_obj_set_style_shadow_width(dot,8,0);lv_obj_set_style_shadow_opa(dot,LV_OPA_40,0);PositionDot(-900);
    menu=lv_obj_create(screen);lv_obj_remove_style_all(menu);lv_obj_set_size(menu,360,360);lv_obj_set_style_bg_color(menu,C(BG),0);lv_obj_set_style_bg_opa(menu,LV_OPA_COVER,0);lv_obj_clear_flag(menu,LV_OBJ_FLAG_SCROLLABLE);lv_obj_add_flag(menu,LV_OBJ_FLAG_HIDDEN);
    menuTitle=Label(menu,"SDR BANDS",60,41,240,&lv_font_montserrat_18,ICE);
    list=lv_obj_create(menu);lv_obj_remove_style_all(list);lv_obj_set_pos(list,57,85);lv_obj_set_size(list,246,174);lv_obj_clear_flag(list,LV_OBJ_FLAG_SCROLLABLE);
    Button(menu,LV_SYMBOL_LEFT,74,270,44,32,[](lv_event_t *){if(menuPage)--menuPage;RebuildMenu();});
    pageLabel=Label(menu,"",125,277,110,&lv_font_montserrat_14,MUTED);
    Button(menu,LV_SYMBOL_RIGHT,242,270,44,32,[](lv_event_t *){++menuPage;RebuildMenu();});
    Button(menu,"BACK",125,311,110,32,[](lv_event_t *){if(menuKind==4){menuKind=3;menuPage=0;RebuildMenu();}else lv_obj_add_flag(menu,LV_OBJ_FLAG_HIDDEN);});
    lv_timer_create(Tick,50,nullptr);OwrxScreen_Refresh();return screen;
}
void OwrxScreen_Refresh(){
    if(!screen)return;OwrxSnapshot s;Owrx_GetSnapshot(s);
    const auto &server=OWRX_SERVERS[s.serverIndex<OWRX_SERVER_COUNT?s.serverIndex:0];
    lv_label_set_text(statusLabel,s.status);lv_obj_set_style_text_color(statusLabel,C(s.connected?MINT:MUTED),0);
    char serverText[160];snprintf(serverText,sizeof(serverText),"%s / %s",server.name,server.city);lv_label_set_text(serverLabel,serverText);
    lv_label_set_text(profileLabel,s.profileName);lv_label_set_text(powerLabel,s.enabled?LV_SYMBOL_POWER " DISCONNECT":LV_SYMBOL_POWER " CONNECT");
    if(s.haveConfig)FormatFrequency(frequencyLabel,s.frequency);else lv_label_set_text(frequencyLabel,"--.----");
    char text[64];if(s.connected)snprintf(text,sizeof(text),"MHz  /  %.1f dB",s.signal);else if(s.haveConfig)snprintf(text,sizeof(text),"%.3f - %.3f MHz",s.minimum/1e6,s.maximum/1e6);else strlcpy(text,server.host,sizeof(text));lv_label_set_text(signalLabel,text);
    for(unsigned i=0;i<5;++i)if(!strcmp(s.mode,modes[i]))lv_label_set_text(modeLabel,modeNames[i]);
    if(s.step%1000==0)snprintf(text,sizeof(text),"%lu kHz",(unsigned long)(s.step/1000));
    else snprintf(text,sizeof(text),"%lu Hz",(unsigned long)s.step);
    lv_label_set_text(stepLabel,text);
    if(!lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN)&&menuKind==0&&profilesRevision!=s.profilesRevision)RebuildMenu();
}
void OwrxScreen_SetActive(bool value){active=value;}
bool OwrxScreen_BlocksNavigation(){return tuning||(menu&&!lv_obj_has_flag(menu,LV_OBJ_FLAG_HIDDEN));}
