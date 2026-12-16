// Host test for main/tank_tap.c: synthetic knocks, speech, a clap and piano notes,
// the same scenario as the browser preview's built-in test sound.
#include "tank_tap.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR TANK_TAP_SAMPLE_RATE
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static unsigned s_seed;
static double rnd(void) { s_seed = s_seed * 1103515245u + 12345u; return (s_seed >> 8) / 16777216.0; }
static double noise(void) { return (rnd() + rnd() + rnd() - 1.5) * 1.15; }

static void knock_at(float *b, int len, double t, double amp) {
    static const double modes[4][3] = {{190, 0.022, 1}, {430, 0.014, 0.7}, {1150, 0.006, 0.5}, {2600, 0.003, 0.35}};
    int i0 = (int)lround(t * SR), n = (int)(SR * 0.15);
    for (int i = 0; i < n && i0 + i < len; i++) {
        double s = (double)i / SR, v = 0;
        for (int m = 0; m < 4; m++) v += modes[m][2] * sin(2 * M_PI * modes[m][0] * s) * exp(-s / modes[m][1]);
        v += noise() * exp(-s / 0.0015) * 0.8;
        b[i0 + i] += (float)(v * amp * 0.6);
    }
}

typedef struct { double a, z; int want; const char *name; } segment_t;

static int build_scene(float *b, int len, segment_t *seg) {
    s_seed = 777;
    for (int i = 0; i < len; i++) b[i] = (float)(noise() * 25);
    knock_at(b, len, 1.0, 11000); knock_at(b, len, 1.45, 9000); knock_at(b, len, 1.9, 13000);
    for (int s = 0; s < 5; s++) {  // speech-like syllables
        double t0 = 2.6 + s * 0.24, d = 0.18;
        for (int i = 0; i < d * SR; i++) {
            double tt = (double)i / SR, env = fmin(1, tt / 0.04) * fmin(1, (d - tt) / 0.04);
            double f0 = 140 + 50 * sin(s + tt * 6), v = 0;
            for (int h = 1; h <= 12; h++) {
                double f = f0 * h, w = exp(-pow((f - 700) / 300, 2)) + 0.6 * exp(-pow((f - 1250) / 350, 2)) + 0.15;
                v += w * sin(2 * M_PI * f * (t0 + tt));
            }
            b[(int)lround((t0 + tt) * SR)] += (float)(v * env * 2200);
        }
    }
    for (int i = 0; i < 0.3 * SR; i++) {  // clap with a weak room tail
        double tt = (double)i / SR;
        b[(int)lround(4.4 * SR) + i] += (float)(noise() * (14000 * exp(-tt / 0.008) + 700 * exp(-tt / 0.12)));
    }
    const double notes[3][2] = {{5.0, 262}, {5.45, 330}, {5.85, 392}};
    for (int k = 0; k < 3; k++) {  // piano-like: sharp attack, long sustain
        double t0 = notes[k][0], f = notes[k][1];
        for (int i = 0; i < (6.45 - t0) * SR; i++) {
            double tt = (double)i / SR;
            double env = fmin(1, tt / 0.004) * exp(-tt / 0.6) * fmin(1, (6.45 - t0 - tt) / 0.05), v = 0;
            for (int h = 1; h <= 5; h++) v += sin(2 * M_PI * f * h * tt) / h;
            b[(int)lround(t0 * SR) + i] += (float)(v * env * 5000);
        }
    }
    knock_at(b, len, 6.95, 10000); knock_at(b, len, 7.35, 7000);
    segment_t s[] = {
        {0.9, 2.4, 3, "knock x3"}, {2.5, 3.9, 0, "speech"}, {4.3, 4.9, 1, "clap"},
        {4.95, 6.6, 0, "piano"}, {6.8, 7.9, 2, "knock x2"},
    };
    memcpy(seg, s, sizeof(s));
    return 5;
}

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void run_scene(uint8_t sens) {
    const int len = (int)(8.2 * SR);
    float *b = calloc((size_t)len, sizeof(float));
    segment_t seg[5];
    int nseg = build_scene(b, len, seg);
    int counts[5] = {0}, stray = 0, rejects = 0;
    tank_tap_t d;
    tank_tap_init(&d, sens);
    for (int i = 0; i < len; i++) {
        double v = b[i];
        int16_t s = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        tank_tap_event_t ev = tank_tap_push(&d, s);
        if (ev == TANK_TAP_NONE) continue;
        double t = (double)(i - TANK_TAP_DECIDE_FRAMES * TANK_TAP_FRAME) / SR;
        if (ev == TANK_TAP_REJECT) { rejects++; continue; }
        int hit = -1;
        for (int k = 0; k < nseg; k++) if (t >= seg[k].a && t <= seg[k].z) hit = k;
        if (hit >= 0) counts[hit]++; else stray++;
    }
    for (int k = 0; k < nseg; k++)
        CHECK(counts[k] == seg[k].want, "sens %u %s: %d hits, want %d", sens, seg[k].name, counts[k], seg[k].want);
    CHECK(stray == 0, "sens %u: %d hits outside any segment", sens, stray);
    CHECK(rejects >= 2, "sens %u: speech and piano should be rejected (got %d rejects)", sens, rejects);
    free(b);
}

static void test_silence_and_steady_noise(void) {
    tank_tap_t d;
    tank_tap_init(&d, 2);
    s_seed = 5;
    int hits = 0;
    // 3 s of quiet, then a fan turns on (much louder steady noise) for 5 s.
    for (int i = 0; i < 8 * SR; i++) {
        double amp = i < 3 * SR ? 20 : 900;
        if (tank_tap_push(&d, (int16_t)(noise() * amp)) == TANK_TAP_HIT) hits++;
    }
    CHECK(hits == 0, "steady noise produced %d hits", hits);
    // The detector must still hear a knock over the fan.
    float *b = calloc(SR, sizeof(float));
    for (int i = 0; i < SR; i++) b[i] = (float)(noise() * 900);
    knock_at(b, SR, 0.2, 14000);
    for (int i = 0; i < SR; i++) if (tank_tap_push(&d, (int16_t)b[i]) == TANK_TAP_HIT) hits++;
    CHECK(hits == 1, "knock over fan noise: %d hits, want 1", hits);
    free(b);
}

static void test_sensitivity_clamped(void) {
    tank_tap_t d;
    tank_tap_init(&d, 9);
    CHECK(d.sens == TANK_TAP_SENS_COUNT - 1, "sensitivity not clamped");
    tank_tap_set_sensitivity(&d, 0);
    CHECK(tank_tap_threshold(&d) > 0, "threshold must be positive");
}

int main(void) {
    for (uint8_t s = 0; s < TANK_TAP_SENS_COUNT; s++) run_scene(s);
    test_silence_and_steady_noise();
    test_sensitivity_clamped();
    if (failures) { printf("test_tank_tap: %d failure(s)\n", failures); return 1; }
    printf("test_tank_tap: PASS\n");
    return 0;
}
