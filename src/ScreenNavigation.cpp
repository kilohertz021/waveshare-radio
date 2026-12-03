#include "ScreenNavigation.h"

#include <lvgl.h>
#include <initializer_list>
#include <stdint.h>
#include <time.h>
#include <cmath>

#include "AudioPlayer.h"
#include "fonts.h"
#include "screens.h"
#include "WeatherService.h"
#include "WiFiManager.h"
#include "FmDxService.h"
#include "FmDxDial.h"
#include "OtaService.h"
#include "OwrxScreen.h"

namespace {
constexpr uint32_t BACKGROUND = 0x06151E;
constexpr uint32_t PANEL = 0x0B202B;
constexpr uint32_t OUTLINE = 0x234551;
constexpr uint32_t TEXT = 0xE2EDF2;
constexpr uint32_t MUTED = 0x8CA3B2;
constexpr uint32_t MINT = 0x80EED0;
constexpr uint32_t ICE = 0xA4DCF0;

enum class Page : uint8_t { Player, FmDx, Sdr, Weather, System };
constexpr unsigned PAGE_COUNT = 5;

lv_obj_t *weatherScreen = nullptr;
lv_obj_t *systemScreen = nullptr;
lv_obj_t *sdrScreen = nullptr;
lv_obj_t *fmScreen = nullptr, *fmStatus = nullptr, *fmStation = nullptr, *fmSignal = nullptr;
lv_obj_t *fmFrequency = nullptr, *fmPowerLabel = nullptr, *fmServerLabel = nullptr;
lv_obj_t *fmTuneOverlay = nullptr, *fmTuneFrequency = nullptr, *fmTuneDot = nullptr;
FmDxDial fmDial;
bool fmDialPressed = false, fmTuneVisible = false;
uint32_t fmDialReleasedAt = 0;
lv_obj_t *fmMenu = nullptr, *fmList = nullptr, *fmCatalogStatus = nullptr, *fmCatalogPage = nullptr;
uint16_t fmListPage = 0, fmCatalogRevision = UINT16_MAX;
uint32_t fmLastTouch = 0;
bool fmWasLoading = false;
lv_obj_t *systemNetwork = nullptr;
lv_obj_t *systemConnection = nullptr;
lv_obj_t *systemHomeButton = nullptr;
lv_obj_t *systemPhoneButton = nullptr;
lv_obj_t *systemHelp = nullptr;
lv_obj_t *otaOverlay = nullptr, *otaMessage = nullptr, *otaAddress = nullptr, *otaCode = nullptr;
lv_obj_t *otaRemaining = nullptr, *otaProgress = nullptr, *otaClose = nullptr;
bool otaDialogRequested = false;
lv_obj_t *weatherTemperature = nullptr;
lv_obj_t *weatherHumidity = nullptr;
lv_obj_t *weatherWind = nullptr;
lv_obj_t *weatherUpdated = nullptr;
lv_obj_t *weatherSun = nullptr;
lv_obj_t *weatherMoon = nullptr;
lv_obj_t *weatherCloud = nullptr;
lv_obj_t *weatherRain = nullptr;
lv_obj_t *weatherSnow = nullptr;
lv_obj_t *weatherFog = nullptr;
lv_obj_t *weatherThunder = nullptr;
lv_obj_t *weatherUnknown = nullptr;
lv_obj_t *radioModeIcon = nullptr;
Page currentPage = Page::Player;

void RefreshWeatherData();
void RefreshSystem();
void RefreshFmDx();
void RefreshOta();

void UpdateRadioModeIcon(lv_event_t * = nullptr) {
    if (!radioModeIcon) return;
    if (lv_obj_has_state(objects.button_mode, LV_STATE_CHECKED))
        lv_obj_add_flag(radioModeIcon, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(radioModeIcon, LV_OBJ_FLAG_HIDDEN);
}

lv_color_t Color(uint32_t value) { return lv_color_hex(value); }

// Preserve gesture propagation through decorations, but leave the roller's
// vertical scrolling and interactive controls to LVGL.
void PrepareGestures(lv_obj_t *object) {
    // LVGL walks up until it finds an object WITHOUT GESTURE_BUBBLE.
    // A root with this flag would send the gesture past the screen to nullptr.
    if (lv_obj_get_parent(object)) {
        lv_obj_add_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE);
    } else {
        lv_obj_clear_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE);
    }
    const uint32_t count = lv_obj_get_child_cnt(object);
    for (uint32_t i = 0; i < count; ++i) {
        PrepareGestures(lv_obj_get_child(object, i));
    }
}

lv_obj_t *Label(lv_obj_t *parent, const char *text, int x, int y, int width,
                const lv_font_t *font, uint32_t color) {
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, width);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, Color(color), 0);
    lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(label, text);
    return label;
}

void RefreshScreens(lv_timer_t *) {
    RefreshOta();
    UpdateRadioModeIcon();
    if (currentPage == Page::Weather) RefreshWeatherData();
    else if (currentPage == Page::System) RefreshSystem();
    else if (currentPage == Page::FmDx) RefreshFmDx();
    else if (currentPage == Page::Sdr) OwrxScreen_Refresh();
}

void NavigateTo(Page page) {
    if (page == currentPage || lv_disp_get_scr_prev(nullptr) != nullptr) return;
    if (currentPage == Page::FmDx && fmTuneVisible) return;
    if (currentPage == Page::Sdr && OwrxScreen_BlocksNavigation()) return;

    // An open volume/brightness control owns the current touch interaction.
    if (lv_obj_has_state(objects.container_brivol_controlls, LV_STATE_CHECKED)) return;

    lv_indev_t *input = lv_indev_get_act();
    if (input) lv_indev_wait_release(input);

    const bool movingLeft = static_cast<unsigned>(page) > static_cast<unsigned>(currentPage);
    currentPage = page;
    OwrxScreen_SetActive(page == Page::Sdr);
    RefreshScreens(nullptr);
    lv_obj_t *target = page == Page::Player ? objects.main :
                       page == Page::Weather ? weatherScreen :
                       page == Page::System ? systemScreen : page == Page::Sdr ? sdrScreen : fmScreen;
    lv_scr_load_anim(target,
                     movingLeft ? LV_SCR_LOAD_ANIM_MOVE_LEFT : LV_SCR_LOAD_ANIM_MOVE_RIGHT,
                     180, 0, false);
    // Screens stay alive. UIController retains valid player pointers and
    // the audio task keeps running; navigation never calls AudioPlayer_SetMode.
}

