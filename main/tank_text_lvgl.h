// main/tank_text_lvgl.h — text for the tank renderer from LVGL's built-in
// Montserrat bitmaps. Only the font data is used; LVGL's display, tasks and
// heap are never started by this application.
#pragma once

#include "tank_art.h"

const tank_text_api_t *tank_text_lvgl(void);
