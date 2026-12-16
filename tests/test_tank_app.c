// Host test for main/tank_app.c: key mapping, messages, hints and save timing.
#include "tank_app.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static tank_t T;

int main(void) {
    tank_app_t a;
    tank_ui_t ui;
    tank_init(&T, 5);
    tank_app_init(&a, NULL, true);
    CHECK(a.set.mirror == TANK_MIRROR_LR && a.set.sensitivity == 1 && a.set.listening && a.set.decor, "defaults");

    tank_app_ui(&a, &T, 0.1f, 87, &ui);
    CHECK(ui.hint && strcmp(ui.hint, "KNOCK TO FEED") == 0, "start hint");
    CHECK(ui.hud > 0 && ui.battery == 87, "hud at start");

    tank_app_key(&a, &T, TANK_KEY_OK, TANK_PRESS_CLICK);
    CHECK(T.flake_count == 4, "OK click feeds (%d flakes)", T.flake_count);
    tank_app_ui(&a, &T, 0.1f, -1, &ui);
    CHECK(!ui.hint || strstr(ui.hint, "HUNGRY"), "start hint cleared after feeding");
    CHECK(ui.battery == -1, "unknown battery hidden");

    tank_app_key(&a, &T, TANK_KEY_UP, TANK_PRESS_CLICK);
    CHECK(a.set.sensitivity == 2 && strcmp(a.toast, "SENSITIVITY HIGH") == 0, "UP click: %s", a.toast);
    tank_app_key(&a, &T, TANK_KEY_UP, TANK_PRESS_CLICK);
    CHECK(a.set.sensitivity == 0, "sensitivity wraps");

    CHECK(!tank_app_key(&a, &T, TANK_KEY_UP, TANK_PRESS_LONG) && a.set.sensitivity == 0,
          "UP long is left to the shell (back to the launcher)");

    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_LONG);
    CHECK(a.set.mirror == TANK_MIRROR_UD && strcmp(a.toast, "MIRROR U-D") == 0, "DOWN long: %s", a.toast);
    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_LONG);
    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_LONG);
    CHECK(a.set.mirror == TANK_MIRROR_LR, "mirror cycles back to L-R");

    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_CLICK);
    tank_app_ui(&a, &T, 0.1f, 50, &ui);
    CHECK(ui.info && !ui.hint, "status panel open, no hint over it");
    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_CLICK);
    CHECK(!a.info, "status panel closes");

    tank_app_key(&a, &T, TANK_KEY_DOWN, TANK_PRESS_DOUBLE);
    CHECK(!a.set.decor && !T.decor, "DOWN double toggles plants");

    tank_app_key(&a, &T, TANK_KEY_OK, TANK_PRESS_LONG);
    CHECK(!a.set.listening && strcmp(a.toast, "MIC OFF") == 0, "OK long mutes");
    int flakes = T.flake_count;
    tank_app_knock(&a, &T);
    CHECK(T.flake_count == flakes, "knock ignored while muted");
    tank_app_key(&a, &T, TANK_KEY_OK, TANK_PRESS_LONG);
    tank_app_knock(&a, &T);
    CHECK(T.flake_count > flakes, "knock feeds when listening");

    // settings are saved once, two seconds after the last change
    CHECK(!tank_app_take_settings_save(&a), "save too early");
    for (int i = 0; i < 25; i++) tank_app_ui(&a, &T, 0.1f, 50, &ui);
    CHECK(tank_app_take_settings_save(&a), "save after settling");
    CHECK(!tank_app_take_settings_save(&a), "save only once");

    for (int i = 0; i < T.pet_count; i++) T.pets[i].hunger = 90;
    a.hint_t = 0;
    tank_app_ui(&a, &T, 0.1f, 50, &ui);
    CHECK(ui.hint && strcmp(ui.hint, "HUNGRY - KNOCK TO FEED") == 0, "hungry hint: %s", ui.hint ? ui.hint : "(none)");

    tank_app_t nomic;
    tank_app_init(&nomic, NULL, false);
    tank_app_ui(&nomic, &T, 0.1f, 50, &ui);
    CHECK(!ui.listening && strstr(ui.hint, "PRESS OK"), "without a microphone the hint says to press OK");

    T.event_pet = 1;
    tank_app_events(&a, &T, TANK_EV_GREW);
    CHECK(strcmp(a.toast, "BLU GREW UP") == 0 && a.save_pets, "grew toast: %s", a.toast);
    tank_app_events(&a, &T, TANK_EV_BABY);
    CHECK(strcmp(a.toast, "NEW BABY!") == 0, "baby toast");

    tank_settings_t bad = {9, 9, true, true};
    tank_app_init(&a, &bad, true);
    CHECK(a.set.sensitivity == 1 && a.set.mirror == TANK_MIRROR_LR, "corrupt settings fall back to defaults");

    if (failures) { printf("test_tank_app: %d failure(s)\n", failures); return 1; }
    printf("test_tank_app: PASS\n");
    return 0;
}
