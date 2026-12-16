// main/tank_art.c — see tank_art.h.
//
// Fish are drawn column by column in their own frame: for every screen column a
// fish covers, its position along the body (t), the swimming wave and the body,
// fin and tail extents are computed once with integer maths and look-up tables;
// each pixel of the column then only needs a few adds, a texture fetch and a
// blend. Per-fish float set-up happens once per frame in tank_art_begin_frame().
// Pitch is drawn as a vertical shear, which keeps every column independent.
#include "tank_art.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define W TANK_W
#define H TANK_H
#define PI_F 3.14159265f

// ---------------------------------------------------------------- colours ---
typedef struct { uint8_t r, g, b; } rgb_t;

static inline uint16_t pack(int r, int g, int b) {
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}
static inline int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static rgb_t mixc(rgb_t a, rgb_t b, float k) {
    k = clampf(k, 0, 1);
    return (rgb_t){(uint8_t)(a.r + (b.r - a.r) * k), (uint8_t)(a.g + (b.g - a.g) * k), (uint8_t)(a.b + (b.b - a.b) * k)};
}

static const rgb_t ORANGE = {255, 116, 22}, ORANGE_L = {255, 182, 96}, WHITE = {250, 248, 240}, BLACK = {16, 14, 20},
                   BLUE = {26, 96, 255}, BLUE_L = {120, 178, 255}, NAVY = {8, 16, 58}, YELLOW = {255, 206, 28},
                   MAGENTA = {236, 28, 120}, VIOLET = {112, 48, 240}, CYAN = {90, 230, 255}, RED = {238, 64, 34},
                   SILVER = {232, 238, 246}, GOLD = {246, 204, 120}, OLIVE = {62, 74, 58}, NEON = {40, 226, 255},
                   NEON_RED = {255, 36, 64}, TEAL = {53, 208, 186};

// ------------------------------------------------------------ band target ---
static uint16_t *s_band;
static int s_y0, s_y1;

static inline void blend(int x, int y, int r, int g, int b, int a) {
    if ((unsigned)x >= W || y < s_y0 || y >= s_y1 || a <= 0) return;
    if (a > 256) a = 256;
    uint16_t *p = &s_band[(y - s_y0) * W + x];
    uint16_t c = *p;
    int r0 = (c >> 11) << 3, g0 = ((c >> 5) & 63) << 2, b0 = (c & 31) << 3;
    r0 |= r0 >> 5; g0 |= g0 >> 6; b0 |= b0 >> 5;
    *p = pack(r0 + (((r - r0) * a) >> 8), g0 + (((g - g0) * a) >> 8), b0 + (((b - b0) * a) >> 8));
}
static inline void add(int x, int y, int r, int g, int b, int a) {
    if ((unsigned)x >= W || y < s_y0 || y >= s_y1 || a <= 0) return;
    uint16_t *p = &s_band[(y - s_y0) * W + x];
    uint16_t c = *p;
    int r0 = ((c >> 11) << 3) + ((r * a) >> 8), g0 = (((c >> 5) & 63) << 2) + ((g * a) >> 8), b0 = ((c & 31) << 3) + ((b * a) >> 8);
    *p = pack(r0 > 255 ? 255 : r0, g0 > 255 ? 255 : g0, b0 > 255 ? 255 : b0);
}

// --------------------------------------------------------------- tables ----
static int16_t s_sin[256];               // Q15
static uint8_t s_halo[257];              // (1 - sqrt(u))^2 * 255 for u = d^2/r^2 in Q8
#define ENV_N 176                        // spine envelope over t in [0, 2.2)
static uint16_t s_env[ENV_N];            // Q12
static uint8_t s_pow14[65];              // q^1.4 * 255
static uint8_t s_corner[30];             // rounded-corner inset per row, Q4

static inline int isin(int idx) { return s_sin[idx & 255]; }

// ---------------------------------------------------------------- species ---
enum { TAIL_ROUND, TAIL_FAN, TAIL_VEIL, TAIL_LUNATE, TAIL_FORK };
typedef struct {
    float bh, peak, ped, tail, spread;
    uint8_t tail_type;
    float dorsal[4], anal[4];   // base start t, base end t, apex t, apex height (body lengths)
    float fin_a;
    rgb_t glow, eye;
    uint8_t ray_k;              // fin ray frequency (0: none)
} species_t;

static const species_t SP[TANK_SP_COUNT] = {
    [TANK_SP_CLOWN]   = {0.31f, 0.36f, 0.13f, 0.30f, 0.30f, TAIL_ROUND,  {0.24f, 0.78f, 0.5f, 0.17f}, {0.58f, 0.82f, 0.72f, 0.11f}, 0.95f, {255, 110, 30}, {255, 150, 60}, 0},
    [TANK_SP_TANG]    = {0.38f, 0.42f, 0.11f, 0.27f, 0.36f, TAIL_LUNATE, {0.16f, 0.86f, 0.6f, 0.10f}, {0.42f, 0.86f, 0.7f, 0.09f}, 0.92f, {40, 110, 255}, {60, 80, 120}, 0},
    [TANK_SP_BETTA]   = {0.24f, 0.36f, 0.20f, 0.95f, 0.92f, TAIL_VEIL,   {0.34f, 0.92f, 1.1f, 0.62f}, {0.30f, 0.96f, 1.05f, 0.66f}, 0.82f, {200, 40, 255}, {255, 80, 160}, 9},
    [TANK_SP_RYUKIN]  = {0.36f, 0.40f, 0.16f, 0.78f, 0.62f, TAIL_FORK,   {0.28f, 0.66f, 0.56f, 0.30f}, {0.60f, 0.80f, 0.82f, 0.16f}, 0.85f, {255, 120, 60}, {40, 30, 30}, 8},
    [TANK_SP_ANGEL]   = {0.50f, 0.40f, 0.14f, 0.32f, 0.40f, TAIL_FAN,    {0.16f, 0.62f, 1.05f, 1.0f}, {0.30f, 0.66f, 1.0f, 1.05f}, 0.82f, {180, 210, 255}, {220, 40, 30}, 0},
    [TANK_SP_LANTERN] = {0.40f, 0.30f, 0.12f, 0.26f, 0.30f, TAIL_ROUND,  {0.40f, 0.70f, 0.62f, 0.16f}, {0.62f, 0.84f, 0.8f, 0.12f}, 0.80f, {120, 90, 255}, {255, 230, 120}, 0},
    [TANK_SP_NEON]    = {0.20f, 0.42f, 0.22f, 0.30f, 0.30f, TAIL_LUNATE, {0.46f, 0.60f, 0.6f, 0.14f}, {0.56f, 0.78f, 0.76f, 0.10f}, 0.45f, {40, 200, 255}, {200, 220, 255}, 0},
};

#define TEX_T 48
#define TEX_N 24
#define SHAPE_N 128
#define TAIL_N 64
#define FIN_N 104               // fin cross-sections over t in [0, 1.3)
#define GRAD_N 16
// The large tables live on the heap (about 32 KB in all) so that a firmware
// which only opens the tank now and then does not keep them in .bss:
// tank_art_init() allocates them and tank_art_deinit() frees them.
typedef struct {
    uint16_t tex[TANK_SP_COUNT][TEX_T][TEX_N];
    uint16_t shape[TANK_SP_COUNT][SHAPE_N + 1];        // Q12 of bh
    uint16_t tail_h[TANK_SP_COUNT][TAIL_N + 1];        // Q12 body lengths
    int16_t tail_notch[TANK_SP_COUNT][TAIL_N + 1];     // Q12, -1 = none
    int16_t fin[TANK_SP_COUNT][2][FIN_N][2];           // [dorsal/anal][t] lo, hi (Q12), lo > hi = none
    rgb_t grad[TANK_SP_COUNT][2][GRAD_N];              // [tail/fin][q]
} species_tables_t;
static species_tables_t *s_sp;
#define s_tex        (s_sp->tex)
#define s_shape      (s_sp->shape)
#define s_tail_h     (s_sp->tail_h)
#define s_tail_notch (s_sp->tail_notch)
#define s_fin        (s_sp->fin)
#define s_grad       (s_sp->grad)
static uint8_t s_light_mul[TEX_N], s_light_hl[TEX_N];

