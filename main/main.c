// main/main.c — Cyber Fish Tank for the FoloToy AI Passport.
//
// A black-background aquarium meant to be viewed through a beam-splitter prism:
// the frame is drawn mirrored so the reflection reads the right way round. The
// device has no motion sensor, so knocks are recognised from the microphone.
//
// Tasks:
//   render (prio 4)  steps the world, draws the frame in 32-row bands and sends
//                    each band to the panel while the next one is drawn
//   mic    (prio 5)  reads 16 kHz PCM and runs the knock detector
//   button callbacks (esp_timer task) only enqueue events
// LVGL is not started: the tank is drawn by tank_art directly into DMA bands,
// and only LVGL's Montserrat font data is borrowed for text.
#include "bsp_audio.h"
#include "bsp_battery.h"
#include "bsp_button.h"
#include "bsp_display.h"
#include "bsp_i2c.h"
#include "bsp_pins.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "key_guard.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "tank_app.h"
#include "tank_art.h"
#include "tank_sim.h"
#include "tank_tap.h"
#include "tank_text_lvgl.h"

#include <string.h>

static const char *TAG = "tank";

#define BAND_ROWS     32
#define BAND_COUNT    ((TANK_H + BAND_ROWS - 1) / BAND_ROWS)
#define FRAME_MS      33              // ~30 fps target
#define MIC_CHUNK     256             // samples per read (16 ms)
#define BATTERY_MS    10000
#define PET_SAVE_MS   (5 * 60 * 1000) // periodic save of hunger and growth
#define BACKLIGHT_PCT 80
#define NVS_NS        "fishtank"

typedef enum { EV_KEY = 0, EV_KNOCK } event_kind_t;
typedef struct { uint8_t kind, key, long_press; } app_event_t;

static QueueHandle_t s_events;
static volatile bool s_input_ready;
static volatile uint8_t s_mic_sensitivity = 1;
static key_guard_t s_key_guard;

static tank_t s_tank;
static tank_app_t s_app;
static bool s_nvs_ok;

// ------------------------------------------------------------------ keys ----
// Waking from deep sleep by key reboots while that key is held; key_guard drops
// key actions until it is released. This application never sleeps, but keeps
// the guard so the behaviour stays correct if a sleep mode is added later.
#define KEY_GUARD_MAX_US (10LL * 1000 * 1000)

// Runs on the shared esp_timer task: enqueue and return.
static void on_key(bsp_btn_t btn, bsp_btn_ev_t ev, void *user) {
    (void)user;
    if (key_guard_consume(&s_key_guard, ev == BSP_BTN_RELEASE, esp_timer_get_time())) return;
    if (!s_input_ready || !s_events) return;
    static const uint8_t MAP[BSP_BTN_COUNT] = {[BSP_BTN_UP] = TANK_KEY_UP, [BSP_BTN_DOWN] = TANK_KEY_DOWN, [BSP_BTN_OK] = TANK_KEY_OK};
    app_event_t e = {EV_KEY, MAP[btn], ev == BSP_BTN_LONG};
    // Only clicks and long presses are user intent. The driver reports two quick
    // clicks as one DOUBLE event, so pass it on as two clicks.
    if (ev == BSP_BTN_CLICK || ev == BSP_BTN_LONG) (void)xQueueSend(s_events, &e, 0);
    else if (ev == BSP_BTN_DOUBLE) { (void)xQueueSend(s_events, &e, 0); (void)xQueueSend(s_events, &e, 0); }
}

