// Host test for main/tank_sim.c: feeding, eating, growth, births, bounds and saves.
#include "tank_sim.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static tank_t T;   // large; keep off the stack

static void run(tank_t *t, float seconds, float scale, uint32_t *events) {
    for (float s = 0; s < seconds; s += 1.0f / 30) {
        uint32_t ev = tank_step(t, 1.0f / 30, scale);
        if (events) *events |= ev;
    }
}

static int fish_ok(const tank_fish_t *f) {
    return isfinite(f->x) && isfinite(f->y) && f->x >= 0 && f->x <= TANK_W && f->y >= TANK_CEIL && f->y <= TANK_FLOOR &&
           f->hunger >= 0 && f->hunger <= 100 && f->stage < TANK_STAGES && f->sp < TANK_SP_COUNT;
}

static void test_init(void) {
    tank_init(&T, 42);
    CHECK(T.pet_count == 6, "pets %d", T.pet_count);
    for (int i = 0; i < T.pet_count; i++) {
        CHECK(T.pets[i].sp == i, "pet %d species %d", i, T.pets[i].sp);
        CHECK(strcmp(tank_names[T.pets[i].name], tank_names[i]) == 0, "pet %d name", i);
        CHECK(fish_ok(&T.pets[i]), "pet %d out of range", i);
    }
    for (int i = 0; i < TANK_SCHOOL; i++) CHECK(T.school[i].sp == TANK_SP_NEON, "school species");
}

static void test_feed_and_eat(void) {
    tank_init(&T, 7);
    float before = tank_mean_hunger(&T);
    CHECK(tank_feed(&T) == 0, "first feed refused");
    CHECK(T.flake_count == 4, "flakes %d", T.flake_count);
    CHECK(T.ring_count == 1, "shockwave missing");
    for (int i = 0; i < T.pet_count; i++) CHECK(T.pets[i].startle > 0, "pet %d did not flinch", i);
    tank_feed(&T); tank_feed(&T);
    run(&T, 25, 1, NULL);
    CHECK(T.flake_count < 6, "fish ate too little: %d flakes left of 12", T.flake_count);
    CHECK(tank_mean_hunger(&T) < before - 10, "hunger %.1f -> %.1f", before, tank_mean_hunger(&T));
    int full = 0;
    for (int i = 0; i < 20; i++) if (tank_feed(&T) & TANK_EV_FULL) full = 1;
    CHECK(full && T.flake_count <= TANK_MAX_FLAKES, "flake cap not enforced (%d)", T.flake_count);
}

static void test_growth(void) {
    tank_init(&T, 9);
    uint32_t ev = 0;
    for (int round = 0; round < 60 && !(ev & TANK_EV_GREW); round++) {
        for (int i = 0; i < T.pet_count; i++) T.pets[i].hunger = 90;   // keep them eager
        tank_feed(&T);
        run(&T, 6, 1, &ev);
    }
    CHECK(ev & TANK_EV_GREW, "no pet grew after many feedings");
    CHECK(T.event_pet < T.pet_count && T.pets[T.event_pet].stage >= 1, "grew event points at pet %d", T.event_pet);
}

static void test_breeding(void) {
    tank_init(&T, 11);
    T.pets[0].stage = 2; T.pets[0].eaten = 20;
    uint32_t ev = 0;
    for (int k = 0; k < 4000 && !(ev & TANK_EV_BABY); k++) {
        T.pets[0].hunger = 5;
        ev |= tank_step(&T, 1.0f / 30, 60);
    }
    CHECK(ev & TANK_EV_BABY, "no baby");
    CHECK(T.pet_count == 7 && T.pets[6].sp == T.pets[0].sp && T.pets[6].stage == 0, "baby wrong");
    for (int k = 0; k < 40000; k++) { T.pets[0].hunger = 5; tank_step(&T, 1.0f / 30, 600); }
    CHECK(T.pet_count == TANK_MAX_PETS, "pet cap: %d", T.pet_count);
}

static void test_long_run_bounds(void) {
    tank_init(&T, 3);
    for (int k = 0; k < 20; k++) { tank_feed(&T); run(&T, 30, 60, NULL); }
    for (int i = 0; i < T.pet_count; i++) CHECK(fish_ok(&T.pets[i]), "pet %d escaped (%.1f,%.1f)", i, T.pets[i].x, T.pets[i].y);
    for (int i = 0; i < TANK_SCHOOL; i++) CHECK(fish_ok(&T.school[i]), "neon %d escaped", i);
    CHECK(T.bubble_count <= TANK_MAX_BUBBLES && T.ring_count <= TANK_MAX_RINGS && T.heart_count <= TANK_MAX_HEARTS, "pools");
}

static void test_save_roundtrip(void) {
    tank_init(&T, 21);
    T.pets[2].stage = 2; T.pets[2].eaten = 15; T.pets[2].hunger = 33;
    tank_save_t s;
    tank_export(&T, &s);
    tank_t *u = &T;
    static tank_t fresh;
    tank_init(&fresh, 99);
    CHECK(tank_import(&fresh, &s), "import failed");
    CHECK(fresh.pet_count == u->pet_count && fresh.next_name == u->next_name, "counts");
    CHECK(fresh.pets[2].stage == 2 && fresh.pets[2].eaten == 15 && fabsf(fresh.pets[2].hunger - 33) < 1, "pet 2 restored");
    tank_save_t bad = s;
    bad.version = 99;
    CHECK(!tank_import(&fresh, &bad), "bad version accepted");
    bad = s; bad.pet_count = 0;
    CHECK(!tank_import(&fresh, &bad), "empty tank accepted");
    bad = s; bad.pets[0].sp = TANK_SP_NEON;
    CHECK(!tank_import(&fresh, &bad), "school species as pet accepted");
}

int main(void) {
    test_init();
    test_feed_and_eat();
    test_growth();
    test_breeding();
    test_long_run_bounds();
    test_save_roundtrip();
    if (failures) { printf("test_tank_sim: %d failure(s)\n", failures); return 1; }
    printf("test_tank_sim: PASS\n");
    return 0;
}