void GestureCallback(lv_event_t *) {
    if (currentPage == Page::Sdr && OwrxScreen_BlocksNavigation()) return;
    if (currentPage == Page::FmDx && fmTuneVisible) return;
    if (currentPage == Page::FmDx && fmMenu && !lv_obj_has_flag(fmMenu, LV_OBJ_FLAG_HIDDEN)) return;
    lv_indev_t *input = lv_indev_get_act();
    if (!input) return;
    const lv_dir_t direction = lv_indev_get_gesture_dir(input);
    if (direction == LV_DIR_LEFT && static_cast<unsigned>(currentPage) + 1 < PAGE_COUNT) {
        NavigateTo(static_cast<Page>(static_cast<unsigned>(currentPage) + 1));
    } else if (direction == LV_DIR_RIGHT && currentPage != Page::Player) {
        NavigateTo(static_cast<Page>(static_cast<unsigned>(currentPage) - 1));
    }
}

void PageButtonCallback(lv_event_t *event) {
    const uintptr_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
    if (index < PAGE_COUNT) NavigateTo(static_cast<Page>(index));
}

void AddPageDots(lv_obj_t *screen, Page selectedPage) {
    for (uintptr_t i = 0; i < PAGE_COUNT; ++i) {
        lv_obj_t *button = lv_btn_create(screen);
        lv_obj_remove_style_all(button);
        const float radians=(90.0f+((PAGE_COUNT-1)/2.0f-float(i))*8.0f)*3.14159265358979323846f/180.0f;
        const int x=180+std::lround(160.0f*std::cos(radians));
        const int y=180+std::lround(160.0f*std::sin(radians));
        lv_obj_set_pos(button,x-12,y-8);
        lv_obj_set_size(button,24,16);
        lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(button, PageButtonCallback, LV_EVENT_CLICKED,
                            reinterpret_cast<void *>(i));
        lv_obj_t *dot = lv_obj_create(button);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_center(dot);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(dot,
            Color(i == static_cast<uintptr_t>(selectedPage) ? MINT : OUTLINE), 0);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
}

void StyleSymbolButton(lv_obj_t *button, const char *normalSymbol,
                       const char *checkedSymbol, bool filled) {
    // Override every relevant state: generated pressed/checked styles otherwise
    // restore the old colors or hide the background icon while pressed.
    constexpr lv_state_t states[] = {LV_STATE_DEFAULT, LV_STATE_CHECKED,
        LV_STATE_PRESSED, LV_STATE_CHECKED | LV_STATE_PRESSED};
    for (lv_state_t state : states) {
        const bool checked = (state & LV_STATE_CHECKED) != 0;
        const bool pressed = (state & LV_STATE_PRESSED) != 0;
        lv_obj_set_style_bg_img_src(button, checked ? checkedSymbol : normalSymbol, state);
        lv_obj_set_style_bg_img_opa(button, LV_OPA_COVER, state);
        lv_obj_set_style_text_font(button, &lv_font_montserrat_18, state);
        lv_obj_set_style_text_color(button, Color(pressed ? MINT : ICE), state);
        lv_obj_set_style_opa(button, LV_OPA_COVER, state);
        lv_obj_set_style_bg_color(button, Color(pressed ? OUTLINE : PANEL), state);
        lv_obj_set_style_bg_opa(button, filled ? LV_OPA_COVER : LV_OPA_TRANSP, state);
        lv_obj_set_style_bg_grad_dir(button, LV_GRAD_DIR_NONE, state);
        lv_obj_set_style_border_width(button, filled ? 1 : 0, state);
        lv_obj_set_style_border_color(button, Color(checked || pressed ? MINT : ICE), state);
        lv_obj_set_style_shadow_width(button, 0, state);
        lv_obj_set_style_outline_width(button, 0, state);
        lv_obj_set_style_color_filter_opa(button, LV_OPA_TRANSP, state);
    }
}

void CreateRadioModeIcon() {
    radioModeIcon = lv_obj_create(objects.button_mode);
    lv_obj_remove_style_all(radioModeIcon);
    lv_obj_set_size(radioModeIcon, 44, 44);
    lv_obj_center(radioModeIcon);
    lv_obj_clear_flag(radioModeIcon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    static const lv_point_t tower[] = {{22, 17}, {14, 42}, {30, 42}, {22, 17}};
    static const lv_point_t braces[] = {{18, 29}, {27, 35}, {16, 35}, {25, 25}, {19, 25}};
    for (unsigned i = 0; i < 2; ++i) {
        lv_obj_t *line = lv_line_create(radioModeIcon);
        lv_line_set_points(line, i == 0 ? tower : braces, i == 0 ? 4 : 5);
        lv_obj_set_style_line_width(line, 2, 0);
        lv_obj_set_style_line_color(line, Color(ICE), 0);
        lv_obj_set_style_line_rounded(line, true, 0);
    }
    lv_obj_t *tip = lv_obj_create(radioModeIcon);
    lv_obj_remove_style_all(tip);
    lv_obj_set_pos(tip, 19, 10);
    lv_obj_set_size(tip, 6, 6);
    lv_obj_set_style_radius(tip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(tip, Color(MINT), 0);
    lv_obj_set_style_bg_opa(tip, LV_OPA_COVER, 0);
    lv_obj_clear_flag(tip, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    for (int radius : {12, 18}) {
        for (bool right : {false, true}) {
            lv_obj_t *wave = lv_arc_create(radioModeIcon);
            lv_obj_remove_style_all(wave);
            lv_obj_set_pos(wave, 22 - radius, 13 - radius);
            lv_obj_set_size(wave, radius * 2, radius * 2);
            lv_arc_set_bg_angles(wave, right ? 315 : 135, right ? 45 : 225);
            lv_obj_set_style_arc_width(wave, 2, LV_PART_MAIN);
            lv_obj_set_style_arc_color(wave, Color(ICE), LV_PART_MAIN);
            lv_obj_set_style_arc_opa(wave, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_arc_rounded(wave, true, LV_PART_MAIN);
            lv_obj_set_style_arc_opa(wave, LV_OPA_TRANSP, LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(wave, LV_OPA_TRANSP, LV_PART_KNOB);
            lv_obj_clear_flag(wave, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        }
    }
    lv_obj_add_event_cb(objects.button_mode, UpdateRadioModeIcon, LV_EVENT_VALUE_CHANGED, nullptr);
    UpdateRadioModeIcon();
}

void StylePlayer() {
    lv_obj_set_style_bg_color(objects.main, Color(BACKGROUND), 0);
    lv_obj_set_style_text_color(objects.main, Color(TEXT), 0);

    lv_obj_set_pos(objects.label_time, 70, 69);
    lv_obj_set_width(objects.label_time, 220);
    lv_obj_set_style_text_font(objects.label_time, &lv_font_montserrat_40, 0);
    lv_obj_set_y(objects.label_date, 119);
    lv_obj_set_style_text_font(objects.label_date, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(objects.label_time, Color(TEXT), 0);
    lv_obj_set_style_text_color(objects.label_date, Color(MUTED), 0);
    lv_obj_set_style_text_color(objects.label_playbackinfo, Color(ICE), 0);
    lv_obj_set_style_text_color(objects.label_playbacktime, Color(MUTED), 0);
    lv_obj_set_style_text_color(objects.label_wifi, Color(MUTED), 0);
    lv_obj_set_style_text_color(objects.label_battery, Color(MUTED), 0);

    for (lv_obj_t *arc : {objects.arc_brightness, objects.arc_volume}) {
        lv_obj_set_style_arc_color(arc, Color(OUTLINE), LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, Color(MINT), LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
    }

    lv_obj_set_style_bg_color(objects.bar_status, Color(OUTLINE), LV_PART_MAIN);
    lv_obj_set_y(objects.bar_status, 151);
    lv_obj_set_height(objects.bar_status, 6);
    lv_obj_set_y(objects.label_playbackinfo, 164);
    lv_obj_set_y(objects.label_playbacktime, 164);
    lv_obj_set_style_text_font(objects.label_playbackinfo, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_font(objects.label_playbacktime, &lv_font_montserrat_16, 0);
    lv_obj_set_y(objects.container_playback_controlls, 185);
    lv_obj_set_height(objects.container_playback_controlls, 62);
    lv_obj_set_style_bg_color(objects.bar_status, Color(MINT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(objects.bar_battery, Color(MINT), LV_PART_INDICATOR);

    for (lv_obj_t *image : {objects.icon_brightness, objects.icon_brightness_1,
                            objects.image_battery, objects.image_wifi}) {
        lv_obj_set_style_img_recolor(image, Color(ICE), 0);
        lv_obj_set_style_img_recolor_opa(image, LV_OPA_COVER, 0);
    }

    lv_obj_set_style_text_color(objects.roller_list, Color(MUTED), LV_PART_MAIN);
    lv_obj_set_style_text_color(objects.roller_list, Color(MINT), LV_PART_SELECTED);
    lv_obj_set_style_text_opa(objects.roller_list, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_pos(objects.roller_list, 60, 249);
    lv_obj_set_size(objects.roller_list, 240, 85);
    lv_obj_set_style_text_font(objects.roller_list, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_obj_set_style_text_font(objects.roller_list, &lv_font_montserrat_20, LV_PART_SELECTED);
    lv_obj_set_style_text_line_space(objects.roller_list, 8, LV_PART_MAIN);

    for (lv_obj_t *button : {objects.button_previous, objects.button_playpause,
                             objects.button_next, objects.button_mode}) {
        lv_obj_set_style_bg_img_recolor(button, Color(ICE), 0);
        lv_obj_set_style_bg_img_recolor_opa(button, LV_OPA_COVER, 0);
        lv_obj_set_style_shadow_width(button, 0, 0);
    }
    // Font symbols retain contrast without recoloring the opaque circles in
    // the original PNG play/pause assets into a single solid disc.
    StyleSymbolButton(objects.button_playpause, LV_SYMBOL_PLAY, LV_SYMBOL_PAUSE, true);
    StyleSymbolButton(objects.button_mode, nullptr, LV_SYMBOL_AUDIO, false);
    CreateRadioModeIcon();
    lv_obj_set_style_bg_color(objects.container_brivol_controlls, Color(BACKGROUND), 0);
    lv_obj_set_style_arc_color(objects.arc_brivol_controlls, Color(OUTLINE), LV_PART_MAIN);
    lv_obj_set_style_arc_color(objects.arc_brivol_controlls, Color(MINT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(objects.arc_brivol_controlls, Color(MINT), LV_PART_KNOB);
    lv_obj_set_style_border_color(objects.arc_brivol_controlls, Color(BACKGROUND), LV_PART_KNOB);
    lv_obj_set_style_text_color(objects.label_brivol_controlls, Color(TEXT), 0);

    // These containers must not capture scroll gestures before the screen.
    for (lv_obj_t *object : {objects.container_playback_controlls,
                             objects.container_brivol_controlls,
                             objects.button_volume, objects.button_brightness}) {
        lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
    }
    AddPageDots(objects.main, Page::Player);
}

void CloudPart(lv_obj_t *parent, int x, int y, int width, int height) {
    lv_obj_t *part = lv_obj_create(parent);
    lv_obj_remove_style_all(part);
    lv_obj_set_pos(part, x, y);
    lv_obj_set_size(part, width, height);
    lv_obj_set_style_radius(part, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(part, Color(ICE), 0);
    lv_obj_set_style_bg_opa(part, LV_OPA_COVER, 0);
    lv_obj_clear_flag(part, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
}

lv_obj_t *IconGroup(lv_obj_t *parent, int x, int y, int width, int height) {
    lv_obj_t *group = lv_obj_create(parent);
    lv_obj_remove_style_all(group);
    lv_obj_set_pos(group, x, y);
    lv_obj_set_size(group, width, height);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return group;
}

void IconLine(lv_obj_t *parent, const lv_point_t *points, uint32_t color) {
    lv_obj_t *line = lv_line_create(parent);
    lv_line_set_points(line, points, 2);
    lv_obj_set_style_line_width(line, 2, 0);
    lv_obj_set_style_line_rounded(line, true, 0);
    lv_obj_set_style_line_color(line, Color(color), 0);
}

void Visible(lv_obj_t *object, bool visible) {
    if (visible) lv_obj_clear_flag(object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
}

void UpdateWeatherIcon(WeatherIcon icon, bool isDay) {
    static bool initialized = false;
    static WeatherIcon previousIcon = WeatherIcon::Unknown;
    static bool previousDay = true;
    if (initialized && icon == previousIcon && isDay == previousDay) return;
    initialized = true;
    previousIcon = icon;
    previousDay = isDay;

    const bool clear = icon == WeatherIcon::Clear;
    const bool partly = icon == WeatherIcon::PartlyCloudy;
    Visible(weatherSun, (clear || partly) && isDay);
    Visible(weatherMoon, (clear || partly) && !isDay);
    lv_obj_set_x(weatherSun, clear ? 24 : 0);
    lv_obj_set_x(weatherMoon, clear ? 24 : 0);
    Visible(weatherCloud, !clear && icon != WeatherIcon::Unknown);
    Visible(weatherRain, icon == WeatherIcon::Rain);
    Visible(weatherSnow, icon == WeatherIcon::Snow);
    Visible(weatherFog, icon == WeatherIcon::Fog);
    Visible(weatherThunder, icon == WeatherIcon::Thunder);
    Visible(weatherUnknown, icon == WeatherIcon::Unknown);
}

void CreateWeatherIcon() {
    constexpr uint32_t SUN = 0xF3D184;
    lv_obj_t *icon = IconGroup(weatherScreen, 130, 99, 100, 58);
    weatherSun = IconGroup(icon, 24, 0, 52, 54);
    CloudPart(weatherSun, 10, 10, 32, 32);
    lv_obj_set_style_bg_color(lv_obj_get_child(weatherSun, 0), Color(SUN), 0);
    static const lv_point_t rays[][2] = {
        {{26, 0}, {26, 6}}, {{26, 46}, {26, 52}},
        {{0, 26}, {6, 26}}, {{46, 26}, {52, 26}},
        {{7, 7}, {11, 11}}, {{41, 41}, {45, 45}},
        {{7, 45}, {11, 41}}, {{41, 11}, {45, 7}}
    };
    for (const auto &ray : rays) IconLine(weatherSun, ray, SUN);

    weatherMoon = IconGroup(icon, 24, 0, 52, 54);
    CloudPart(weatherMoon, 10, 10, 32, 32);
    CloudPart(weatherMoon, 22, 4, 32, 32);
    lv_obj_set_style_bg_color(lv_obj_get_child(weatherMoon, 1), Color(BACKGROUND), 0);

    weatherCloud = IconGroup(icon, 0, 0, 100, 58);
    CloudPart(weatherCloud, 24, 21, 32, 24);
    CloudPart(weatherCloud, 43, 10, 36, 36);
    CloudPart(weatherCloud, 64, 26, 26, 20);
    CloudPart(weatherCloud, 36, 32, 40, 14);

    weatherRain = IconGroup(icon, 0, 0, 100, 58);
    static const lv_point_t rain[][2] = {
        {{37, 48}, {33, 55}}, {{54, 48}, {50, 55}}, {{71, 48}, {67, 55}}
    };
    for (const auto &drop : rain) IconLine(weatherRain, drop, ICE);
    weatherSnow = Label(icon, "* * *", 24, 40, 65, &lv_font_montserrat_18, ICE);
    weatherFog = IconGroup(icon, 0, 0, 100, 58);
    static const lv_point_t fog[][2] = {{{22, 48}, {88, 48}}, {{29, 55}, {81, 55}}};
    for (const auto &line : fog) IconLine(weatherFog, line, MUTED);
    weatherThunder = Label(icon, LV_SYMBOL_CHARGE, 41, 36, 30,
                            &lv_font_montserrat_18, SUN);
    weatherUnknown = Label(icon, "...", 0, 14, 100, &lv_font_montserrat_18, MUTED);
    UpdateWeatherIcon(WeatherIcon::Unknown, true);
}

void RefreshWeatherData() {
    WeatherSnapshot weather;
    Weather_GetSnapshot(weather);
    char text[80];
    if (!weather.available) {
        lv_label_set_text(weatherTemperature, "--");
        lv_label_set_text(weatherHumidity, "Humidity --%");
        lv_label_set_text(weatherWind, "Wind -- m/s");
        UpdateWeatherIcon(WeatherIcon::Unknown, true);
        const char *status = "Connecting...";
        switch (weather.status) {
            case WeatherStatus::WaitingForWiFi: status = "Waiting for Wi-Fi"; break;
            case WeatherStatus::WaitingForTime: status = "Syncing time..."; break;
            case WeatherStatus::Updating: status = "Updating..."; break;
            case WeatherStatus::Retry: case WeatherStatus::Unavailable:
                status = "Weather unavailable"; break;
            default: break;
        }
        snprintf(text, sizeof(text), "%s / Open-Meteo", status);
        lv_label_set_text(weatherUpdated, text);
        return;
    }

    // Avoid displaying a negative zero when a tiny value rounds to 0.0.
    const float temperature = weather.data.temperatureC > -0.05f && weather.data.temperatureC < 0.05f
        ? 0.0f : weather.data.temperatureC;
    snprintf(text, sizeof(text), "%+.1f", temperature);
    lv_label_set_text(weatherTemperature, text);
    snprintf(text, sizeof(text), "Humidity %u%%", weather.data.humidityPercent);
    lv_label_set_text(weatherHumidity, text);
    if (weather.data.windSpeedMs < 0.05f) {
        snprintf(text, sizeof(text), "Wind 0.0 m/s / calm");
    } else {
        snprintf(text, sizeof(text), "Wind %.1f m/s %s", weather.data.windSpeedMs,
                 Weather_WindDirection(weather.data.windDirectionDegrees));
    }
    lv_label_set_text(weatherWind, text);
    UpdateWeatherIcon(Weather_IconForCode(weather.data.code), weather.data.isDay);

    const time_t timestamp = static_cast<time_t>(weather.data.observedAtUnix);
    struct tm observed = {};
    char updated[8] = "--:--";
    if (localtime_r(&timestamp, &observed)) strftime(updated, sizeof(updated), "%H:%M", &observed);
    const bool stale = weather.status == WeatherStatus::Retry ||
        static_cast<uint32_t>(millis() - weather.receivedAtMs) > 30 * 60 * 1000;
    const char *prefix = weather.status == WeatherStatus::WaitingForWiFi ? "Offline " :
                         stale ? "Saved " : "";
    snprintf(text, sizeof(text), "%s%s / Open-Meteo", prefix, updated);
    lv_label_set_text(weatherUpdated, text);
}

void CreateWeatherScreen() {
    weatherScreen = lv_obj_create(nullptr);
    lv_obj_clear_flag(weatherScreen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(weatherScreen, Color(BACKGROUND), 0);
    lv_obj_set_style_text_color(weatherScreen, Color(TEXT), 0);

    lv_obj_t *heading = Label(weatherScreen, "NOVI SAD", 70, 77, 220,
                              &lv_font_montserrat_18, ICE);
    lv_obj_set_style_text_letter_space(heading, 2, 0);

    CreateWeatherIcon();
    lv_obj_t *temperatureRow = IconGroup(weatherScreen, 50, 154, 260, 54);
    lv_obj_set_flex_flow(temperatureRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(temperatureRow, LV_FLEX_ALIGN_CENTER,
                         LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(temperatureRow, 6, 0);
    weatherTemperature = Label(temperatureRow, "--", 0, 0, LV_SIZE_CONTENT, &ui_font_k2_50, TEXT);
    Label(temperatureRow, "\xC2\xB0" "C", 0, 0, LV_SIZE_CONTENT, &lv_font_montserrat_18, ICE);
    weatherHumidity = Label(weatherScreen, "Humidity --%", 40, 210, 280,
                             &lv_font_montserrat_14, MUTED);
    weatherWind = Label(weatherScreen, "Wind -- m/s", 40, 230, 280,
                         &lv_font_montserrat_14, MUTED);
    weatherUpdated = Label(weatherScreen, "Connecting... / Open-Meteo", 30, 251, 300,
                            &lv_font_montserrat_14, MUTED);

    AddPageDots(weatherScreen, Page::Weather);
}

void RefreshSystem() {
    WiFiSystemStatus status;
    WiFi_GetSystemStatus(status);
    const bool configured = status.selectedProfile == 0 ? status.homeConfigured : status.phoneConfigured;
    const char *connecting = status.selectedProfile == 0 ? "Home: connecting..." : "Phone: connecting...";
    lv_label_set_text(systemNetwork, status.connected ? status.ssid :
                      configured ? connecting : "Profile not configured");
    lv_obj_set_style_text_color(systemNetwork, Color(status.connected ? MINT : MUTED), 0);
    char text[64];
    if (status.connected) snprintf(text, sizeof(text), "IP: %s", status.ip);
    else if (status.message[0]) strlcpy(text, status.message, sizeof(text));
    else snprintf(text, sizeof(text), "Selected: %s", status.selectedProfile == 0 ? "Home" : "Phone");
    lv_label_set_text(systemConnection, text);
    lv_obj_t *buttons[] = {systemHomeButton, systemPhoneButton};
    const bool enabled[] = {status.homeConfigured, status.phoneConfigured};
    for (unsigned i = 0; i < 2; ++i) {
        if (enabled[i]) lv_obj_clear_state(buttons[i], LV_STATE_DISABLED);
        else lv_obj_add_state(buttons[i], LV_STATE_DISABLED);
        if (i == status.selectedProfile) lv_obj_add_state(buttons[i], LV_STATE_CHECKED);
        else lv_obj_clear_state(buttons[i], LV_STATE_CHECKED);
    }
    lv_label_set_text(systemHelp, !status.phoneConfigured ? "Phone profile not configured" :
                      "Tap a profile to switch");
}

lv_obj_t *ProfileButton(const char *title, int y, uintptr_t profile) {
    lv_obj_t *button = lv_btn_create(systemScreen);
    lv_obj_set_pos(button, 70, y);
    lv_obj_set_size(button, 220, 44);
    lv_obj_set_style_bg_color(button, Color(PANEL), 0);
    lv_obj_set_style_bg_color(button, Color(OUTLINE), LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(button, Color(OUTLINE), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(button, Color(ICE), 0);
    lv_obj_set_style_border_color(button, Color(MINT), LV_STATE_CHECKED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_radius(button, 12, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_t *label = Label(button, title, 0, 0, LV_SIZE_CONTENT, &lv_font_montserrat_16, ICE);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, [](lv_event_t *event) {
        WiFi_SelectProfile(static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))));
    }, LV_EVENT_CLICKED, reinterpret_cast<void *>(profile));
    return button;
}

void CreateSystemScreen() {
    systemScreen = lv_obj_create(nullptr);
    lv_obj_clear_flag(systemScreen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(systemScreen, Color(BACKGROUND), 0);
    lv_obj_set_style_text_color(systemScreen, Color(TEXT), 0);
    Label(systemScreen, "NETWORK", 70, 52, 220, &lv_font_montserrat_20, ICE);
    Label(systemScreen, "WI-FI", 70, 86, 220, &lv_font_montserrat_14, MUTED);
    systemNetwork = Label(systemScreen, "Connecting...", 50, 112, 260,
                           &lv_font_montserrat_16, MINT);
    lv_label_set_long_mode(systemNetwork, LV_LABEL_LONG_DOT);
    systemConnection = Label(systemScreen, "", 50, 139, 260, &lv_font_montserrat_14, MUTED);
    systemHomeButton = ProfileButton("HOME", 164, 0);
    systemPhoneButton = ProfileButton("PHONE", 215, 1);
    systemHelp = Label(systemScreen, "", 35, 310, 290, &lv_font_montserrat_14, MUTED);
    AddPageDots(systemScreen, Page::System);
    RefreshSystem();
}
lv_obj_t *FmButton(lv_obj_t *parent, const char *text, int x, int y, int w, int h,
                   lv_event_cb_t callback) {
    lv_obj_t *button = lv_btn_create(parent);
    lv_obj_set_pos(button, x, y); lv_obj_set_size(button, w, h);
    lv_obj_set_style_bg_color(button, Color(PANEL), 0);
    lv_obj_set_style_bg_color(button, Color(OUTLINE), LV_STATE_PRESSED);
    lv_obj_set_style_border_color(button, Color(ICE), 0);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_radius(button, 12, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    auto label = Label(button, text, 0, 0, w - 12, &lv_font_montserrat_14, ICE);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT); lv_obj_center(label);
    if (callback) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, nullptr);
    return button;
}

void RefreshOta() {
    if (!otaOverlay) return;
    OtaStatus status; OtaService_GetStatus(status);
    if (!otaDialogRequested && !status.open && !status.updating) {
        lv_obj_add_flag(otaOverlay,LV_OBJ_FLAG_HIDDEN); return;
    }
    lv_obj_clear_flag(otaOverlay,LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(otaMessage,status.message);
    char address[48];
    if (status.open) snprintf(address,sizeof(address),"http://%s",status.ip);
    else strlcpy(address,"Wi-Fi update",sizeof(address));
    lv_label_set_text(otaAddress,address);
    lv_label_set_text(otaCode,status.code[0]?status.code:"--------");
    char text[56];
    if (status.updating) snprintf(text,sizeof(text),"Uploading: %u%%",status.progress);
    else if (status.open) snprintf(text,sizeof(text),"Window: %u:%02u",status.remainingSeconds/60,status.remainingSeconds%60);
    else strlcpy(text,"Update window closed",sizeof(text));
    lv_label_set_text(otaRemaining,text);
    lv_bar_set_value(otaProgress,status.progress,LV_ANIM_OFF);
    if (status.updating) lv_obj_add_state(otaClose,LV_STATE_DISABLED);
    else lv_obj_clear_state(otaClose,LV_STATE_DISABLED);
}

void CreateOtaOverlay() {
    FmButton(systemScreen,"UPDATE",90,266,180,35,[](lv_event_t *) {
        otaDialogRequested=true; OtaService_Open(); RefreshOta();
    });
    otaOverlay=lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(otaOverlay); lv_obj_set_size(otaOverlay,360,360);
    lv_obj_set_style_bg_color(otaOverlay,Color(BACKGROUND),0);
    lv_obj_set_style_bg_opa(otaOverlay,LV_OPA_COVER,0);
    lv_obj_clear_flag(otaOverlay,LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(otaOverlay,LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_HIDDEN);
    Label(otaOverlay,"FIRMWARE UPDATE",55,55,250,&lv_font_montserrat_20,ICE);
    Label(otaOverlay,"Open on your PC or phone",35,91,290,&lv_font_montserrat_14,MUTED);
    otaAddress=Label(otaOverlay,"",30,117,300,&lv_font_montserrat_18,MINT);
    Label(otaOverlay,"UPDATE CODE",60,151,240,&lv_font_montserrat_14,MUTED);
    otaCode=Label(otaOverlay,"--------",40,175,280,&lv_font_montserrat_20,ICE);
    otaRemaining=Label(otaOverlay,"",40,207,280,&lv_font_montserrat_14,MUTED);
    otaMessage=Label(otaOverlay,"",45,232,270,&lv_font_montserrat_14,TEXT);
    otaProgress=lv_bar_create(otaOverlay);
    lv_obj_set_pos(otaProgress,80,273); lv_obj_set_size(otaProgress,200,5);
    lv_obj_set_style_bg_color(otaProgress,Color(OUTLINE),LV_PART_MAIN);
    lv_obj_set_style_bg_color(otaProgress,Color(MINT),LV_PART_INDICATOR);
    otaClose=FmButton(otaOverlay,"CLOSE",100,295,160,37,[](lv_event_t *) {
        otaDialogRequested=false; OtaService_Close(); RefreshOta();
    });
}

void RebuildFmList() {
    FmDxSnapshot s; FmDx_GetSnapshot(s);
    constexpr unsigned perPage = 8;
    const unsigned pages = (s.serverCount + perPage - 1) / perPage;
    if (fmListPage >= pages) fmListPage = 0;
    lv_obj_clean(fmList);
    for (unsigned i = fmListPage * perPage; i < s.serverCount && i < (fmListPage + 1) * perPage; ++i) {
        FmDxServer server;
        if (!FmDx_GetServer(i, server)) continue;
        auto button = FmButton(fmList, i == 0 ? "kilohertz / YOUR SERVER" : server.name,
                              0, (i % perPage) * 45, 238, 41, nullptr);
        lv_obj_add_event_cb(button, [](lv_event_t *event) {
            auto index = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
            FmDx_SelectServer(index);
            lv_obj_add_flag(fmMenu, LV_OBJ_FLAG_HIDDEN);
            fmLastTouch = 0; RefreshFmDx();
        }, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<uintptr_t>(i)));
    }
    lv_obj_scroll_to_y(fmList, 0, LV_ANIM_OFF);
    char text[40]; snprintf(text, sizeof(text), "%u / %u", fmListPage + 1, pages);
    lv_label_set_text(fmCatalogPage, text);
    PrepareGestures(fmMenu);
}

void UpdateFmFrequencyLabels() {
    char text[20];
    if (fmDial.frequencyKhz % 100 == 0)
        snprintf(text, sizeof(text), "%ld.%ld", static_cast<long>(fmDial.frequencyKhz / 1000),
                 static_cast<long>((fmDial.frequencyKhz % 1000) / 100));
    else
        snprintf(text, sizeof(text), "%ld.%02ld", static_cast<long>(fmDial.frequencyKhz / 1000),
                 static_cast<long>((fmDial.frequencyKhz % 1000) / 10));
    lv_label_set_text(fmFrequency, text);
    lv_label_set_text(fmTuneFrequency, text);
}

void UpdateFmDialDot(int angle) {
    // This is the finger's position, never a scale of the tuned frequency.
    const float radians = float(angle) * (3.14159265358979323846f / 1800.0f);
    lv_obj_set_pos(fmTuneDot, 176 + std::lround(173.0f * std::cos(radians)),
                             176 + std::lround(173.0f * std::sin(radians)));
}

int FmTouchAngle(const lv_point_t &point) {
    return static_cast<int>(std::lround(std::atan2(float(point.y - 180), float(point.x - 180)) *
                                       (1800.0f / 3.14159265358979323846f)));
}

void FmRimEvent(lv_event_t *event) {
    const auto code = lv_event_get_code(event);
    if (code == LV_EVENT_HIT_TEST) {
        auto info = static_cast<lv_hit_test_info_t *>(lv_event_get_param(event));
        lv_area_t area; lv_obj_get_coords(lv_event_get_target(event), &area);
        info->res = info->res && FmDxDial::IsRim(info->point->x - area.x1, info->point->y - area.y1);
        return;
    }
    if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (fmDialPressed) {
            fmDialPressed = false;
            fmDialReleasedAt = millis();
            fmLastTouch = fmDialReleasedAt;
        }
        return;
    }
    if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING) return;
    if (currentPage != Page::FmDx || lv_disp_get_scr_prev(nullptr) ||
        !lv_obj_has_flag(fmMenu, LV_OBJ_FLAG_HIDDEN)) return;
    auto input = lv_indev_get_act();
    if (!input || lv_indev_get_type(input) != LV_INDEV_TYPE_POINTER) return;
    lv_point_t point; lv_indev_get_point(input, &point);
    if (code == LV_EVENT_PRESSED) {
        const int angle = FmTouchAngle(point);
        fmDial.Begin(angle, fmDial.frequencyKhz);
        UpdateFmDialDot(angle);
        fmDialPressed = true; fmTuneVisible = true;
        fmLastTouch = millis();
        lv_obj_clear_flag(fmTuneOverlay, LV_OBJ_FLAG_HIDDEN);
        UpdateFmFrequencyLabels();
    } else if (fmDialPressed) {
        const int dx = point.x - 180, dy = point.y - 180;
        if (dx * dx + dy * dy < 110 * 110) {
            fmDial.Rebase(); // Dragging through the centre must not flip the frequency.
            return;
        }
        const int angle = FmTouchAngle(point);
        UpdateFmDialDot(angle);
        if (fmDial.Move(angle)) {
            fmLastTouch = millis();
            FmDx_Tune(fmDial.frequencyKhz);
            UpdateFmFrequencyLabels();
        }
    }
}

void FmTuneTimer(lv_timer_t *) {
    if (fmTuneVisible && !fmDialPressed && uint32_t(millis() - fmDialReleasedAt) >= 1000) {
        fmTuneVisible = false;
        lv_obj_add_flag(fmTuneOverlay, LV_OBJ_FLAG_HIDDEN);
        RefreshFmDx();
    }
}

void CreateFmRim() {
    // This opaque overlay blocks hidden buttons during tuning and its 1s hold.
    fmTuneOverlay = lv_obj_create(fmScreen);
    lv_obj_remove_style_all(fmTuneOverlay);
    lv_obj_set_size(fmTuneOverlay, 360, 360);
    lv_obj_set_style_bg_color(fmTuneOverlay, Color(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(fmTuneOverlay, LV_OPA_COVER, 0);
    lv_obj_clear_flag(fmTuneOverlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(fmTuneOverlay, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);
    Label(fmTuneOverlay, "FM-DX", 80, 82, 200, &lv_font_montserrat_18, MUTED);
    fmTuneFrequency = Label(fmTuneOverlay, "", 25, 140, 310, &ui_font_k2_75, MINT);
    Label(fmTuneOverlay, "MHz", 80, 233, 200, &lv_font_montserrat_18, ICE);

    // The hit-tested annulus sits above the overlay but below the server list.
    // Its transparent centre leaves player buttons and centre swipes accessible.
    auto rim = lv_obj_create(fmScreen);
    lv_obj_remove_style_all(rim); lv_obj_set_size(rim, 360, 360);
    lv_obj_clear_flag(rim, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(rim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST | LV_OBJ_FLAG_PRESS_LOCK);
    lv_obj_add_event_cb(rim, FmRimEvent, LV_EVENT_ALL, nullptr);
    auto ring = lv_obj_create(rim);
    lv_obj_remove_style_all(ring);
    lv_obj_set_pos(ring, 6, 6); lv_obj_set_size(ring, 348, 348);
    lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 2, 0);
    lv_obj_set_style_border_color(ring, Color(ICE), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_50, 0);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    fmTuneDot = lv_obj_create(rim);
    lv_obj_remove_style_all(fmTuneDot); lv_obj_set_size(fmTuneDot, 8, 8);
    lv_obj_set_style_radius(fmTuneDot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(fmTuneDot, Color(MINT), 0);
    lv_obj_set_style_bg_opa(fmTuneDot, LV_OPA_COVER, 0);
    lv_obj_set_style_shadow_color(fmTuneDot, Color(MINT), 0);
    lv_obj_set_style_shadow_opa(fmTuneDot, LV_OPA_40, 0);
    lv_obj_set_style_shadow_width(fmTuneDot, 8, 0);
    lv_obj_clear_flag(fmTuneDot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    UpdateFmDialDot(-900);
    lv_timer_create(FmTuneTimer, 50, nullptr);
}

void RefreshFmDx() {
    FmDxSnapshot s; FmDx_GetSnapshot(s);
    lv_label_set_text(fmStatus, s.status);
    lv_obj_set_style_text_color(fmStatus, Color(s.connected ? MINT : MUTED), 0);
    lv_label_set_text(fmServerLabel, s.server.name);
    lv_label_set_text(fmPowerLabel, s.enabled ? LV_SYMBOL_POWER "  DISCONNECT" : LV_SYMBOL_POWER "  CONNECT");
    lv_label_set_text(fmStation, s.connected ? (s.station[0] ? s.station : "FM-DX RECEIVER") : "");
    char text[64];
    if (s.connected && s.haveFrequency)
        snprintf(text, sizeof(text), "MHz  /  %.1f dBf  /  %s", s.signalDbf, s.stereo ? "ST" : "MONO");
    else strlcpy(text, "65 - 108 MHz", sizeof(text));
    lv_label_set_text(fmSignal, text);
    if (s.haveFrequency && !fmTuneVisible && uint32_t(millis() - fmLastTouch) > 1800)
        fmDial.frequencyKhz = s.frequencyKhz;
    UpdateFmFrequencyLabels();
    if (!lv_obj_has_flag(fmMenu, LV_OBJ_FLAG_HIDDEN)) {
        lv_label_set_text(fmCatalogStatus, s.catalogLoading ? "Loading public servers..." : s.catalogStatus);
        if (s.catalogRevision != fmCatalogRevision || fmWasLoading != s.catalogLoading) {
            RebuildFmList(); fmCatalogRevision = s.catalogRevision; fmWasLoading = s.catalogLoading;
        }
    }
}

void CreateFmDxScreen() {
    fmScreen = lv_obj_create(nullptr);
    lv_obj_clear_flag(fmScreen, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(fmScreen, Color(BACKGROUND), 0);
    Label(fmScreen, "FM-DX", 80, 43, 200, &lv_font_montserrat_20, ICE);
    auto serverButton = FmButton(fmScreen, "kilohertz", 80, 73, 200, 36, [](lv_event_t *) {
        FmDx_LoadServers(); fmListPage = 0;
        lv_obj_clear_flag(fmMenu, LV_OBJ_FLAG_HIDDEN);
        RebuildFmList(); RefreshFmDx();
    });
    fmServerLabel = lv_obj_get_child(serverButton, 0);
    fmStatus = Label(fmScreen, "", 45, 116, 270, &lv_font_montserrat_14, MUTED);
    fmFrequency = Label(fmScreen, "", 40, 155, 280, &ui_font_k2_50, MINT);
    fmSignal = Label(fmScreen, "", 45, 218, 270, &lv_font_montserrat_14, MUTED);
    fmStation = Label(fmScreen, "", 40, 244, 280, &lv_font_montserrat_16, ICE);
    lv_label_set_long_mode(fmStation, LV_LABEL_LONG_DOT);
    auto power = FmButton(fmScreen, "", 90, 274, 180, 40, [](lv_event_t *) {
        FmDxSnapshot s; FmDx_GetSnapshot(s);
        FmDx_SetEnabled(!s.enabled); RefreshFmDx();
    });
    fmPowerLabel = lv_obj_get_child(power, 0);
    lv_obj_set_style_text_font(fmPowerLabel, &lv_font_montserrat_16, 0);
    AddPageDots(fmScreen, Page::FmDx);
    CreateFmRim();

    fmMenu = lv_obj_create(fmScreen);
    lv_obj_remove_style_all(fmMenu); lv_obj_set_size(fmMenu, 360, 360);
    lv_obj_set_style_bg_opa(fmMenu, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(fmMenu, Color(BACKGROUND), 0);
    lv_obj_clear_flag(fmMenu, LV_OBJ_FLAG_SCROLLABLE);
    Label(fmMenu, "FM-DX SERVERS", 60, 38, 240, &lv_font_montserrat_18, ICE);
    fmCatalogStatus = Label(fmMenu, "", 40, 66, 280, &lv_font_montserrat_14, MUTED);
    fmList = lv_obj_create(fmMenu);
    lv_obj_remove_style_all(fmList); lv_obj_set_pos(fmList, 61, 94); lv_obj_set_size(fmList, 245, 166);
    lv_obj_set_scroll_dir(fmList, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(fmList, LV_SCROLLBAR_MODE_AUTO);
    fmCatalogPage = Label(fmMenu, "", 125, 277, 110, &lv_font_montserrat_14, MUTED);
    FmButton(fmMenu, LV_SYMBOL_LEFT, 72, 270, 45, 32, [](lv_event_t *) {
        if (fmListPage) { --fmListPage; RebuildFmList(); }
    });
    FmButton(fmMenu, LV_SYMBOL_RIGHT, 243, 270, 45, 32, [](lv_event_t *) {
        FmDxSnapshot s; FmDx_GetSnapshot(s);
        if ((fmListPage + 1) * 8 < s.serverCount) { ++fmListPage; RebuildFmList(); }
    });
    FmButton(fmMenu, "BACK", 125, 312, 110, 32, [](lv_event_t *) {
        lv_obj_add_flag(fmMenu, LV_OBJ_FLAG_HIDDEN);
    });
    lv_obj_add_flag(fmMenu, LV_OBJ_FLAG_HIDDEN);
    RefreshFmDx();
}
} // namespace

void ScreenNavigation_Init() {
    if (weatherScreen) return;
    StylePlayer();
    CreateWeatherScreen();
    CreateSystemScreen();
    CreateFmDxScreen();
    sdrScreen=OwrxScreen_Create();
    AddPageDots(sdrScreen,Page::Sdr);
    CreateOtaOverlay();
    PrepareGestures(objects.main);
    PrepareGestures(weatherScreen);
    PrepareGestures(systemScreen);
    PrepareGestures(fmScreen);
    PrepareGestures(sdrScreen);
    lv_obj_add_event_cb(objects.main, GestureCallback, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(weatherScreen, GestureCallback, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(systemScreen, GestureCallback, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(fmScreen, GestureCallback, LV_EVENT_GESTURE, nullptr);
    lv_obj_add_event_cb(sdrScreen, GestureCallback, LV_EVENT_GESTURE, nullptr);
    lv_timer_create(RefreshScreens, 250, nullptr);
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    Serial.printf("[UI] LVGL free pool: %u, largest block: %u\n", memory.free_size, memory.free_biggest_size);
}

bool ScreenNavigation_IsPlayerActive() {
    return currentPage == Page::Player && lv_disp_get_scr_prev(nullptr) == nullptr;
}
