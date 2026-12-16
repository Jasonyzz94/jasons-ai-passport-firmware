// main/tank_sim.h — the fish tank's world: pets, a neon school, food flakes and
// effects. Pure C (no ESP-IDF, no LVGL); stepped by the render task and covered
// by host tests. Coordinates are screen pixels of the 240x320 portrait panel as
// the viewer sees it (before any prism mirroring).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define TANK_W      240
#define TANK_H      320
#define TANK_CEIL   26     // water surface; food enters here
#define TANK_FLOOR  304    // food comes to rest here

#define TANK_MAX_PETS    8
#define TANK_SCHOOL      7
#define TANK_MAX_FLAKES  32
#define TANK_MAX_BUBBLES 24
#define TANK_MAX_RINGS   6
#define TANK_MAX_HEARTS  8
#define TANK_MOTES       38
#define TANK_STAGES      3
#define TANK_NAME_COUNT  12

typedef enum {
    TANK_SP_CLOWN = 0,
    TANK_SP_TANG,
    TANK_SP_BETTA,
    TANK_SP_RYUKIN,
    TANK_SP_ANGEL,
    TANK_SP_LANTERN,
    TANK_SP_NEON,       // school fish, not a pet
    TANK_SP_COUNT,
} tank_species_t;

typedef struct {
    float x, y, vx, vy;
    float z, tz;          // depth 0 (front) .. 1 (back), and where it drifts to
    float yaw;            // 0 = facing right, pi = facing left
    float pitch;          // radians, nose up negative
    float ph;             // swim phase
    float amp;            // body-wave amplitude (body lengths)
    float gulp;           // mouth open 1..0 after eating
    float startle;        // seconds left of a knock flinch
    float hunger;         // 0 full .. 100 starving
    float wander_t, tx, ty;
    float bubble_t;
    float seed;           // pattern/animation variety
    uint8_t sp;           // tank_species_t
    uint8_t stage;        // 0 fry, 1 juvenile, 2 adult (school fish: 2)
    uint8_t eaten;        // flakes eaten, drives growth
    uint8_t name;         // index into tank_names
} tank_fish_t;

typedef struct { float x, y, vy, ph, rot, rest; uint8_t tint; } tank_flake_t;
typedef struct { float x, y, r, ph; } tank_bubble_t;
typedef struct { float x, y, r, life; bool local; } tank_ring_t;   // local: around a fish
typedef struct { float x, y, life; } tank_heart_t;
typedef struct { float x, y, z, ph; } tank_mote_t;

// Events reported by tank_step()/tank_feed() for the UI (toasts, saving).
enum {
    TANK_EV_GREW  = 1u << 0,   // a pet reached a new stage (event_pet)
    TANK_EV_BABY  = 1u << 1,   // a new pet was born (event_pet)
    TANK_EV_FULL  = 1u << 2,   // feeding refused: too much food already
};

typedef struct {
    tank_fish_t pets[TANK_MAX_PETS];
    tank_fish_t school[TANK_SCHOOL];
    tank_flake_t flakes[TANK_MAX_FLAKES];
    tank_bubble_t bubbles[TANK_MAX_BUBBLES];
    tank_ring_t rings[TANK_MAX_RINGS];
    tank_heart_t hearts[TANK_MAX_HEARTS];
    tank_mote_t motes[TANK_MOTES];
    uint8_t pet_count, flake_count, bubble_count, ring_count, heart_count;
    float clock;              // seconds since start
    float breed_t;            // game seconds towards the next birth
    float school_tx, school_ty, school_t;
    float coral_bubble_t;
    uint32_t rng;
    bool decor;               // plants and coral on (coral releases bubbles)
    uint8_t event_pet;        // pet index for the last GREW/BABY event
    uint8_t next_name;
} tank_t;

extern const char *const tank_names[TANK_NAME_COUNT];
extern const float tank_stage_scale[TANK_STAGES];
// Adult body length (nose to tail stalk) in pixels per species.
extern const float tank_species_len[TANK_SP_COUNT];

void tank_init(tank_t *t, uint32_t seed);

// Advance by dt real seconds; hunger and breeding run time_scale times faster.
// Returns TANK_EV_* bits.
uint32_t tank_step(tank_t *t, float dt, float time_scale);

// A knock or the OK key: the fish flinch, a shockwave rings out, food falls.
uint32_t tank_feed(tank_t *t);

// Visible body length of a fish in pixels at its current depth.
float tank_fish_len(const tank_fish_t *f);
// Average hunger of the pets (0..100); 0 when there are no pets.
float tank_mean_hunger(const tank_t *t);

// ---- persistence (a compact, versioned snapshot of the pets) ----
#define TANK_SAVE_VERSION 1
typedef struct {
    uint8_t sp, stage, eaten, name;
    uint8_t hunger;           // 0..100
    uint8_t seed;             // 0..255 -> 0..2pi
} tank_saved_pet_t;

typedef struct {
    uint8_t version;
    uint8_t pet_count;
    uint8_t next_name;
    uint8_t school_hunger;
    uint16_t breed_t;         // game seconds
    tank_saved_pet_t pets[TANK_MAX_PETS];
} tank_save_t;

void tank_export(const tank_t *t, tank_save_t *out);
// Returns false (and leaves the tank untouched) for an invalid snapshot.
bool tank_import(tank_t *t, const tank_save_t *in);