static rgb_t body_color(int sp, float t, float ny) {
    switch (sp) {
    case TANK_SP_CLOWN: {
        float tt = t + 0.05f * ny * ny;
        const float bands[3] = {0.19f, 0.5f, 0.82f};
        for (int i = 0; i < 3; i++) { float d = fabsf(tt - bands[i]); if (d < 0.06f) return d > 0.042f ? BLACK : WHITE; }
        return mixc(ORANGE, ORANGE_L, ny > 0.2f ? (ny - 0.2f) * 0.8f : 0);
    }
    case TANK_SP_TANG:
        if (hypotf((t - 0.52f) / 0.13f, (ny + 0.3f) / 0.24f) < 1) return BLUE;
        if (t > 0.2f && t < 0.92f && ny > -0.82f && ny < 0.26f - 0.95f * fabsf(t - 0.56f)) return NAVY;
        return mixc(BLUE, BLUE_L, ny > 0.35f ? ny - 0.35f : 0);
    case TANK_SP_BETTA:
        return mixc(mixc(MAGENTA, VIOLET, t), (rgb_t){255, 140, 200}, ny < -0.4f ? (-0.4f - ny) * 0.6f : 0);
    case TANK_SP_RYUKIN: {
        const float seed = 1.0f;
        float n = sinf(t * 9 + seed) * sinf(ny * 3.2f + seed * 1.7f) + 0.55f * sinf(t * 17 + ny * 5 + seed * 2.3f);
        return n > 0.15f || t < 0.16f ? mixc(RED, (rgb_t){255, 140, 70}, ny > 0.3f ? 0.4f : 0) : WHITE;
    }
    case TANK_SP_ANGEL: {
        float tt = t + 0.08f * ny;
        if (fabsf(tt - 0.3f) < 0.045f || fabsf(tt - 0.6f) < 0.05f) return BLACK;
        return mixc(mixc(SILVER, (rgb_t){150, 200, 255}, fmaxf(0, ny) * 0.5f), GOLD, t < 0.26f ? (0.26f - t) * 3 : 0);
    }
    case TANK_SP_LANTERN: {
        const float seed = 2.0f;
        if (sinf(t * 31 + seed) * sinf(ny * 7 + seed) > 0.72f) return (rgb_t){170, 160, 255};
        return mixc((rgb_t){58, 50, 124}, (rgb_t){104, 82, 168}, ny > 0 ? ny * 0.8f : 0);
    }
    default:  // neon tetra
        if (ny < -0.42f) return OLIVE;
        if (ny < 0.08f) return NEON;
        return t > 0.48f ? NEON_RED : SILVER;
    }
}

static rgb_t fin_color(int sp, int tail, float q) {
    switch (sp) {
    case TANK_SP_CLOWN: return q > 0.78f ? BLACK : (tail && q > 0.6f) ? WHITE : ORANGE;
    case TANK_SP_TANG: return tail ? (q > 0.85f ? (rgb_t){200, 150, 10} : YELLOW) : (q > 0.75f ? BLUE_L : NAVY);
    case TANK_SP_BETTA: return q < 0.55f ? mixc(MAGENTA, VIOLET, q / 0.55f) : mixc(VIOLET, CYAN, (q - 0.55f) / 0.45f);
    case TANK_SP_RYUKIN: return mixc((rgb_t){255, 150, 90}, (rgb_t){255, 244, 236}, q * 1.5f);
    case TANK_SP_ANGEL: return (!tail && q > 0.8f) ? (rgb_t){40, 40, 52} : mixc((rgb_t){235, 240, 250}, (rgb_t){160, 200, 255}, q * 0.6f);
    case TANK_SP_LANTERN: return mixc((rgb_t){130, 80, 230}, (rgb_t){210, 170, 255}, q);
    default: return (rgb_t){190, 230, 255};
    }
}

static float body_shape(const species_t *s, float t) {
    if (t < s->peak) { float u = (s->peak - t) / s->peak; return sqrtf(fmaxf(0, 1 - u * u)); }
    float u = (t - s->peak) / (1 - s->peak), p = s->ped / s->bh;
    return p + (1 - p) * 0.5f * (1 + cosf(PI_F * u));
}
static float tail_half(const species_t *S, float s) {
    float p = S->ped, w = S->spread, h;
    switch (S->tail_type) {
    case TAIL_ROUND: case TAIL_FAN:
        h = p + (w - p) * sinf(fminf(1, s * 1.4f) * PI_F / 2);
        if (s > 0.62f) h *= sqrtf(fmaxf(0, 1 - powf((s - 0.62f) / 0.38f, 2)));
        return h;
    case TAIL_VEIL:
        h = p + (w - p) * powf(sinf(s * PI_F / 2), 0.7f);
        if (s > 0.8f) h *= sqrtf(fmaxf(0, 1 - powf((s - 0.8f) / 0.2f, 2)));
        return h;
    default:
        return p + (w - p) * powf(s, 0.75f);
    }
}
static float tail_notch(const species_t *S, float s) {
    if (S->tail_type == TAIL_LUNATE) return s > 0.6f ? S->spread * (s - 0.6f) / 0.4f * 0.75f : -1;
    if (S->tail_type == TAIL_FORK) return s > 0.45f ? S->spread * (s - 0.45f) / 0.55f * 0.55f : -1;
    return -1;
}
// Height interval of a fin triangle at body position t.
static void fin_section(const float tri[4], float t, float *lo, float *hi) {
    const float P[3][2] = {{tri[0], -0.04f}, {tri[1], -0.04f}, {tri[2], tri[3]}};
    *lo = 1e9f; *hi = -1e9f;
    for (int i = 0; i < 3; i++) {
        float x1 = P[i][0], y1 = P[i][1], x2 = P[(i + 1) % 3][0], y2 = P[(i + 1) % 3][1];
        if ((t < fminf(x1, x2)) || (t > fmaxf(x1, x2)) || x1 == x2) continue;
        float y = y1 + (y2 - y1) * (t - x1) / (x2 - x1);
        *lo = fminf(*lo, y); *hi = fmaxf(*hi, y);
    }
}

// ------------------------------------------------------------------ decor ---
#define GRASS_N 56
#define CORAL_N 15
typedef struct { float x, h, lean, p, c; } blade_t;
typedef struct { float x1, y1, x2, y2, w; uint8_t depth; } branch_t;
typedef struct {
    blade_t grass[GRASS_N];
    branch_t coral[CORAL_N];
} decor_tables_t;
static decor_tables_t *s_decor;
#define s_grass (s_decor->grass)
#define s_coral (s_decor->coral)
static int s_grass_n;
static int s_coral_n;
static const float KELP[4][3] = {{26, 150, 0}, {38, 104, 1.7f}, {218, 170, 0.8f}, {229, 118, 2.6f}};
static const float STONES[3][4] = {{58, TANK_FLOOR + 7, 15, 8}, {150, TANK_FLOOR + 8, 19, 10}, {184, TANK_FLOOR + 7, 10, 6}};

static uint32_t s_rng = 0x2545F491u;
static float frand(float a, float b) {
    s_rng ^= s_rng << 13; s_rng ^= s_rng >> 17; s_rng ^= s_rng << 5;
    return a + (b - a) * (float)(s_rng >> 8) / 16777216.0f;
}
static void coral_branch(float x, float y, float ang, float len, float w, int d) {
    if (s_coral_n >= CORAL_N) return;
    float x2 = x + cosf(ang) * len, y2 = y + sinf(ang) * len;
    s_coral[s_coral_n++] = (branch_t){x, y, x2, y2, w, (uint8_t)d};
    if (d > 0) {
        coral_branch(x2, y2, ang - 0.42f - frand(0, 0.25f), len * 0.74f, w * 0.72f, d - 1);
        coral_branch(x2, y2, ang + 0.38f + frand(0, 0.25f), len * 0.70f, w * 0.72f, d - 1);
    }
}

static bool art_alloc(void);

