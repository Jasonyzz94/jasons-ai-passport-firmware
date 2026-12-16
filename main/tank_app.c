// main/tank_app.c — see tank_app.h.
#include "tank_app.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define HUD_S     4.0f
#define TOAST_S   1.8f
#define HINT_S    9.0f      // "KNOCK TO FEED" after power-on
#define HUNGRY_AT 72.0f
#define SETTLE_S  2.0f

static const char *const SENS_NAME[3] = {"LOW", "MID", "HIGH"};
static const char *const MIRROR_NAME[TANK_MIRROR_COUNT] = {"MIRROR OFF", "MIRROR L-R", "MIRROR U-D"};

static void toast(tank_app_t *a, const char *msg) {
    snprintf(a->toast, sizeof(a->toast), "%s", msg);
    a->toast_t = TOAST_S;
}
static void changed(tank_app_t *a) { a->settings_dirty = true; a->settings_age = 0; }

void tank_app_init(tank_app_t *a, const tank_settings_t *saved, bool mic_available) {
    memset(a, 0, sizeof(*a));
    a->set = saved ? *saved : (tank_settings_t){1, TANK_MIRROR_LR, true, true};
    if (a->set.sensitivity > 2) a->set.sensitivity = 1;
    if (a->set.mirror >= TANK_MIRROR_COUNT) a->set.mirror = TANK_MIRROR_LR;
    a->mic_available = mic_available;
    a->hud_t = 5;
    a->hint_t = HINT_S;
}

static void feed(tank_app_t *a, tank_t *t) {
    tank_app_events(a, t, tank_feed(t));
    a->hint_t = 0;
}

bool tank_app_key(tank_app_t *a, tank_t *t, tank_key_t key, tank_press_t press) {
    char msg[28];
    switch (key) {
    case TANK_KEY_OK:
        if (press == TANK_PRESS_LONG) {
            a->set.listening = !a->set.listening;
            toast(a, !a->mic_available ? "NO MICROPHONE" : a->set.listening ? "MIC ON" : "MIC OFF");
            changed(a);
        } else {
            feed(a, t);
            if (press == TANK_PRESS_DOUBLE) feed(a, t);
        }
        break;
    case TANK_KEY_UP:
        if (press == TANK_PRESS_LONG) return false;
        a->set.sensitivity = (uint8_t)((a->set.sensitivity + (press == TANK_PRESS_DOUBLE ? 2 : 1)) % 3);
        snprintf(msg, sizeof(msg), "SENSITIVITY %s", SENS_NAME[a->set.sensitivity]);
        toast(a, msg);
        changed(a);
        break;
    case TANK_KEY_DOWN:
        if (press == TANK_PRESS_CLICK) {
            a->info = !a->info;
        } else if (press == TANK_PRESS_LONG) {
            a->set.mirror = (uint8_t)((a->set.mirror + 1) % TANK_MIRROR_COUNT);
            toast(a, MIRROR_NAME[a->set.mirror]);
            changed(a);
        } else {
            a->set.decor = !a->set.decor;
            t->decor = a->set.decor;
            toast(a, a->set.decor ? "PLANTS ON" : "PLANTS OFF");
            changed(a);
        }
        break;
    }
    a->hud_t = HUD_S;
    return true;
}

void tank_app_knock(tank_app_t *a, tank_t *t) {
    if (!a->set.listening) return;
    feed(a, t);
}

void tank_app_events(tank_app_t *a, const tank_t *t, uint32_t ev) {
    char msg[28];
    if (ev & TANK_EV_BABY) {
        toast(a, "NEW BABY!");
        a->save_pets = true;
    } else if (ev & TANK_EV_GREW) {
        const char *name = tank_names[t->pets[t->event_pet].name];
        int n = 0;
        for (; name[n] && n < 12; n++) msg[n] = (char)(name[n] >= 'a' && name[n] <= 'z' ? name[n] - 32 : name[n]);
        snprintf(msg + n, sizeof(msg) - (size_t)n, " GREW UP");
        toast(a, msg);
        a->save_pets = true;
    } else if (ev & TANK_EV_FULL) {
        toast(a, "ENOUGH FOOD");
    }
}

void tank_app_ui(tank_app_t *a, const tank_t *t, float dt, int battery, tank_ui_t *out) {
    a->clock += dt;
    a->hud_t = fmaxf(0, a->hud_t - dt);
    a->toast_t = fmaxf(0, a->toast_t - dt);
    a->hint_t = fmaxf(0, a->hint_t - dt);
    if (a->settings_dirty) a->settings_age += dt;
    bool hungry = tank_mean_hunger(t) > HUNGRY_AT;
    *out = (tank_ui_t){
        .hud = fminf(1, a->hud_t * 2),
        .listening = a->set.listening && a->mic_available,
        .sensitivity = a->set.sensitivity,
        .battery = (int8_t)(battery < 0 || battery > 100 ? -1 : battery),
        .info = a->info,
        .toast = a->toast_t > 0 ? a->toast : NULL,
        .toast_alpha = fminf(1, a->toast_t * 3),
    };
    if (!a->info && (a->hint_t > 0 || hungry)) {
        bool knock = a->mic_available && a->set.listening;
        out->hint = hungry ? (knock ? "HUNGRY - KNOCK TO FEED" : "HUNGRY - PRESS OK")
                           : (knock ? "KNOCK TO FEED" : "PRESS OK TO FEED");
        out->hint_alpha = 0.55f + 0.45f * sinf(a->clock * 3);
    }
}

bool tank_app_take_settings_save(tank_app_t *a) {
    if (!a->settings_dirty || a->settings_age < SETTLE_S) return false;
    a->settings_dirty = false;
    return true;
}
