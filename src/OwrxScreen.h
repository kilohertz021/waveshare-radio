#pragma once
#include <lvgl.h>
lv_obj_t *OwrxScreen_Create();
void OwrxScreen_Refresh();
void OwrxScreen_SetActive(bool active);
bool OwrxScreen_BlocksNavigation();