bool tank_art_init(void) {
    if (!art_alloc()) return false;
    s_rng = 0x2545F491u;   // same plants and coral every time the tank opens
    for (int i = 0; i < 256; i++) s_sin[i] = (int16_t)lrintf(sinf(i * 2 * PI_F / 256) * 32767);
    for (int i = 0; i <= 256; i++) { float d = sqrtf(i / 256.0f); s_halo[i] = (uint8_t)lrintf((1 - d) * (1 - d) * 255); }
    for (int i = 0; i < ENV_N; i++) {
        float t = i / 80.0f;
        float e = powf(t + 0.1f, 1.6f) * (t > 1 ? 1 + (t - 1) * 1.4f : 1);
        s_env[i] = (uint16_t)fminf(65535, lrintf(e * 4096));
    }
    for (int i = 0; i <= 64; i++) s_pow14[i] = (uint8_t)lrintf(powf(i / 64.0f, 1.4f) * 255);
    for (int y = 0; y < 30; y++) { float dy = 30 - y - 0.5f; s_corner[y] = (uint8_t)lrintf((30 - sqrtf(900 - dy * dy)) * 16); }
    for (int n = 0; n < TEX_N; n++) {
        float ny = (n + 0.5f) / TEX_N * 2 - 1;
        s_light_mul[n] = (uint8_t)lrintf((0.72f + 0.28f * sqrtf(fmaxf(0, 1 - ny * ny))) * 255);
        s_light_hl[n] = (uint8_t)lrintf(0.55f * expf(-powf((ny + 0.52f) / 0.2f, 2)) * 255);
    }
    for (int sp = 0; sp < TANK_SP_COUNT; sp++) {
        const species_t *S = &SP[sp];
        for (int i = 0; i < TEX_T; i++) for (int n = 0; n < TEX_N; n++) {
            rgb_t c = body_color(sp, (i + 0.5f) / TEX_T, (n + 0.5f) / TEX_N * 2 - 1);
            s_tex[sp][i][n] = pack(c.r, c.g, c.b);
        }
        for (int i = 0; i <= SHAPE_N; i++) s_shape[sp][i] = (uint16_t)lrintf(body_shape(S, (float)i / SHAPE_N) * 4096);
        for (int i = 0; i <= TAIL_N; i++) {
            float s = (float)i / TAIL_N, nt = tail_notch(S, s);
            s_tail_h[sp][i] = (uint16_t)lrintf(tail_half(S, s) * 4096);
            s_tail_notch[sp][i] = nt < 0 ? -1 : (int16_t)lrintf(nt * 4096);
        }
        for (int i = 0; i < FIN_N; i++) {
            float t = i / 80.0f, lo, hi;
            fin_section(S->dorsal, t, &lo, &hi);
            s_fin[sp][0][i][0] = lo > hi ? 1 : (int16_t)lrintf(lo * 4096); s_fin[sp][0][i][1] = lo > hi ? 0 : (int16_t)lrintf(hi * 4096);
            fin_section(S->anal, t, &lo, &hi);
            s_fin[sp][1][i][0] = lo > hi ? 1 : (int16_t)lrintf(lo * 4096); s_fin[sp][1][i][1] = lo > hi ? 0 : (int16_t)lrintf(hi * 4096);
        }
        for (int q = 0; q < GRAD_N; q++) {
            s_grad[sp][0][q] = fin_color(sp, 1, (q + 0.5f) / GRAD_N);
            s_grad[sp][1][q] = fin_color(sp, 0, (q + 0.5f) / GRAD_N);
        }
    }
    s_grass_n = 0;
    for (int i = 0; i < 16 && s_grass_n < GRASS_N; i++) {
        float x = 8 + i * 14.6f + frand(-4, 4);
        for (int j = 0; j < 3 + (i % 3) && s_grass_n < GRASS_N; j++)
            s_grass[s_grass_n++] = (blade_t){x + frand(-3, 3), frand(8, 22), frand(-0.45f, 0.45f), frand(0, 6.28f), frand(0, 1)};
    }
    s_coral_n = 0;
    coral_branch(170, TANK_FLOOR + 3, -PI_F / 2, 20, 3.4f, 3);
    return true;
}

// ------------------------------------------------------------ primitives ----
// Anti-aliased disk; coordinates in Q4 pixels.
static void disk(int cx, int cy, int r, rgb_t c, int a, bool additive) {
    int x0 = (cx - r) >> 4, x1 = (cx + r + 15) >> 4, y0 = (cy - r) >> 4, y1 = (cy + r + 15) >> 4;
    if (y1 < s_y0 || y0 >= s_y1 || x1 < 0 || x0 >= W) return;
    if (y0 < s_y0) y0 = s_y0;
    if (y1 >= s_y1) y1 = s_y1 - 1;
    int r2 = r * r, inv2r = r > 0 ? (1 << 16) / (2 * r) : 0;
    for (int y = y0; y <= y1; y++) {
        int dy = y * 16 + 8 - cy;
        for (int x = x0; x <= x1; x++) {
            int dx = x * 16 + 8 - cx, d2 = dx * dx + dy * dy;
            int cov = (((r2 - d2) * inv2r) >> 16) + 8;   // ~ (r - d) + 0.5 px, Q4
            if (cov <= 0) continue;
            int al = (clampi(cov, 0, 16) * a) >> 4;
            if (additive) add(x, y, c.r, c.g, c.b, al); else blend(x, y, c.r, c.g, c.b, al);
        }
    }
}
// Additive soft glow, a in 0..256.
static void halo(int cx, int cy, int r, rgb_t c, int a) {
    if (r <= 16 || a <= 0) return;
    int x0 = (cx - r) >> 4, x1 = (cx + r) >> 4, y0 = (cy - r) >> 4, y1 = (cy + r) >> 4;
    if (y1 < s_y0 || y0 >= s_y1) return;
    if (y0 < s_y0) y0 = s_y0;
    if (y1 >= s_y1) y1 = s_y1 - 1;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    int64_t inv = ((int64_t)256 << 20) / ((int64_t)r * r);
    for (int y = y0; y <= y1; y++) {
        int dy = y * 16 + 8 - cy;
        for (int x = x0; x <= x1; x++) {
            int dx = x * 16 + 8 - cx;
            int u = (int)(((int64_t)(dx * dx + dy * dy) * inv) >> 20);
            if (u >= 256) continue;
            add(x, y, c.r, c.g, c.b, (s_halo[u] * a) >> 8);
        }
    }
}
// Thin anti-aliased ring (radius r, half-width hw), Q4.
static void ring(int cx, int cy, int r, int hw, rgb_t c, int a, bool additive) {
    if (r < 8) return;
    int y0 = (cy - r - hw) >> 4, y1 = (cy + r + hw + 15) >> 4;
    if (y1 < s_y0 || y0 >= s_y1) return;
    if (y0 < s_y0) y0 = s_y0;
    if (y1 >= s_y1) y1 = s_y1 - 1;
    int ro = r + hw, ri = r - hw > 0 ? r - hw : 0, inv2r = (1 << 16) / (2 * r);
    for (int y = y0; y <= y1; y++) {
        int dy = y * 16 + 8 - cy, oy2 = ro * ro - dy * dy;
        if (oy2 < 0) continue;
        int xo = (int)sqrtf((float)oy2), iy2 = ri * ri - dy * dy, xi = iy2 > 0 ? (int)sqrtf((float)iy2) : 0;
        int spans[2][2] = {{(cx - xo) >> 4, (cx - xi) >> 4}, {(cx + xi) >> 4, (cx + xo) >> 4}};
        int nspan = 2;
        if (spans[0][1] + 2 >= spans[1][0] - 1) { spans[0][1] = spans[1][1]; nspan = 1; }   // one span across the top/bottom
        for (int k = 0; k < nspan; k++) {
            for (int x = spans[k][0] - 1; x <= spans[k][1] + 1; x++) {
                int dx = x * 16 + 8 - cx, d = (((dx * dx + dy * dy - r * r) * inv2r) >> 16);
                int cov = hw - (d < 0 ? -d : d);
                if (cov <= 0) continue;
                int al = (cov * a) / hw;
                if (additive) add(x, y, c.r, c.g, c.b, al); else blend(x, y, c.r, c.g, c.b, al);
            }
        }
    }
}
static void rect(int x0, int y0, int w, int h, rgb_t c, int a) {
    for (int y = y0 > s_y0 ? y0 : s_y0; y < y0 + h && y < s_y1; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < W; x++) blend(x, y, c.r, c.g, c.b, a);
}
static void round_rect(int x0, int y0, int w, int h, int r, rgb_t c, int a) {
    for (int y = y0 > s_y0 ? y0 : s_y0; y < y0 + h && y < s_y1; y++) {
        for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < W; x++) {
            float qx = fmaxf(fmaxf(x0 + r - x - 0.5f, x + 0.5f - (x0 + w - r)), 0);
            float qy = fmaxf(fmaxf(y0 + r - y - 0.5f, y + 0.5f - (y0 + h - r)), 0);
            if (qx == 0 && qy == 0) { blend(x, y, c.r, c.g, c.b, a); continue; }
            float cov = clampf(r - sqrtf(qx * qx + qy * qy) + 0.5f, 0, 1);
            if (cov > 0) blend(x, y, c.r, c.g, c.b, (int)(cov * a));
        }
    }
}

