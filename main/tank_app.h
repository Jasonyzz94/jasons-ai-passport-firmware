// main/tank_app.h — controls, settings and on-screen messages of the fish tank.
// Pure C: the ESP-IDF glue in main.c feeds it keys, knocks and sim events and
// draws what tank_app_ui() returns. Covered by host tests.
//
// Keys (one key at a time; the ADC ladder cannot report two). Long UP is left
// to the toolbox shell, which goes back to the launcher with it.
//   OK click      feed            OK long     microphone on/off
//   UP click      knock sensitivity low/mid/high
//   DOWN click    per-fish status panel
//   DOWN long     prism mirror: left-right / upside-down / off
//   DOWN double   plants and coral on/off
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tank_art.h"
#include "tank_sim.h"

typedef enum { TANK_MIRROR_OFF = 0, TANK_MIRROR_LR, TANK_MIRROR_UD, TANK_MIRROR_COUNT } tank_mirror_t;
typedef enum { TANK_KEY_UP = 0, TANK_KEY_DOWN, TANK_KEY_OK } tank_key_t;
typedef enum { TANK_PRESS_CLICK = 0, TANK_PRESS_LONG, TANK_PRESS_DOUBLE } tank_press_t;

typedef struct {
    uint8_t sensitivity;      // 0..2
    uint8_t mirror;           // tank_mirror_t
    bool listening;
    bool decor;
} tank_settings_t;

typedef struct {
    tank_settings_t set;
    bool mic_available;
    bool info;
    float clock, hud_t, toast_t, hint_t;
    char toast[28];
    bool settings_dirty;      // a setting changed; save after it settles
    float settings_age;
    bool save_pets;           // a pet grew or was born: save soon
} tank_app_t;

void tank_app_init(tank_app_t *a, const tank_settings_t *saved, bool mic_available);
// Returns false for presses the tank leaves to the caller (long UP).
bool tank_app_key(tank_app_t *a, tank_t *t, tank_key_t key, tank_press_t press);
void tank_app_knock(tank_app_t *a, tank_t *t);
// Toasts for TANK_EV_* bits returned by tank_step()/tank_feed().
void tank_app_events(tank_app_t *a, const tank_t *t, uint32_t events);
// Advance timers and build this frame's overlay.
void tank_app_ui(tank_app_t *a, const tank_t *t, float dt, int battery, tank_ui_t *out);
// Returns true once when the settings should be written (2 s after the last change).
bool tank_app_take_settings_save(tank_app_t *a);
