#pragma once

constexpr int InitialWiFiProfile(int saved, bool home, bool phone) {
    if (saved == 0 && home) return 0;
    if (saved == 1 && phone) return 1;
    return home ? 0 : phone ? 1 : -1;
}

static_assert(InitialWiFiProfile(0, true, true) == 0, "Keep Home selection");
static_assert(InitialWiFiProfile(1, true, true) == 1, "Keep Phone selection");
static_assert(InitialWiFiProfile(1, true, false) == 0, "Missing Phone defaults to Home at boot");
static_assert(InitialWiFiProfile(7, true, true) == 0, "Invalid saved selection");
static_assert(InitialWiFiProfile(0, false, true) == 1, "Phone-only configuration");
static_assert(InitialWiFiProfile(0, false, false) == -1, "No empty-profile connections");