// --------------------------------------------------------------- fish jobs --
typedef struct {
    uint8_t sp, flap_q8, lure_pulse;
    int16_t bx0, bx1, by0, by1;          // bounding box, pixels
    int32_t t0_q20, dt_q20;              // t at the centre of column bx0 and per-column step
    int32_t yc0_q8, dyc_q8;              // body axis at column bx0 (Q8) and shear step
    int32_t ampL_q4, ph_idx;
    int32_t L_q4, bhL_q4, inv_tail_q8, tmax_q12, tend_q12;
    int32_t gulp_q8, bright_q8, grey_q8, fin_a_q8, sheen_q12;
    int32_t inv_dor_q16, inv_anal_q16;   // 1 / (apex height * L), Q16 per Q4 px
    int16_t tex_off;
    int32_t ex_q4, ey_q4, er_q4;         // eye
    int32_t hx_q4, hy_q4, hr_q4, halo_a; // body glow
    int32_t lure[3][2];                  // lantern lure (Q4)
    bool lure_on, hungry_dots;
} fish_job_t;

#define MAX_JOBS (TANK_MAX_PETS + TANK_SCHOOL)
typedef struct {
    fish_job_t jobs[MAX_JOBS], portraits[TANK_MAX_PETS + 1];
} job_tables_t;
static job_tables_t *s_jt;
#define s_jobs      (s_jt->jobs)
#define s_portraits (s_jt->portraits)
static int s_job_n, s_portrait_n;
static const tank_t *s_tank;
static tank_ui_t s_ui;
static const tank_text_api_t *s_text;
static float s_clock;

typedef struct {
    int sp;
    float x, y, L, yaw, pitch, ph, amp, gulp, hunger, z, seed, sheen;
    bool school;
} pose_t;

static void make_job(fish_job_t *j, const pose_t *p) {
    const species_t *S = &SP[p->sp];
    float c = cosf(p->yaw), sign = c >= 0 ? 1.0f : -1.0f, fore = fmaxf(0.34f, fabsf(c));
    float ca = cosf(p->pitch), ta = tanf(p->pitch), L = p->L;
    float k = p->school ? 0 : fmaxf(0, (p->hunger - 60) / 40) * 0.7f;
    float bright = (1 - 0.3f * p->z) * (1 - k * 0.25f);
    float fmax = fmaxf(S->dorsal[3], S->anal[3]);
    float R = L * fmaxf(0.6f + S->tail + 0.15f, S->bh + fmax + 0.15f) + 2;
    memset(j, 0, sizeof(*j));
    j->sp = (uint8_t)p->sp;
    j->bx0 = (int16_t)floorf(p->x - R); j->bx1 = (int16_t)ceilf(p->x + R);
    float ry = R + fabsf(ta) * R;
    j->by0 = (int16_t)floorf(p->y - ry); j->by1 = (int16_t)ceilf(p->y + ry);
    // t(x) = 0.5 - (x - cx) * sign / (fore * cos(pitch) * L); the nose is t = 0
    float span = fore * ca * L;
    float t0 = 0.5f - (j->bx0 + 0.5f - p->x) * sign / span;
    j->t0_q20 = (int32_t)lrintf(t0 * 1048576.0f);
    j->dt_q20 = (int32_t)lrintf(-sign / span * 1048576.0f);
    j->yc0_q8 = (int32_t)lrintf((p->y + (j->bx0 + 0.5f - p->x) * ta * sign) * 256);
    j->dyc_q8 = (int32_t)lrintf(ta * sign * 256);
    j->ampL_q4 = (int32_t)lrintf(p->amp * L * 16);
    float cyc = p->ph / (2 * PI_F);
    j->ph_idx = (int32_t)lrintf((cyc - floorf(cyc)) * 256);
    j->L_q4 = (int32_t)lrintf(L * 16);
    j->bhL_q4 = (int32_t)lrintf(S->bh * L * 16);
    j->inv_tail_q8 = (int32_t)lrintf(256 / S->tail);
    j->tmax_q12 = (int32_t)lrintf((1 + S->tail + 0.03f) * 4096);
    j->tend_q12 = (int32_t)lrintf((1 + S->tail) * 4096);
    j->gulp_q8 = (int32_t)lrintf(p->gulp * 256);
    j->bright_q8 = (int32_t)lrintf(bright * 256);
    j->grey_q8 = (int32_t)lrintf(k * 256);
    j->fin_a_q8 = (int32_t)lrintf(S->fin_a * 256);
    j->sheen_q12 = (int32_t)lrintf(p->sheen * 4096);
    j->inv_dor_q16 = (int32_t)lrintf(65536.0f / (S->dorsal[3] * L * 16));
    j->inv_anal_q16 = (int32_t)lrintf(65536.0f / (S->anal[3] * L * 16));
    j->flap_q8 = (uint8_t)lrintf((0.55f + 0.45f * sinf(p->ph * 2.2f)) * 255);
    j->tex_off = p->sp == TANK_SP_RYUKIN ? (int16_t)((int)(p->seed * 8) % TEX_T) : 0;
    // eye at t = 0.13, a quarter of the body depth above the axis
    float te = 0.13f, ex = p->x + sign * (0.5f - te) * span;
    float spine = p->amp * sinf(PI_F * 1.8f * te - p->ph) * powf(te + 0.1f, 1.6f);
    j->ex_q4 = (int32_t)lrintf(ex * 16);
    j->ey_q4 = (int32_t)lrintf((p->y + (ex - p->x) * ta * sign + (spine - 0.25f * S->bh) * L) * 16);
    j->er_q4 = (int32_t)lrintf(fmaxf(0.9f, L * 0.058f) * 16);
    j->hx_q4 = (int32_t)lrintf(p->x * 16); j->hy_q4 = (int32_t)lrintf(p->y * 16);
    j->hr_q4 = (int32_t)lrintf(L * 0.85f * 16);
    j->halo_a = (int32_t)lrintf(0.07f * bright * (1 - k) * 256);
    if (p->sp == TANK_SP_LANTERN) {
        j->lure_on = true;
        float sw = sinf(p->ph * 0.6f) * 0.06f;
        const float pts[3][2] = {{0.2f, -0.85f}, {0.02f, -2.1f}, {-0.16f + sw, -1.45f}};
        for (int i = 0; i < 3; i++) {
            float a = (0.5f - pts[i][0]) * span * sign;     // along the screen x from the centre
            j->lure[i][0] = (int32_t)lrintf((p->x + a) * 16);
            j->lure[i][1] = (int32_t)lrintf((p->y + a * ta * sign + pts[i][1] * S->bh * L) * 16);
        }
        j->lure_pulse = (uint8_t)lrintf((0.7f + 0.3f * sinf(s_clock * 2.6f + p->seed)) * 255);
    }
    j->hungry_dots = !p->school && p->hunger > 85;
}

static inline void tone(const fish_job_t *j, int *r, int *g, int *b) {
    int rr = (*r * j->bright_q8) >> 8, gg = (*g * j->bright_q8) >> 8, bb = (*b * j->bright_q8) >> 8;
    if (j->grey_q8) {
        int l = (rr + gg + bb) / 3;
        rr += ((l - rr) * j->grey_q8) >> 8; gg += ((l - gg) * j->grey_q8) >> 8; bb += ((l - bb) * j->grey_q8) >> 8;
    }
    *r = rr; *g = gg; *b = bb;
}

