// main/tank_art_tables.h — the precomputed look-up tables of the tank renderer.
//
// About 32 KB of species textures, body/fin/tail profiles and decor layout.
// The ESP32-C3 has no PSRAM and the toolbox leaves too little contiguous heap
// to build them when the tank opens, so tools/gen_tank_tables.c computes them
// on the host with tank_art_build_tables() and writes main/tank_art_tables.c,
// which keeps them in flash. tools/validate.sh checks that file is current.
// Private to tank_art.c and the generator.
#pragma once

#include <stdint.h>

#include "tank_sim.h"

#define TEX_T   48
#define TEX_N   24
#define SHAPE_N 128
#define TAIL_N  64
#define FIN_N   104               // fin cross-sections over t in [0, 1.3)
#define GRAD_N  16
#define GRASS_N 56
#define CORAL_N 15

typedef struct { uint8_t r, g, b; } rgb_t;
typedef struct { float x, h, lean, p, c; } blade_t;
typedef struct { float x1, y1, x2, y2, w; uint8_t depth; } branch_t;

typedef struct {
    uint16_t tex[TANK_SP_COUNT][TEX_T][TEX_N];
    uint16_t shape[TANK_SP_COUNT][SHAPE_N + 1];        // Q12 of bh
    uint16_t tail_h[TANK_SP_COUNT][TAIL_N + 1];        // Q12 body lengths
    int16_t tail_notch[TANK_SP_COUNT][TAIL_N + 1];     // Q12, -1 = none
    int16_t fin[TANK_SP_COUNT][2][FIN_N][2];           // [dorsal/anal][t] lo, hi (Q12), lo > hi = none
    rgb_t grad[TANK_SP_COUNT][2][GRAD_N];              // [tail/fin][q]
    blade_t grass[GRASS_N];
    branch_t coral[CORAL_N];
    int32_t grass_n, coral_n;
} tank_art_tables_t;

// The generated tables as raw bytes, so the generator needs no knowledge of
// the field layout. Host and ESP32-C3 are both little-endian with the same
// alignment for these types.
typedef union {
    uint8_t raw[sizeof(tank_art_tables_t)];
    tank_art_tables_t t;
} tank_art_blob_t;

extern const tank_art_blob_t tank_art_blob;

// Use a RAM copy of the tables (faster than reading flash through the 16 KB
// cache); NULL goes back to the flash copy. Call after tank_art_init().
void tank_art_set_tables(const tank_art_tables_t *t);

// Compute every table into *out (host generator only).
void tank_art_build_tables(tank_art_tables_t *out);
