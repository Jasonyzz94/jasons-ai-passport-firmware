// Host test for main/tank_art.c. Renders complete frames band by band and checks
// invariants. With TANK_ART_OUT=<dir> it also writes the frames as PPM images.
#include "tank_art.h"
#include "tank_art_tables.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A stand-in font: every printable character is a 4x7 block (4 bpp, value 15).
static const uint8_t BLOCK[14] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static bool fake_glyph(tank_font_t font, uint32_t cp, tank_glyph_t *out) {
    (void)font;
    if (cp < 0x20 || cp > 0x7E) return false;
    *out = (tank_glyph_t){BLOCK, 6, cp == ' ' ? 0 : 4, cp == ' ' ? 0 : 7, 0, 0};
    return true;
}
static const tank_text_api_t TEXT = {fake_glyph, {12, 14}, {3, 3}};

static uint16_t frame_a[TANK_W * TANK_H], frame_b[TANK_W * TANK_H];
static tank_t T;

static void render(uint16_t *frame, int band_rows, const tank_ui_t *ui) {
    tank_art_begin_frame(&T, ui, &TEXT);
    for (int y = 0; y < TANK_H; y += band_rows) {
        int rows = y + band_rows > TANK_H ? TANK_H - y : band_rows;
        tank_art_render_band(frame + y * TANK_W, y, rows);
    }
}

static void write_ppm(const uint16_t *frame, const char *name) {
    const char *dir = getenv("TANK_ART_OUT");
    if (!dir) return;
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", TANK_W, TANK_H);
    for (int i = 0; i < TANK_W * TANK_H; i++) {
        uint16_t c = frame[i];
        uint8_t rgb[3] = {(uint8_t)((c >> 11) << 3), (uint8_t)(((c >> 5) & 63) << 2), (uint8_t)((c & 31) << 3)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static int lit(const uint16_t *frame, int x, int y, int r) {
    int n = 0;
    for (int yy = y - r; yy <= y + r; yy++) for (int xx = x - r; xx <= x + r; xx++)
        if (xx >= 0 && yy >= 0 && xx < TANK_W && yy < TANK_H && frame[yy * TANK_W + xx]) n++;
    return n;
}

int main(void) {
    static tank_art_blob_t fresh;
    tank_art_build_tables(&fresh.t);
    CHECK(memcmp(fresh.raw, tank_art_blob.raw, sizeof(fresh.raw)) == 0,
          "main/tank_art_tables.c is stale: regenerate it with tools/gen_tank_tables.c");
    CHECK(tank_art_init(), "tables allocate");
    tank_init(&T, 1234);
    for (int i = 0; i < 90; i++) tank_step(&T, 1.0f / 30, 1);
    tank_ui_t ui = {.hud = 1, .listening = true, .sensitivity = 1, .battery = 87, .hint = "KNOCK TO FEED", .hint_alpha = 1};

    render(frame_a, 32, &ui);
    write_ppm(frame_a, "swim");
    CHECK(frame_a[0] == 0 && frame_a[TANK_W - 1] == 0 && frame_a[(TANK_H - 1) * TANK_W] == 0, "corners must stay black");
    for (int i = 0; i < T.pet_count; i++)
        CHECK(lit(frame_a, (int)T.pets[i].x, (int)T.pets[i].y, 2) >= 12, "pet %d not drawn at (%.0f,%.0f)", i, T.pets[i].x, T.pets[i].y);
    int black = 0;
    for (int i = 0; i < TANK_W * TANK_H; i++) black += frame_a[i] == 0;
    CHECK(black > TANK_W * TANK_H / 2, "background should stay mostly black (%d black pixels)", black);

    render(frame_b, 20, &ui);
    CHECK(memcmp(frame_a, frame_b, sizeof(frame_a)) == 0, "frame depends on the band height (seams)");

    tank_feed(&T);
    for (int i = 0; i < 8; i++) tank_step(&T, 1.0f / 30, 1);
    tank_ui_t knock = ui;
    knock.toast = "SENSITIVITY MID"; knock.toast_alpha = 1;
    render(frame_a, 32, &knock);
    write_ppm(frame_a, "knock");
    CHECK(lit(frame_a, 120, 281, 3) > 0, "toast missing");

    for (int i = 0; i < 60; i++) tank_step(&T, 1.0f / 30, 1);
    render(frame_a, 32, &ui);
    write_ppm(frame_a, "feeding");

    tank_ui_t info = ui;
    info.info = true;
    render(frame_a, 32, &info);
    write_ppm(frame_a, "status");
    uint16_t panel = frame_a[(36 + 20) * TANK_W + 200];
    CHECK(panel != 0, "status panel background missing");

    T.decor = false;
    for (int i = 0; i < T.pet_count; i++) T.pets[i].hunger = 95;
    render(frame_a, 32, &ui);
    write_ppm(frame_a, "hungry_nodecor");
    CHECK(frame_a[(TANK_FLOOR + 6) * TANK_W + 30] == 0, "decor drawn while switched off");

    // Closing and reopening the tank (free + allocate again) draws the same frame.
    T.decor = true;
    render(frame_a, 32, &ui);
    tank_art_deinit();
    CHECK(tank_art_init(), "tables allocate again");
    render(frame_b, 32, &ui);
    CHECK(memcmp(frame_a, frame_b, sizeof(frame_a)) == 0, "frame differs after reopening");
    tank_art_deinit();

    if (failures) { printf("test_tank_art: %d failure(s)\n", failures); return 1; }
    printf("test_tank_art: PASS\n");
    return 0;
}