static void draw_fish(const fish_job_t *j) {
    if (j->by1 < s_y0 || j->by0 >= s_y1 || j->bx1 < 0 || j->bx0 >= W) return;
    const int sp = j->sp;
    const species_t *S = &SP[sp];
    halo(j->hx_q4, j->hy_q4, j->hr_q4, S->glow, j->halo_a);
    const int x_start = j->bx0 < 0 ? 0 : j->bx0, x_end = j->bx1 >= W ? W - 1 : j->bx1;
    const int L = j->L_q4;
    const int fin_tail_a = j->fin_a_q8;
    for (int x = x_start; x <= x_end; x++) {
        int col = x - j->bx0;
        int32_t t12 = (j->t0_q20 + col * j->dt_q20) >> 8;
        if (t12 < -245 || t12 > j->tmax_q12) continue;
        int tw = t12 < 0 ? 0 : t12;
        int env = s_env[clampi((tw * 80) >> 12, 0, ENV_N - 1)];
        int s = isin(((tw * 230) >> 12) - j->ph_idx);
        int spine = (int)((((int64_t)j->ampL_q4 * s) >> 15) * env >> 12);
        int yc = ((j->yc0_q8 + col * j->dyc_q8) >> 4) + spine;            // Q4
        int hh = 0;
        if (t12 >= 0 && t12 <= 4096) hh = (j->bhL_q4 * s_shape[sp][(t12 * SHAPE_N) >> 12]) >> 12;
        // tail
        int th = 0, notch = -1, tail_end = 256, s_idx = 0, tail_alpha = 0;
        if (t12 > 3768) {
            int s12 = clampi(((t12 - 4096) * j->inv_tail_q8) >> 8, 0, 4096);
            s_idx = (s12 * TAIL_N) >> 12;
            th = (L * s_tail_h[sp][s_idx]) >> 12;
            notch = s_tail_notch[sp][s_idx] < 0 ? -1 : (L * s_tail_notch[sp][s_idx]) >> 12;
            tail_end = clampi((8 - (((t12 - j->tend_q12) * L) >> 12)) * 16, 0, 256);   // AA at the tip
            tail_alpha = (fin_tail_a * (256 - ((s12 >> 4) * (s12 >> 4) * 115 >> 16))) >> 8;
        }
        // fins (heights above/below the body edge)
        int fi = clampi((tw * 80) >> 12, 0, FIN_N - 1);
        int dlo = (L * s_fin[sp][0][fi][0]) >> 12, dhi = (L * s_fin[sp][0][fi][1]) >> 12;
        int alo = (L * s_fin[sp][1][fi][0]) >> 12, ahi = (L * s_fin[sp][1][fi][1]) >> 12;
        bool dor = t12 > 0 && s_fin[sp][0][fi][0] <= s_fin[sp][0][fi][1];
        bool anal = t12 > 0 && s_fin[sp][1][fi][0] <= s_fin[sp][1][fi][1];
        bool angel_stripe = sp == TANK_SP_ANGEL && t12 > 2253 && t12 < 2662;
        int up = hh, down = hh;
        if (th > up) up = th;
        if (th > down) down = th;
        if (dor && hh + dhi > up) up = hh + dhi;
        if (anal && hh + ahi > down) down = hh + ahi;
        if (!up && !down) continue;
        int ytop = (yc - up - 16) >> 4, ybot = (yc + down + 16) >> 4;
        if (ytop < s_y0) ytop = s_y0;
        if (ybot >= s_y1) ybot = s_y1 - 1;
        if (ytop > ybot) continue;
        // per-column body constants
        int tex_t = clampi(((t12 * TEX_T) >> 12) + j->tex_off, 0, 10000) % TEX_T;
        int inv2hh = hh > 0 ? (TEX_N << 16) / (2 * hh) : 0;
        int dist = t12 - j->sheen_q12;
        if (dist < 0) dist = -dist;
        int sheen = dist < 1200 ? (int)(77 * expf(-(dist / 287.0f) * (dist / 287.0f))) : 0;   // 0.3 * exp
        int tfac = 256 - ((tw * 154) >> 12);                                                  // 1 - 0.6 t
        int pt = (t12 - 1229) * 6;                                                            // (t - 0.3) / 0.17, Q12
        int pect_c = 0, pect_h = 0;
        bool pect = sp != TANK_SP_NEON && pt > 0 && pt < 4096 && hh > 0;
        if (pect) {
            pect_c = (L * (246 + (pt * 205 >> 12))) >> 12;                                   // (0.06 + pt 0.05) L
            pect_h = (((L * 369) >> 12) * j->flap_q8 >> 8) * (4096 - pt) >> 12;               // 0.09 L (1 - pt)
        }
        for (int y = ytop; y <= ybot; y++) {
            int yr = y * 16 + 8 - yc, a = yr < 0 ? -yr : yr;
            int r, g, b;
            if (th > 0 && a < th + 8) {
                int cov = clampi((th - a + 8) * 16, 0, 256);
                if (notch >= 0) cov = (cov * clampi((a - notch + 8) * 16, 0, 256)) >> 8;
                cov = (cov * tail_end) >> 8;
                if (cov > 0) {
                    rgb_t c = s_grad[sp][0][clampi(s_idx >> 2, 0, GRAD_N - 1)];
                    r = c.r; g = c.g; b = c.b;
                    if (S->ray_k) {
                        int ray = 230 + ((26 * isin(yr * S->ray_k * 41 / (th > 16 ? th : 16))) >> 15);
                        r = r * ray >> 8; g = g * ray >> 8; b = b * ray >> 8;
                    }
                    tone(j, &r, &g, &b);
                    int rim = clampi((26 - (th - a)) * 16, 0, 256) * 102 * j->bright_q8 >> 16;
                    r += ((255 - r) * rim) >> 8; g += ((255 - g) * rim) >> 8; b += ((255 - b) * rim) >> 8;
                    blend(x, y, r, g, b, (cov * tail_alpha) >> 8);
                }
            }
            if (dor && yr < 0) {
                int h = -yr - hh;
                int cov = clampi((h - dlo + 8) * 16, 0, 256);
                int cov2 = clampi((dhi - h + 8) * 16, 0, 256);
                if (cov2 < cov) cov = cov2;
                if (cov > 0) {
                    int q = clampi((h * j->inv_dor_q16) >> 12, 0, 15);
                    rgb_t c = angel_stripe ? (rgb_t){40, 40, 52} : s_grad[sp][1][q];
                    r = c.r; g = c.g; b = c.b;
                    tone(j, &r, &g, &b);
                    int rim = clampi((22 - (dhi - h)) * 16, 0, 256) * 90 * j->bright_q8 >> 16;
                    r += ((255 - r) * rim) >> 8; g += ((255 - g) * rim) >> 8; b += ((255 - b) * rim) >> 8;
                    blend(x, y, r, g, b, (cov * j->fin_a_q8 * (236 - q * 6)) >> 16);
                }
            }
            if (anal && yr > 0) {
                int h = yr - hh;
                int cov = clampi((h - alo + 8) * 16, 0, 256);
                int cov2 = clampi((ahi - h + 8) * 16, 0, 256);
                if (cov2 < cov) cov = cov2;
                if (cov > 0) {
                    int q = clampi((h * j->inv_anal_q16) >> 12, 0, 15);
                    rgb_t c = angel_stripe ? (rgb_t){40, 40, 52} : s_grad[sp][1][q];
                    r = c.r * 217 >> 8; g = c.g * 217 >> 8; b = c.b * 217 >> 8;
                    tone(j, &r, &g, &b);
                    int rim = clampi((22 - (ahi - h)) * 16, 0, 256) * 77 * j->bright_q8 >> 16;
                    r += ((255 - r) * rim) >> 8; g += ((255 - g) * rim) >> 8; b += ((255 - b) * rim) >> 8;
                    blend(x, y, r, g, b, (cov * j->fin_a_q8 * (236 - q * 6)) >> 16);
                }
            }
            if (hh > 0 && a < hh + 8) {
                int cov = clampi((hh - a + 8) * 16, 0, 256);
                if (j->gulp_q8 && t12 < 328 && a < ((hh * j->gulp_q8) >> 9)) cov = 0;
                if (cov > 0) {
                    int n = clampi(((yr + hh) * inv2hh) >> 16, 0, TEX_N - 1);
                    uint16_t c = s_tex[sp][tex_t][n];
                    r = (c >> 11) << 3; g = ((c >> 5) & 63) << 2; b = (c & 31) << 3;
                    int m = s_light_mul[n];
                    r = r * m >> 8; g = g * m >> 8; b = b * m >> 8;
                    tone(j, &r, &g, &b);
                    int hl = (((s_light_hl[n] * tfac) >> 8) + sheen) * j->bright_q8 >> 8;
                    if (hl > 255) hl = 255;
                    r += ((255 - r) * hl) >> 8; g += ((255 - g) * hl) >> 8; b += ((255 - b) * hl) >> 8;
                    blend(x, y, r, g, b, cov);
                    if (pect) {
                        int d = yr - pect_c;
                        if (d < 0) d = -d;
                        int pc = clampi((pect_h - d + 8) * 16, 0, 256);
                        if (pc > 0) {
                            rgb_t fc = s_grad[sp][1][clampi(pt >> 8, 0, 15)];
                            int fr = fc.r, fg = fc.g, fb = fc.b;
                            tone(j, &fr, &fg, &fb);
                            blend(x, y, fr, fg, fb, (pc * 97) >> 8);
                        }
                    }
                }
            }
        }
    }
    // eye: coloured iris, dark pupil, a catch-light
    rgb_t iris = S->eye;
    int ir = iris.r, ig = iris.g, ib = iris.b;
    tone(j, &ir, &ig, &ib);
    disk(j->ex_q4, j->ey_q4, j->er_q4, (rgb_t){(uint8_t)ir, (uint8_t)ig, (uint8_t)ib}, 256, false);
    disk(j->ex_q4, j->ey_q4, j->er_q4 * 62 / 100, (rgb_t){8, 8, 12}, 256, false);
    if (j->er_q4 >= 24) disk(j->ex_q4 - j->er_q4 / 4, j->ey_q4 - j->er_q4 * 35 / 100, j->er_q4 * 38 / 100, (rgb_t){255, 255, 255}, 230, false);
    if (j->lure_on) {
        for (int i = 0; i <= 12; i++) {
            int u = i * 256 / 12, a = (256 - u) * (256 - u) >> 8, b2 = 2 * u * (256 - u) >> 8, c2 = u * u >> 8;
            int px = (a * j->lure[0][0] + b2 * j->lure[1][0] + c2 * j->lure[2][0]) >> 8;
            int py = (a * j->lure[0][1] + b2 * j->lure[1][1] + c2 * j->lure[2][1]) >> 8;
            int sr = 120 * j->bright_q8 >> 8, sg = 100 * j->bright_q8 >> 8, sb = 190 * j->bright_q8 >> 8;
            disk(px, py, 8, (rgb_t){(uint8_t)sr, (uint8_t)sg, (uint8_t)sb}, 230, false);
        }
        halo(j->lure[2][0], j->lure[2][1], 80 + L * 16 / 30, (rgb_t){255, 196, 70}, (154 * j->lure_pulse * j->bright_q8) >> 16);
        disk(j->lure[2][0], j->lure[2][1], 20 + L / 24, (rgb_t){255, 248, 210}, 256, false);
    }
}

