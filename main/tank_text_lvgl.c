// main/tank_text_lvgl.c — see tank_text_lvgl.h.
//
// LVGL's built-in Montserrat fonts are uncompressed 4 bpp bitmaps packed without
// row padding, which is exactly what tank_art draws. The glyph look-up touches
// no LVGL global state, so lv_init() is not needed.
#include "tank_text_lvgl.h"

#include "lvgl.h"

static const lv_font_t *font_for(tank_font_t f) {
    return f == TANK_FONT_SMALL ? &lv_font_montserrat_10 : &lv_font_montserrat_12;
}

static bool glyph(tank_font_t f, uint32_t cp, tank_glyph_t *out) {
    const lv_font_t *font = font_for(f);
    lv_font_glyph_dsc_t dsc;
    if (!lv_font_get_glyph_dsc(font, &dsc, cp, 0) || dsc.is_placeholder) return false;
    const void *bitmap = NULL;
    if (dsc.box_w && dsc.box_h) {
        dsc.req_raw_bitmap = 1;   // the packed 4 bpp data as stored in flash
        bitmap = dsc.resolved_font->get_glyph_bitmap(&dsc, NULL);
        if (!bitmap) return false;
    }
    *out = (tank_glyph_t){bitmap, (int16_t)dsc.adv_w, (int16_t)dsc.box_w, (int16_t)dsc.box_h,
                          dsc.ofs_x, dsc.ofs_y};
    return true;
}

const tank_text_api_t *tank_text_lvgl(void) {
    static tank_text_api_t api;
    if (!api.glyph) {
        api.glyph = glyph;
        for (int f = 0; f < TANK_FONT_COUNT; f++) {
            const lv_font_t *font = font_for((tank_font_t)f);
            api.line_height[f] = (int16_t)font->line_height;
            api.base_line[f] = (int16_t)font->base_line;
        }
    }
    return &api;
}
