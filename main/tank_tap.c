// main/tank_tap.c — see tank_tap.h. Mirrors the browser preview's detector.
#include "tank_tap.h"

#define RISE          8u    // onset must exceed the previous two frames by 9 dB
#define PEAK_MIN      500   // and contain a sample above ~-36 dBFS
#define FLOOR_MIN     60u
#define FLOOR_INIT    400u
#define ATTACK_FRAMES 3     // onset energy = max of the first frames
#define CHECK_FROM    8     // decay window: frames 8..16 after onset (32-64 ms)
#define DECAY_RATIO   6u    // tail must be 7.8 dB below the onset
#define REFRACT       25    // 100 ms before listening again

// Threshold above the noise floor per sensitivity: 18 / 14 / 11 dB.
static const uint8_t SENS_K[TANK_TAP_SENS_COUNT] = {60, 25, 12};

void tank_tap_init(tank_tap_t *d, uint8_t sens) {
    *d = (tank_tap_t){0};
    d->floor = FLOOR_INIT;
    tank_tap_set_sensitivity(d, sens);
}

void tank_tap_set_sensitivity(tank_tap_t *d, uint8_t sens) {
    d->sens = sens < TANK_TAP_SENS_COUNT ? sens : TANK_TAP_SENS_COUNT - 1;
}

uint64_t tank_tap_threshold(const tank_tap_t *d) {
    return d->floor * SENS_K[d->sens];
}

static void adapt(tank_tap_t *d, uint64_t e, unsigned up_shift) {
    if (e < d->floor) d->floor -= (d->floor - e) >> 3;
    else d->floor += (e - d->floor) >> up_shift;
    if (d->floor < FLOOR_MIN) d->floor = FLOOR_MIN;
}

static tank_tap_event_t frame(tank_tap_t *d, uint64_t e, int32_t pk) {
    tank_tap_event_t ev = TANK_TAP_NONE;
    if (d->state == 0) {
        uint64_t prev = d->h1 > d->h2 ? d->h1 : d->h2;
        if (prev < FLOOR_MIN) prev = FLOOR_MIN;
        if (e > tank_tap_threshold(d) && e > RISE * prev && pk > PEAK_MIN) {
            d->state = 1; d->count = 0; d->peak = e; d->tail = 0;
        } else {
            adapt(d, e, 8);
        }
    } else if (d->state == 1) {
        d->count++;
        if (d->count < ATTACK_FRAMES && e > d->peak) d->peak = e;
        if (d->count >= CHECK_FROM && e > d->tail) d->tail = e;
        if (d->count >= TANK_TAP_DECIDE_FRAMES) {
            ev = d->tail * DECAY_RATIO < d->peak ? TANK_TAP_HIT : TANK_TAP_REJECT;
            d->state = 2; d->count = 0;
        }
    } else {
        d->count++;
        if (d->count >= REFRACT) {
            // Re-arm once the room is quiet again; a slow upward floor update
            // keeps a permanent new noise (a fan) from locking the detector.
            adapt(d, e, 9);
            if (e * 2 < tank_tap_threshold(d)) d->state = 0;
        }
    }
    d->h2 = d->h1; d->h1 = e;
    return ev;
}

tank_tap_event_t tank_tap_push(tank_tap_t *d, int16_t sample) {
    // One-pole DC blocker: y = x - x1 + 0.995 * y1 (0.995 = 32604 / 32768).
    int32_t x = sample;
    int32_t y_q8 = ((x - d->x1) << 8) + (int32_t)(((int64_t)d->y1_q8 * 32604) >> 15);
    d->x1 = x; d->y1_q8 = y_q8;
    int32_t y = y_q8 >> 8;
    d->acc += (uint64_t)((int64_t)y * y);
    int32_t a = y < 0 ? -y : y;
    if (a > d->pk) d->pk = a;
    if (++d->n < TANK_TAP_FRAME) return TANK_TAP_NONE;
    tank_tap_event_t ev = frame(d, d->acc / TANK_TAP_FRAME, d->pk);
    d->n = 0; d->acc = 0; d->pk = 0;
    return ev;
}