// ------------------------------------------------------------------- text ---
static int text_width(tank_font_t f, const char *s) {
    int w = 0;
    tank_glyph_t gl;
    for (; *s; s++) if (s_text && s_text->glyph(f, (uint8_t)*s, &gl)) w += gl.adv_w;
    return w;
}
// Draw text whose line is vertically centred on cy; align: 0 left, 1 centre, 2 right.
static void text(tank_font_t f, const char *s, int x, int cy, int align, rgb_t c, int a) {
    if (!s_text || a <= 0) return;
    int lh = s_text->line_height[f], top = cy - lh / 2;
    if (top > s_y1 || top + lh < s_y0) return;
    if (align) x -= align == 1 ? text_width(f, s) / 2 : text_width(f, s);
    int base = top + lh - s_text->base_line[f];
    tank_glyph_t gl;
    for (; *s; s++) {
        if (!s_text->glyph(f, (uint8_t)*s, &gl)) continue;
        int gx = x + gl.ofs_x, gy = base - gl.box_h - gl.ofs_y;
        for (int yy = 0; yy < gl.box_h; yy++) {
            int y = gy + yy;
            if (y < s_y0 || y >= s_y1) continue;
            for (int xx = 0; xx < gl.box_w; xx++) {
                int i = yy * gl.box_w + xx;
                int v = (gl.bitmap[i >> 1] >> ((i & 1) ? 0 : 4)) & 15;
                if (v) blend(gx + xx, y, c.r, c.g, c.b, (v * 17 * a) >> 8);
            }
        }
        x += gl.adv_w;
    }
}

// ----------------------------------------------------------------- frame ----
static void pose_from_fish(pose_t *p, const tank_fish_t *f) {
    float cyc = (s_clock * 0.28f + f->seed) / 2.4f;
    *p = (pose_t){f->sp, f->x, f->y, tank_fish_len(f), f->yaw, f->pitch, f->ph, f->amp, f->gulp, f->hunger, f->z, f->seed,
                  (cyc - floorf(cyc)) * 2.4f - 0.7f, f->sp == TANK_SP_NEON};
}

#define PANEL_X 18
#define PANEL_Y 36
#define PANEL_W 204
#define PANEL_ROW 30

void tank_art_begin_frame(const tank_t *t, const tank_ui_t *ui, const tank_text_api_t *text_api) {
    s_tank = t; s_ui = *ui; s_text = text_api; s_clock = t->clock;
    s_job_n = 0;
    const tank_fish_t *all[MAX_JOBS];
    int n = 0;
    for (int i = 0; i < t->pet_count; i++) all[n++] = &t->pets[i];
    for (int i = 0; i < TANK_SCHOOL; i++) all[n++] = &t->school[i];
    for (int i = 1; i < n; i++) {   // far fish first
        const tank_fish_t *f = all[i];
        int k = i - 1;
        while (k >= 0 && all[k]->z < f->z) { all[k + 1] = all[k]; k--; }
        all[k + 1] = f;
    }
    for (int i = 0; i < n; i++) {
        pose_t p;
        pose_from_fish(&p, all[i]);
        make_job(&s_jobs[s_job_n++], &p);
    }
    s_portrait_n = 0;
    if (ui->info) {
        for (int i = 0; i <= t->pet_count; i++) {
            int sp = i < t->pet_count ? t->pets[i].sp : TANK_SP_NEON;
            float full = tank_species_len[sp] * (1 + SP[sp].tail);
            float L = tank_species_len[sp] * fminf(1, 26 / full);
            pose_t p = {sp, PANEL_X + 24, PANEL_Y + 34 + i * PANEL_ROW, L, 0, 0, s_clock * 4, 0.03f, 0, 0, 0, 1, -9, true};
            make_job(&s_portraits[s_portrait_n++], &p);
        }
    }
}