// ------------------------------------------------------------ microphone ----
static void mic_task(void *arg) {
    (void)arg;
    static int16_t pcm[MIC_CHUNK];
    tank_tap_t det;
    tank_tap_init(&det, s_mic_sensitivity);
    esp_err_t e = bsp_audio_set_format(TANK_TAP_SAMPLE_RATE, 16, 1);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "microphone format failed: %s; knocks disabled", esp_err_to_name(e));
        vTaskDelete(NULL);
        return;
    }
    uint32_t hits = 0, rejects = 0;
    for (;;) {
        if (bsp_audio_read(pcm, sizeof(pcm)) != ESP_OK) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }
        if (det.sens != s_mic_sensitivity) tank_tap_set_sensitivity(&det, s_mic_sensitivity);
        for (int i = 0; i < MIC_CHUNK; i++) {
            tank_tap_event_t ev = tank_tap_push(&det, pcm[i]);
            if (ev == TANK_TAP_HIT) {
                hits++;
                app_event_t k = {EV_KNOCK, 0, 0};
                (void)xQueueSend(s_events, &k, 0);
                ESP_LOGI(TAG, "knock #%lu (floor %llu, threshold %llu)", (unsigned long)hits,
                         (unsigned long long)det.floor, (unsigned long long)tank_tap_threshold(&det));
            } else if (ev == TANK_TAP_REJECT) {
                rejects++;
                ESP_LOGD(TAG, "sustained sound ignored (#%lu)", (unsigned long)rejects);
            }
        }
    }
}

// ------------------------------------------------------------ persistence ---
typedef struct { uint8_t version, sensitivity, mirror, listening, decor; } saved_cfg_t;
#define CFG_VERSION 1

static void load_state(tank_settings_t *set, bool *have_set) {
    *have_set = false;
    if (!s_nvs_ok) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    tank_save_t pets;
    size_t len = sizeof(pets);
    if (nvs_get_blob(h, "pets", &pets, &len) == ESP_OK && len == sizeof(pets)) {
        if (tank_import(&s_tank, &pets)) ESP_LOGI(TAG, "restored %u fish", pets.pet_count);
        else ESP_LOGW(TAG, "saved fish not usable; starting a new tank");
    }
    saved_cfg_t cfg;
    len = sizeof(cfg);
    if (nvs_get_blob(h, "cfg", &cfg, &len) == ESP_OK && len == sizeof(cfg) && cfg.version == CFG_VERSION) {
        *set = (tank_settings_t){cfg.sensitivity, cfg.mirror, cfg.listening != 0, cfg.decor != 0};
        *have_set = true;
    }
    nvs_close(h);
}

static void save_blob(const char *key, const void *data, size_t len) {
    if (!s_nvs_ok) return;
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, key, data, len);
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e != ESP_OK) ESP_LOGW(TAG, "saving %s failed: %s", key, esp_err_to_name(e));
}

static void save_pets(void) {
    tank_save_t s;
    tank_export(&s_tank, &s);
    save_blob("pets", &s, sizeof(s));
}

static void save_settings(void) {
    saved_cfg_t c = {CFG_VERSION, s_app.set.sensitivity, s_app.set.mirror, s_app.set.listening, s_app.set.decor};
    save_blob("cfg", &c, sizeof(c));
}

// ---------------------------------------------------------------- display ---
static bool band_is_black(const uint16_t *band, int rows) {
    const uint32_t *w = (const uint32_t *)band;
    for (int i = 0; i < TANK_W * rows / 2; i++) if (w[i]) return false;
    return true;
}

// The panel takes big-endian RGB565. Mirror for the prism at the same time.
static void prepare_band(uint16_t *band, int rows, uint8_t mirror) {
    if (mirror == TANK_MIRROR_LR) {
        for (int y = 0; y < rows; y++) {
            uint16_t *r = band + y * TANK_W;
            for (int a = 0, b = TANK_W - 1; a < b; a++, b--) {
                uint16_t t = r[a];
                r[a] = __builtin_bswap16(r[b]);
                r[b] = __builtin_bswap16(t);
            }
        }
        return;
    }
    for (int i = 0; i < TANK_W * rows; i++) band[i] = __builtin_bswap16(band[i]);
    if (mirror == TANK_MIRROR_UD) {
        for (int a = 0, b = rows - 1; a < b; a++, b--) {
            uint16_t *ra = band + a * TANK_W, *rb = band + b * TANK_W;
            for (int x = 0; x < TANK_W; x++) { uint16_t t = ra[x]; ra[x] = rb[x]; rb[x] = t; }
        }
    }
}

