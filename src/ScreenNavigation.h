#pragma once

// Call once after the player UI is initialized, before starting its LVGL task.
void ScreenNavigation_Init();

// Ignore selection events caused by releasing a roller during a screen change.
bool ScreenNavigation_IsPlayerActive();