static void draw_decor(void) {
    const float tm = s_clock;
    // faint glow along the floor
    for (int y = TANK_FLOOR + 3; y < TANK_FLOOR + 14; y++) {
        if (y < s_y0 || y >= s_y1) continue;
        int a = 77 * (TANK_FLOOR + 14 - y) / 11;
        for (int x = 0; x < W; x++) add(x, y, 16, 60, 72, a);
    }
    for (int i = 0; i < 3; i++) {
        int cx = (int)(STONES[i][0] * 16), cy = (int)(STONES[i][1] * 16), rx = (int)STONES[i][2], ry = (int)STONES[i][3];
        int irx2 = (1 << 24) / (rx * rx * 256), iry2 = (1 << 24) / (ry * ry * 256);
        for (int y = (cy >> 4) - ry; y <= (cy >> 4); y++) {
            if (y < s_y0 || y >= s_y1) continue;
            int dy = y * 16 + 8 - cy, top = ((cy >> 4) - y) * 256 / ry;   // 0..256
            for (int x = (cx >> 4) - rx; x <= (cx >> 4) + rx; x++) {
                int dx = x * 16 + 8 - cx;
                int v = ((dx * dx * irx2) >> 16) + ((dy * dy * iry2) >> 16);   // Q8, 256 = edge
                if (v >= 256) continue;
                int k = top > 184 ? (top - 184) * 3 : 0;
                if (k > 256) k = 256;
                int al = (256 - v) * ry;
                blend(x, y, 30 + (90 * k >> 8), 40 + (110 * k >> 8), 56 + (116 * k >> 8), al > 256 ? 256 : al);
            }
        }
    }
    // kelp: one anti-aliased span per row, leaves as small disks
    for (int k = 0; k < 4; k++) {
        float x0 = KELP[k][0], h = KELP[k][1], p = KELP[k][2];
        int ybase = TANK_FLOOR + 4;
        if (ybase - (int)h - 12 >= s_y1 || ybase + 2 < s_y0) continue;
        int base_idx = (int)((tm * 1.0f + p) / (2 * PI_F) * 256 * 256);
        for (int j = 0; j < (int)h; j++) {
            int y = ybase - j;
            int q8 = j * 256 / (int)h;
            int sway = (isin((base_idx + j * 470) >> 8) * s_pow14[q8 >> 2] * 10) >> 15;   // px * 255
            int xc = (int)(x0 * 16) + sway * 16 / 255, hw = 24 - (24 * 141 * q8 >> 16);   // Q4: 1.5 px tapering
            rgb_t c = {(uint8_t)(24 + (72 * q8 >> 8)), (uint8_t)(130 + (106 * q8 >> 8)), (uint8_t)(78 + (92 * q8 >> 8))};
            if (y >= s_y0 && y < s_y1) {
                for (int x = ((xc - hw) >> 4) - 1; x <= ((xc + hw) >> 4) + 1; x++) {
                    int d = x * 16 + 8 - xc;
                    int cov = (hw - (d < 0 ? -d : d) + 8) * 16;
                    if (cov > 0) blend(x, y, c.r, c.g, c.b, (clampi(cov, 0, 256) * 243) >> 8);
                }
            }
            if (j % 14 == 7 && q8 < 230 && y - 10 < s_y1 && y + 2 >= s_y0) {
                float xcf = xc / 16.0f;
                int side = (j / 14) % 2 ? 1 : -1;
                float lsw = sinf(tm * 1.3f + j * 0.1f + p) * 0.8f;
                for (int e = 1; e <= 9; e++) {
                    float u = e / 9.0f;
                    float r = 1.9f * sinf(PI_F * fminf(0.95f, u * 0.9f + 0.08f));
                    disk((int)((xcf + side * e * 1.15f) * 16), (int)((y - e * 1.0f + e * e * 0.045f + lsw * u) * 16), (int)(r * 16),
                         mixc(c, (rgb_t){150, 255, 200}, u * 0.4f), 217, false);
                }
            }
        }
    }
    // coral with glowing tips, swaying slightly
    float cs = sinf(tm * 0.8f) * 0.035f;
    for (int i = 0; i < s_coral_n; i++) {
        const branch_t *b = &s_coral[i];
        if (fmaxf(b->y1, b->y2) + 4 < s_y0 || fminf(b->y1, b->y2) - 8 >= s_y1) continue;
        int n = (int)ceilf(hypotf(b->x2 - b->x1, b->y2 - b->y1) * 1.5f);
        rgb_t col = mixc((rgb_t){255, 96, 132}, (rgb_t){255, 180, 130}, 1 - b->depth / 3.0f);
        for (int k = 0; k <= n; k++) {
            float u = (float)k / n, x = b->x1 + (b->x2 - b->x1) * u, y = b->y1 + (b->y2 - b->y1) * u;
            disk((int)((x + (TANK_FLOOR + 3 - y) * cs) * 16), (int)(y * 16), (int)(b->w * (1 - u * 0.25f) * 16), col, 256, false);
        }
        if (b->depth == 0) {
            int tx = (int)((b->x2 + (TANK_FLOOR + 3 - b->y2) * cs) * 16), ty = (int)(b->y2 * 16);
            halo(tx, ty, 96, (rgb_t){255, 120, 150}, 77);
            disk(tx, ty, 27, (rgb_t){255, 226, 205}, 256, false);
        }
    }
    // grass blades
    for (int i = 0; i < s_grass_n; i++) {
        const blade_t *gb = &s_grass[i];
        int ybase = TANK_FLOOR + 4;
        if (ybase - (int)gb->h >= s_y1 || ybase < s_y0) continue;
        int h = (int)gb->h, x0 = (int)(gb->x * 16), lean = (int)(gb->lean * gb->h * 16);
        int sw = (int)(sinf(tm * 1.6f + gb->p) * 0.22f * gb->h * 16), cb = (int)(gb->c * 51);
        for (int j = 0; j < h; j++) {
            int y = ybase - j;
            if (y < s_y0 || y >= s_y1) continue;
            int q = j * 256 / h;                                   // Q8
            int xc = x0 + (lean * q >> 8) + (sw * (q * q >> 8) >> 8), hw = 13 - (13 * 154 * q >> 16);
            int k = (q * 205 >> 8) + cb;                           // 0.8 q + 0.2 c
            rgb_t c = {(uint8_t)(34 + (116 * k >> 8)), (uint8_t)(140 + (115 * k >> 8)), (uint8_t)(64 + (96 * k >> 8))};
            for (int x = ((xc - hw) >> 4) - 1; x <= ((xc + hw) >> 4) + 1; x++) {
                int d = x * 16 + 8 - xc;
                int cov = (hw - (d < 0 ? -d : d) + 8) * 16;
                if (cov > 0) blend(x, y, c.r, c.g, c.b, (clampi(cov, 0, 256) * 243) >> 8);
            }
        }
    }
}

static void draw_effects(void) {
    const tank_t *t = s_tank;
    for (int i = 0; i < TANK_MOTES; i++) {
        const tank_mote_t *m = &t->motes[i];
        if ((int)m->y < s_y0 || (int)m->y >= s_y1) continue;
        float tw = 0.5f + 0.5f * sinf(m->ph * 1.7f);
        add((int)m->x, (int)m->y, 150, 210, 255, (int)((0.08f + 0.22f * (1 - m->z)) * tw * 256));
    }
    for (int i = 0; i < t->flake_count; i++) {
        const tank_flake_t *p = &t->flakes[i];
        if (p->y + 6 < s_y0 || p->y - 6 >= s_y1) continue;
        static const rgb_t tint[3] = {{255, 150, 60}, {238, 96, 52}, {255, 208, 120}};
        float a = p->rest > 17 ? (22 - p->rest) / 5 : 1;
        int ai = (int)(a * 256), dx = (int)(cosf(p->rot) * 0.9f * 16), dy = (int)(sinf(p->rot) * 0.5f * 16);
        int x = (int)(p->x * 16), y = (int)(p->y * 16);
        halo(x, y, 64, (rgb_t){255, 140, 60}, (31 * ai) >> 8);
        disk(x - dx, y - dy, 14, tint[p->tint % 3], ai, false);
        disk(x + dx, y + dy, 14, tint[p->tint % 3], ai, false);
    }
    for (int i = 0; i < t->bubble_count; i++) {
        const tank_bubble_t *b = &t->bubbles[i];
        if (b->y + 4 < s_y0 || b->y - 4 >= s_y1) continue;
        float x = b->x + sinf(b->ph) * 1.2f;
        ring((int)(x * 16), (int)(b->y * 16), (int)(b->r * 16), 20, (rgb_t){160, 230, 255}, 141, true);
        add((int)(x - b->r * 0.4f), (int)(b->y - b->r * 0.4f), 255, 255, 255, 179);
    }
    for (int i = 0; i < t->ring_count; i++) {
        const tank_ring_t *r = &t->rings[i];
        if (r->local) ring((int)(r->x * 16), (int)(r->y * 16), (int)(r->r * 16), 26, (rgb_t){255, 220, 140}, (int)(r->life * 256), true);
        else ring(TANK_W / 2 * 16, (TANK_CEIL - 10) * 16, (int)(r->r * 16), 26, TEAL, (int)(r->life * 0.6f * 256), true);
    }
    for (int i = 0; i < t->heart_count; i++) {   // tiny hearts above a fish that just ate
        const tank_heart_t *h = &t->hearts[i];
        if (h->y + 4 < s_y0 || h->y - 4 >= s_y1) continue;
        static const char *heart[6] = {".##.##.", "#######", "#######", ".#####.", "..###..", "...#..."};
        int a = (int)(fminf(1, h->life * 1.5f) * 256);
        for (int yy = 0; yy < 6; yy++) for (int xx = 0; xx < 7; xx++)
            if (heart[yy][xx] == '#') blend((int)h->x - 3 + xx, (int)h->y - 3 + yy, 255, 110, 160, a);
    }
}

static void draw_mic(int x, int y, rgb_t c, int a) {
    disk((x + 3) * 16, (y + 2) * 16, 40, c, a, false);
    rect(x + 1, y + 2, 5, 4, c, a);
    disk((x + 3) * 16, (y + 6) * 16, 40, c, a, false);
    for (int k = -5; k <= 5; k++) {   // the stand's arc
        float an = k / 5.0f * 1.2f;
        blend(x + 3 + (int)lrintf(sinf(an) * 5.0f), y + 6 + (int)lrintf(cosf(an) * 4.5f), c.r, c.g, c.b, a);
    }
    rect(x + 3, y + 11, 1, 3, c, a);
}

