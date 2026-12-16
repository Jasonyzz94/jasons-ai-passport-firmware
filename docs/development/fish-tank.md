<p align="right">
  <strong>English</strong> · <a href="fish-tank.zh_CN.md">简体中文</a>
</p>

# Cyber Fish Tank (toolbox app)

## Goal

A pocket-toolbox app (launcher entry "Cyber Fish Tank" in the Chinese UI) that turns the AI Passport into a desktop "cyber fish tank" viewed through a
beam-splitter prism: glowing fish on a pure black background, fed by knocking on
the desk or the case. The device has no motion sensor, so knocks are recognised
from the microphone. Fully offline.

## Screen and art

- Pure black background; black is transparent through the prism. Only fish,
  food, bubbles and (optionally) glowing plants and coral are drawn.
- The frame is mirrored for the prism. Default: left-right, as confirmed for the
  user's build; up-down and off are selectable.
- Six pet species (clownfish, blue tang, betta, ryukin goldfish, angelfish,
  lantern fish with a pulsing lure) and a school of seven neon tetras.
- Fish are drawn procedurally every frame with anti-aliasing: body wave while
  swimming, foreshortening turn instead of a flat flip, translucent fins with
  rays and bright rims, depth (far fish smaller and dimmer), a soft glow, a light
  sweep along the body.
- A knock sends a shockwave ring from the surface; the fish flinch, then chase
  the flakes. Eating opens the mouth and floats a heart; hungry fish turn grey,
  slow down and show "…".
- Status line (fish count, microphone, sensitivity, battery) appears for four
  seconds after a key press so it does not float in the prism permanently.

## Controls

| Key | Click | Long press (0.5 s) | Double press |
| --- | --- | --- | --- |
| OK | Feed | Microphone on/off | Feed twice |
| UP | Knock sensitivity low/mid/high | Back to the launcher (shell) | Sensitivity two steps |
| DOWN | Per-fish status panel | Mirror: left-right / up-down / off | Plants and coral on/off |

Long UP is the toolbox-wide "back" gesture, so the mirror moved to long DOWN and
the plants to a double DOWN compared with the standalone firmware.

## Knock detection

16 kHz mono, DC-blocked, 4 ms frames. An onset must rise 9 dB above the previous
two frames and 18 / 14 / 11 dB above the tracked noise floor (low / mid / high).
It counts as a knock only if the energy 32–64 ms later has dropped by more than
7.8 dB; speech and music keep sounding and are ignored. 100 ms refractory, then
the detector waits for quiet. Thresholds come from synthetic signals and must be
tuned on hardware.

## World rules

- Hunger rises from 0 to 100 in an hour of power-on time; it does not advance
  while the device is off. Fish never die.
- Five flakes eaten make a juvenile, fourteen an adult. A well-fed adult has a
  baby after ten minutes of good feeding, up to eight pets.
- Pets (species, stage, growth, hunger, name) and settings are saved in NVS
  namespace `fishtank`: on growth or birth, two seconds after a setting changes,
  and every five minutes. An invalid record starts a new tank. NVS is never
  erased automatically.

## Implementation

- `main/app_tank.c` is the launcher app. On open it pauses LVGL's display
  refresh timer and hands the panel to the tank; while a shell alert (for
  example a finished pomodoro) is showing it gives the panel back to LVGL; on
  close it resumes LVGL and invalidates the whole screen. The app keeps the
  screen awake while it is in front.
- `main/esp_tank.c` is the runtime: a render task at priority 3 (below LVGL's
  4), the key/knock event queue and NVS saving. The ESP32-C3 has no
  PSRAM and, with Wi-Fi up, the toolbox has only 35–50 KB free with a largest
  block around 16 KB. So the ~28 KB renderer tables are generated on the host
  (`tools/gen_tank_tables.c`) into flash (`main/tank_art_tables.c`; the host
  test fails if that file is stale), and the two DMA bands are the two halves of
  LVGL's existing 19.2 KB draw buffer (20 rows each), which LVGL does not use
  while the tank is open. Opening allocates only about 14 KB (world state,
  per-frame fish list, task stack; largest piece about 6 KB), freed on close;
  if even that fails the app shows a message instead.
- Knocks come from `audio_pcm_tap_start()` in `main/esp_audio.c`, which hands
  the audio task's 16 kHz PCM to the detector; the tank does not open the
  microphone itself.
- `main/tank_tap.c` knock detector, `main/tank_sim.c` world, `main/tank_art.c`
  renderer, `main/tank_app.c` controls and messages: pure C with host tests in
  `tests/test_tank_*.c`.
- The renderer draws RGB565 bands into two DMA buffers; one band is drawn
  while the previous one is transferred. Bands that stay black are not resent.
  Only LVGL's Montserrat 10/12 glyph data is used for the tank's text.
- The serial log reports fps, draw time, bands per frame and free heap every ten
  seconds, and every recognised knock with the noise floor and threshold.

## Acceptance checks on the device

1. Opening the fish tank from the launcher shows the fish on black; long UP returns
   to the launcher and it redraws fully.
2. Through the prism the fish and text read the right way round.
3. Knocking on the desk next to the device feeds; talking and music do not.
4. All six key actions behave as in the table; settings survive a reboot.
5. Fish growth and hunger survive a reboot.
6. Logged frame rate stays around 25–30 fps without watchdog resets, and the
   free heap after closing matches the value before opening.
7. A pomodoro alert while the tank is open shows normally and the tank resumes
   after it is dismissed.

## Status

- Ported from the standalone firmware on `claude/zen-babbage-f5z28n`; host tests
  pass. The firmware build is checked by CI.
- Not yet run on hardware: frame rate, knock thresholds, prism orientation and
  LCD black level through the prism are unverified.
