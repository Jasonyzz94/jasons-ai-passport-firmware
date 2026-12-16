// main/tank_art.h — draws the tank into horizontal bands of an RGB565 frame.
//
// The panel is 240x320 RGB565 and there is no PSRAM, so a whole frame (150 KB)
// never exists in memory: the caller renders one band of rows at a time and
// sends it to the display. Pure C (no ESP-IDF, no LVGL) so the same code runs in
// host tests, which write the frames out as images.
//
// Usage per frame: tank_art_begin_frame() once, then tank_art_render_band() for
// each band from top to bottom. Pixels are native-endian RGB565 in the viewer's
// orientation; mirroring for the prism and byte order are the caller's job.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "tank_sim.h"

// A glyph of a 4 bpp anti-aliased font, packed MSB-first without row padding
// (the layout of LVGL's built-in fonts).
typedef struct {
    const uint8_t *bitmap;
    int16_t adv_w, box_w, box_h, ofs_x, ofs_y;   // ofs_y: bottom of box above baseline
} tank_glyph_t;

typedef enum { TANK_FONT_SMALL = 0, TANK_FONT_MEDIUM, TANK_FONT_COUNT } tank_font_t;

typedef struct {
    // Fill *out for code point cp; return false if the font has no such glyph.
    bool (*glyph)(tank_font_t font, uint32_t cp, tank_glyph_t *out);
    int16_t line_height[TANK_FONT_COUNT];
    int16_t base_line[TANK_FONT_COUNT];   // baseline height above the bottom of the line
} tank_text_api_t;

typedef struct {
    float hud;            // 0..1 opacity of the status line (fish, microphone, battery)
    bool listening;
    uint8_t sensitivity;  // 0..2
    int8_t battery;       // percent, -1 unknown (hidden)
    bool info;            // the per-fish status panel is open
    const char *toast;    // short message near the bottom, NULL for none
    float toast_alpha;
    const char *hint;     // pulsing line mid-screen, NULL for none
    float hint_alpha;
} tank_ui_t;

// Allocate (about 32 KB) and fill the lookup tables. Returns false when out of
// memory; nothing may be drawn then. Safe to call again after tank_art_deinit().
bool tank_art_init(void);
// Free the tables; call tank_art_init() again before the next frame.
void tank_art_deinit(void);

// Snapshot fish poses and overlay layout for this frame.
void tank_art_begin_frame(const tank_t *t, const tank_ui_t *ui, const tank_text_api_t *text);

// Render rows [y0, y0 + rows) into band (TANK_W * rows pixels).
void tank_art_render_band(uint16_t *band, int y0, int rows);

// Optional profiling: when acc is set, tank_art_render_band() adds the time
// spent in each layer (now_us() is a microsecond clock). NULL turns it off.
typedef struct { uint32_t decor_us, fish_us, effects_us, overlay_us; } tank_art_prof_t;
void tank_art_profile(uint32_t (*now_us)(void), tank_art_prof_t *acc);
