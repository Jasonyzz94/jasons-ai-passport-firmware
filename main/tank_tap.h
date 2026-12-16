// main/tank_tap.h — knock ("tap") detector for the microphone.
//
// The device has no motion sensor, so a knock on the desk or the case is
// recognised from sound alone: a short, sharp burst whose energy rises by more
// than ~9 dB within one 4 ms frame, clears the tracked noise floor by a
// sensitivity-dependent margin, and has decayed by more than ~7.8 dB 32–64 ms
// later. Speech and music also rise quickly but keep sounding, so the decay
// test rejects them. Pure C (no ESP-IDF), integer only; covered by host tests.
#pragma once

#include <stdint.h>

#define TANK_TAP_SAMPLE_RATE 16000
#define TANK_TAP_FRAME       64      // samples per analysis frame (4 ms)
#define TANK_TAP_SENS_COUNT  3       // low / medium / high
// The decision for a sound is made this many frames after its onset (64 ms).
#define TANK_TAP_DECIDE_FRAMES 16

typedef enum {
    TANK_TAP_NONE = 0,
    TANK_TAP_HIT,       // short transient: treat as a knock
    TANK_TAP_REJECT,    // sharp onset but sustained (speech, music): ignored
} tank_tap_event_t;

typedef struct {
    int32_t x1;          // previous input sample
    int32_t y1_q8;       // previous DC-blocked output, Q8
    uint64_t acc;        // energy accumulator of the current frame
    int n;               // samples in the current frame
    uint64_t floor;      // tracked background energy (per-sample mean square)
    uint64_t h1, h2;     // energy of the previous two frames
    uint64_t peak;       // onset energy (max over the attack frames)
    uint64_t tail;       // max energy inside the decay window
    int32_t pk;          // peak |sample| of the current frame
    uint8_t state;       // 0 idle, 1 deciding, 2 refractory
    uint8_t sens;        // 0..TANK_TAP_SENS_COUNT-1
    uint16_t count;      // frames since the state was entered
} tank_tap_t;

void tank_tap_init(tank_tap_t *d, uint8_t sens);
void tank_tap_set_sensitivity(tank_tap_t *d, uint8_t sens);

// Feed one 16 kHz mono sample; returns an event at most once per sound.
tank_tap_event_t tank_tap_push(tank_tap_t *d, int16_t sample);

// Current trigger threshold (mean-square energy), for diagnostics.
uint64_t tank_tap_threshold(const tank_tap_t *d);