static void draw_overlay(void) {
    const tank_t *t = s_tank;
    const tank_ui_t *ui = &s_ui;
    rgb_t ink = {207, 233, 238};
    for (int i = 0; i < t->pet_count; i++) {
        const tank_fish_t *f = &t->pets[i];
        if (f->hunger <= 85 || ((int)(s_clock * 2) & 1)) continue;
        float s = cosf(f->yaw) >= 0 ? 1.0f : -1.0f, L = tank_fish_len(f);
        for (int k = 0; k < 3; k++) disk((int)((f->x + s * L * 0.2f + k * 3) * 16), (int)((f->y - L * 0.55f) * 16), 13, (rgb_t){230, 230, 240}, 218, false);
    }
    if (ui->info && PANEL_Y + 30 + s_portrait_n * PANEL_ROW >= s_y0 && PANEL_Y < s_y1) {
        int h = 30 + s_portrait_n * PANEL_ROW;
        round_rect(PANEL_X, PANEL_Y, PANEL_W, h, 12, (rgb_t){6, 18, 28}, 235);
        text(TANK_FONT_MEDIUM, "MY TANK", PANEL_X + 14, PANEL_Y + 15, 0, TEAL, 256);
        text(TANK_FONT_SMALL, "FULL", PANEL_X + PANEL_W - 14, PANEL_Y + 15, 2, (rgb_t){127, 154, 166}, 256);
        for (int i = 0; i < s_portrait_n; i++) {
            int y = PANEL_Y + 34 + i * PANEL_ROW;
            draw_fish(&s_portraits[i]);
            float hunger;
            char name[16];
            const char *stage;
            static const char *const STAGE_EN[3] = {"FRY", "JUV", "ADULT"};
            if (i < t->pet_count) {
                hunger = t->pets[i].hunger;
                const char *src = tank_names[t->pets[i].name];
                int k = 0;
                for (; src[k] && k < 15; k++) name[k] = (char)(src[k] >= 'a' && src[k] <= 'z' ? src[k] - 32 : src[k]);
                name[k] = 0;
                stage = STAGE_EN[t->pets[i].stage];
            } else {
                hunger = 0;
                for (int k = 0; k < TANK_SCHOOL; k++) hunger += t->school[k].hunger;
                hunger /= TANK_SCHOOL;
                memcpy(name, "NEON x7", 8);
                stage = "SCHOOL";
            }
            text(TANK_FONT_MEDIUM, name, PANEL_X + 48, y - 6, 0, (rgb_t){233, 246, 244}, 256);
            text(TANK_FONT_SMALL, stage, PANEL_X + 48, y + 7, 0, (rgb_t){127, 154, 166}, 256);
            int full = (int)(100 - hunger);
            round_rect(PANEL_X + 122, y - 3, 68, 6, 3, (rgb_t){27, 52, 66}, 256);
            int bw = full * 68 / 100;
            if (bw < 6) bw = 6;
            rgb_t lo = full < 30 ? (rgb_t){255, 122, 69} : (rgb_t){31, 169, 154};
            rgb_t hi = full < 30 ? (rgb_t){255, 178, 127} : (rgb_t){111, 240, 220};
            for (int x = 0; x < bw; x++) {   // gradient bar with round ends
                rgb_t c = mixc(lo, hi, x / 68.0f);
                for (int yy = 0; yy < 6; yy++) {
                    float ex = fminf(x + 0.5f, bw - x - 0.5f), ey = fminf(yy + 0.5f, 6 - yy - 0.5f);
                    float cov = (ex < 3 && ey < 3) ? clampf(3 - hypotf(3 - ex, 3 - ey) + 0.5f, 0, 1) : 1;
                    blend(PANEL_X + 122 + x, y - 3 + yy, c.r, c.g, c.b, (int)(cov * 256));
                }
            }
        }
    }
    if (ui->hud > 0 && s_y0 < 24) {
        int a = (int)(fminf(1, ui->hud) * 256);
        char buf[16];
        int n = t->pet_count + TANK_SCHOOL, k = 0;
        if (n >= 10) buf[k++] = (char)('0' + n / 10);
        buf[k++] = (char)('0' + n % 10);
        memcpy(buf + k, " FISH", 6);
        text(TANK_FONT_SMALL, buf, 30, 14, 0, ink, a);
        rgb_t mc = ui->listening ? TEAL : (rgb_t){107, 123, 134};
        draw_mic(110, 6, mc, a);
        if (!ui->listening) for (int i = 0; i < 13; i++) blend(108 + i, 6 + i, 255, 122, 69, a);
        for (int i = 0; i < 3; i++) rect(124 + i * 4, 15 - i * 3, 2, 4 + i * 3, i <= ui->sensitivity ? mc : (rgb_t){36, 64, 79}, a);
        if (ui->battery >= 0) {
            char pct[8];
            int p = ui->battery > 100 ? 100 : ui->battery, m = 0;
            if (p >= 100) pct[m++] = '1';
            if (p >= 10) pct[m++] = (char)('0' + (p / 10) % 10);
            pct[m++] = (char)('0' + p % 10);
            pct[m++] = '%'; pct[m] = 0;
            text(TANK_FONT_SMALL, pct, 186, 14, 2, ink, a);
            rect(190, 9, 17, 1, ink, a); rect(190, 18, 17, 1, ink, a); rect(190, 9, 1, 10, ink, a); rect(206, 9, 1, 10, ink, a);
            rect(207, 12, 2, 4, ink, a);
            rect(192, 11, (p * 13 + 50) / 100 > 1 ? (p * 13 + 50) / 100 : 1, 6, p > 20 ? TEAL : (rgb_t){255, 122, 69}, a);
        }
    }
    if (ui->toast && ui->toast_alpha > 0 && s_y1 > 268 && s_y0 < 294) {
        int a = (int)(fminf(1, ui->toast_alpha) * 256);
        int w = text_width(TANK_FONT_MEDIUM, ui->toast) + 26;
        round_rect(120 - w / 2, 270, w, 22, 11, (rgb_t){53, 208, 186}, (a * 150) >> 8);
        round_rect(121 - w / 2, 271, w - 2, 20, 10, (rgb_t){6, 18, 28}, a);
        text(TANK_FONT_MEDIUM, ui->toast, 120, 281, 1, (rgb_t){233, 246, 244}, a);
    }
    if (ui->hint && ui->hint_alpha > 0 && !ui->info && s_y1 > 150 && s_y0 < 170) {
        int a = (int)(fminf(1, ui->hint_alpha) * 256);
        for (int dx = -1; dx <= 1; dx += 2) text(TANK_FONT_MEDIUM, ui->hint, 120 + dx, 160, 1, TEAL, a / 4);
        text(TANK_FONT_MEDIUM, ui->hint, 120, 160, 1, (rgb_t){191, 247, 238}, a);
    }
}

static void mask_corners(void) {
    for (int y = s_y0; y < s_y1; y++) {
        int row = y < 30 ? y : (y >= H - 30 ? H - 1 - y : -1);
        if (row < 0) continue;
        int inset = s_corner[row], full = inset >> 4, part = 256 - ((inset & 15) << 4);
        uint16_t *p = &s_band[(y - s_y0) * W];
        for (int x = 0; x < full; x++) { p[x] = 0; p[W - 1 - x] = 0; }
        blend(full, y, 0, 0, 0, 256 - part);
        blend(W - 1 - full, y, 0, 0, 0, 256 - part);
    }
}

void tank_art_render_band(uint16_t *band, int y0, int rows) {
    s_band = band; s_y0 = y0; s_y1 = y0 + rows;
    memset(band, 0, (size_t)W * rows * sizeof(uint16_t));
    if (!s_tank) return;
    if (s_tank->decor) draw_decor();
    for (int i = 0; i < s_job_n; i++) draw_fish(&s_jobs[i]);
    draw_effects();
    draw_overlay();
    mask_corners();
}

static bool art_alloc(void) {
    if (!s_sp) s_sp = malloc(sizeof(*s_sp));
    if (!s_decor) s_decor = malloc(sizeof(*s_decor));
    if (!s_jt) s_jt = malloc(sizeof(*s_jt));
    if (s_sp && s_decor && s_jt) return true;
    tank_art_deinit();
    return false;
}

void tank_art_deinit(void) {
    free(s_sp);
    free(s_decor);
    free(s_jt);
    s_sp = NULL;
    s_decor = NULL;
    s_jt = NULL;
    s_job_n = 0;
    s_portrait_n = 0;
    s_tank = NULL;
}