static void render_task(void *arg) {
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)arg;
    uint16_t *buf[2];
    for (int i = 0; i < 2; i++) {
        buf[i] = heap_caps_malloc(TANK_W * BAND_ROWS * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!buf[i]) {
            ESP_LOGE(TAG, "no DMA memory for the display bands (%u bytes free)", (unsigned)heap_caps_get_free_size(MALLOC_CAP_DMA));
            vTaskDelete(NULL);
            return;
        }
    }
    const tank_text_api_t *text = tank_text_lvgl();
    bool prev_black[BAND_COUNT] = {0};
    uint8_t shown_mirror = 0xFF;
    int last_sent = 1;
    int battery = bsp_battery_soc();
    int64_t prev_us = esp_timer_get_time(), battery_us = prev_us, pets_saved_us = prev_us, stats_us = prev_us;
    int64_t render_us_sum = 0, render_us_max = 0;
    int frames = 0, bands_sent = 0;
    bool backlight_on = false;
    TickType_t wake = xTaskGetTickCount();
    ESP_LOGI(TAG, "render task running; free heap %u, largest block %u", (unsigned)esp_get_free_heap_size(),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));

    for (;;) {
        app_event_t e;
        while (xQueueReceive(s_events, &e, 0) == pdTRUE) {
            if (e.kind == EV_KNOCK) tank_app_knock(&s_app, &s_tank);
            else tank_app_key(&s_app, &s_tank, (tank_key_t)e.key, e.long_press);
        }
        int64_t now = esp_timer_get_time();
        float dt = (now - prev_us) / 1e6f;
        prev_us = now;
        if (dt > 0.1f) dt = 0.1f;
        tank_app_events(&s_app, &s_tank, tank_step(&s_tank, dt, 1));
        s_mic_sensitivity = s_app.set.sensitivity;
        s_tank.decor = s_app.set.decor;
        if (now - battery_us > BATTERY_MS * 1000LL) { battery = bsp_battery_soc(); battery_us = now; }

        tank_ui_t ui;
        tank_app_ui(&s_app, &s_tank, dt, battery, &ui);
        tank_art_begin_frame(&s_tank, &ui, text);
        uint8_t mirror = s_app.set.mirror;
        if (mirror != shown_mirror) { memset(prev_black, 0, sizeof(prev_black)); shown_mirror = mirror; }

        int64_t t0 = esp_timer_get_time();
        for (int b = 0; b < BAND_COUNT; b++) {
            int y0 = b * BAND_ROWS, rows = y0 + BAND_ROWS > TANK_H ? TANK_H - y0 : BAND_ROWS;
            uint16_t *band = buf[1 - last_sent];     // the other buffer may still be on the wire
            tank_art_render_band(band, y0, rows);
            bool black = band_is_black(band, rows);
            if (black && prev_black[b]) continue;    // already black on the panel
            prev_black[b] = black;
            prepare_band(band, rows, mirror);
            int py0 = mirror == TANK_MIRROR_UD ? TANK_H - y0 - rows : y0;
            // Queues the DMA transfer; the driver first waits for the previous band.
            esp_err_t err = esp_lcd_panel_draw_bitmap(panel, 0, py0, TANK_W, py0 + rows, band);
            if (err != ESP_OK) ESP_LOGW(TAG, "band %d send failed: %s", b, esp_err_to_name(err));
            last_sent = 1 - last_sent;
            bands_sent++;
        }
        int64_t render_us = esp_timer_get_time() - t0;
        render_us_sum += render_us;
        if (render_us > render_us_max) render_us_max = render_us;
        frames++;
        if (!backlight_on) { bsp_display_backlight(BACKLIGHT_PCT); backlight_on = true; }

        if (s_app.save_pets || now - pets_saved_us > PET_SAVE_MS * 1000LL) {
            s_app.save_pets = false;
            save_pets();
            pets_saved_us = now;
        }
        if (tank_app_take_settings_save(&s_app)) save_settings();

        if (now - stats_us > 10 * 1000000LL) {
            float secs = (now - stats_us) / 1e6f;
            ESP_LOGI(TAG, "%.1f fps, draw+send avg %lld ms max %lld ms, %d bands/frame, %u fish, free heap %u",
                     frames / secs, render_us_sum / frames / 1000, render_us_max / 1000, bands_sent / frames,
                     (unsigned)(s_tank.pet_count + TANK_SCHOOL), (unsigned)esp_get_free_heap_size());
            stats_us = now; frames = 0; bands_sent = 0; render_us_sum = 0; render_us_max = 0;
        }
        // Pace to the frame period; always yield at least one tick so IDLE runs.
        if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS)) == pdFALSE) {
            vTaskDelay(1);
            wake = xTaskGetTickCount();
        }
    }
}

// ------------------------------------------------------------------- main ---
void app_main(void) {
    ESP_LOGI(TAG, "Cyber Fish Tank starting");
    const uint32_t wake_causes = esp_sleep_get_wakeup_causes();
    if (wake_causes & (1u << ESP_SLEEP_WAKEUP_GPIO)) key_guard_arm(&s_key_guard, esp_timer_get_time(), KEY_GUARD_MAX_US);

    bsp_i2c_init();
    if (bsp_display_init() != ESP_OK || !bsp_display_panel()) {
        ESP_LOGE(TAG, "display init failed (MOSI=%d SCLK=%d CS=%d DC=%d BL=%d); cannot continue",
                 BSP_LCD_MOSI, BSP_LCD_SCLK, BSP_LCD_CS, BSP_LCD_DC, BSP_LCD_BL);
        return;
    }
    bsp_display_backlight(0);   // lit after the first frame, so no garbage shows

    if (bsp_battery_init() != ESP_OK) ESP_LOGW(TAG, "fuel gauge not found; battery level hidden");

    esp_err_t e = nvs_flash_init();
    s_nvs_ok = e == ESP_OK;
    // Do not erase on failure: that would hide a partition problem and lose data.
    if (!s_nvs_ok) ESP_LOGE(TAG, "NVS init failed: %s; the tank will not be saved", esp_err_to_name(e));

    tank_art_init();
    tank_init(&s_tank, (uint32_t)esp_timer_get_time() ^ 0xA5F00D);
    tank_settings_t saved;
    bool have_saved;
    load_state(&saved, &have_saved);

    bool mic_ok = bsp_audio_init() == ESP_OK;
    if (!mic_ok) ESP_LOGE(TAG, "audio init failed; knocks disabled, OK still feeds");
    tank_app_init(&s_app, have_saved ? &saved : NULL, mic_ok);
    s_tank.decor = s_app.set.decor;
    s_mic_sensitivity = s_app.set.sensitivity;

    s_events = xQueueCreate(16, sizeof(app_event_t));
    if (!s_events) { ESP_LOGE(TAG, "no memory for the event queue"); return; }
    if (bsp_button_init(on_key, NULL) != ESP_OK) ESP_LOGE(TAG, "buttons unavailable");
    else if (s_key_guard.armed) key_guard_sync_released(&s_key_guard, bsp_button_read_mv() >= BSP_BTN_MV_RELEASED_MIN);

    if (mic_ok && xTaskCreate(mic_task, "tank_mic", 4096, NULL, 5, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the microphone task");
        s_app.mic_available = false;
    }
    if (xTaskCreate(render_task, "tank_render", 6144, bsp_display_panel(), 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the render task");
        return;
    }
    s_input_ready = true;
    ESP_LOGI(TAG, "ready: mic=%d nvs=%d fish=%u", mic_ok, s_nvs_ok, (unsigned)(s_tank.pet_count + TANK_SCHOOL));
}
