// main/esp_tank.c —— 赛博鱼缸运行时,见 tank_svc.h。
//
// 任务:
//   tank_render(优先级 3,低于 LVGL 的 4)推进鱼缸世界,按 32 行一条画帧,
//              一条在 DMA 发送时画下一条;处理按键和敲击事件队列
//   音频任务(esp_audio.c)通过 audio_pcm_tap 把 16 kHz PCM 交给敲击检测
// 内存:ESP32-C3 没有 PSRAM,工具箱开着 Wi-Fi 时只剩三四十 KB、最大连续块约 16 KB。
// 所以约 28 KB 的查找表放在 flash(tank_art_tables.c);两条 DMA 条带直接借用 LVGL
// 已有的 19.2 KB 绘制缓冲(鱼缸打开期间 LVGL 不刷屏,不会用它);打开时只再申请
// 世界状态、每帧的鱼列表和任务栈,一共约 14 KB,最大的一块约 6 KB。
#include "svc.h"
#include "sys.h"
#include "tank_app.h"
#include "tank_art.h"
#include "tank_art_tables.h"
#include "tank_sim.h"
#include "tank_svc.h"
#include "tank_tap.h"
#include "tank_text_lvgl.h"

#include "bsp_display.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#include <stdlib.h>
#include <string.h>

static const char *TAG = "tank";

#define BAND_ROWS_MAX 32
#define BAND_ROWS_MIN 8
#define BAND_COUNT_MAX (TANK_H / BAND_ROWS_MIN)
#define FRAME_MS    33                // 目标约 30 fps
#define BATTERY_MS  10000
#define PET_SAVE_MS (5 * 60 * 1000)   // 定时存一次饥饿与成长
#define NVS_NS      "fishtank"
#define STACK_BYTES 6144
#define TABLES_KEEP_FREE (20 * 1024)   // 把查找表拷进 RAM 后至少还要留给 Wi-Fi/界面的内存

typedef enum { EV_KEY = 0, EV_KNOCK } event_kind_t;
typedef struct { uint8_t kind, key, press; } tank_event_t;

typedef struct {
    tank_t tank;
    tank_app_t app;
    tank_tap_t tap;
} tank_mem_t;

static tank_mem_t *s_m;
static tank_art_tables_t *s_ram_tables;   // 内存够时把查找表从 flash 拷到 RAM,画得更快
static uint16_t *s_band[2];               // LVGL 绘制缓冲的前后两半
static int s_band_rows;
static QueueHandle_t s_events;
static SemaphoreHandle_t s_done;          // 渲染任务退出时给出
static SemaphoreHandle_t s_frame_lock;    // 画一帧期间持有;暂停时拿到它即表示这一帧画完
static TaskHandle_t s_task;
static volatile bool s_quit;
static volatile bool s_paused;
static volatile bool s_redraw;            // 下一帧整屏重发(屏幕被 LVGL 用过)
static volatile uint8_t s_sens = 1;
static volatile bool s_listening;

// ------------------------------------------------------------ 敲击检测 ----
// 在音频任务里执行:只做整数运算,事件入队即返回。
static void on_pcm(const int16_t *pcm, size_t n, void *user)
{
    (void)user;
    tank_tap_t *d = &s_m->tap;
    if (!s_listening) return;
    if (d->sens != s_sens) tank_tap_set_sensitivity(d, s_sens);
    for (size_t i = 0; i < n; i++) {
        const tank_tap_event_t ev = tank_tap_push(d, pcm[i]);
        if (ev == TANK_TAP_HIT) {
            const tank_event_t e = {EV_KNOCK, 0, 0};
            (void)xQueueSend(s_events, &e, 0);
            ESP_LOGI(TAG, "knock (floor %llu, threshold %llu)", (unsigned long long)d->floor,
                     (unsigned long long)tank_tap_threshold(d));
        } else if (ev == TANK_TAP_REJECT) {
            ESP_LOGD(TAG, "sustained sound ignored");
        }
    }
}

// ----------------------------------------------------------------- 存档 ----
typedef struct { uint8_t version, sensitivity, mirror, listening, decor; } saved_cfg_t;
#define CFG_VERSION 1

static void load_state(tank_settings_t *set, bool *have_set)
{
    *have_set = false;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    tank_save_t pets;
    size_t len = sizeof(pets);
    if (nvs_get_blob(h, "pets", &pets, &len) == ESP_OK && len == sizeof(pets)) {
        if (tank_import(&s_m->tank, &pets)) ESP_LOGI(TAG, "restored %u fish", pets.pet_count);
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

static void save_blob(const char *key, const void *data, size_t len)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_blob(h, key, data, len);
        if (e == ESP_OK) e = nvs_commit(h);
        nvs_close(h);
    }
    if (e != ESP_OK) ESP_LOGW(TAG, "saving %s failed: %s", key, esp_err_to_name(e));
}

static void save_pets(void)
{
    tank_save_t s;
    tank_export(&s_m->tank, &s);
    save_blob("pets", &s, sizeof(s));
}

static void save_settings(void)
{
    const tank_settings_t *t = &s_m->app.set;
    const saved_cfg_t c = {CFG_VERSION, t->sensitivity, t->mirror, t->listening, t->decor};
    save_blob("cfg", &c, sizeof(c));
}

// ----------------------------------------------------------------- 送屏 ----
static bool band_is_black(const uint16_t *band, int rows)
{
    const uint32_t *w = (const uint32_t *)band;
    for (int i = 0; i < TANK_W * rows / 2; i++)
        if (w[i]) return false;
    return true;
}

// 屏幕要大端 RGB565;顺便为棱镜做镜像。
static void prepare_band(uint16_t *band, int rows, uint8_t mirror)
{
    if (mirror == TANK_MIRROR_LR) {
        for (int y = 0; y < rows; y++) {
            uint16_t *r = band + y * TANK_W;
            for (int a = 0, b = TANK_W - 1; a < b; a++, b--) {
                const uint16_t t = r[a];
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
            for (int x = 0; x < TANK_W; x++) {
                const uint16_t t = ra[x];
                ra[x] = rb[x];
                rb[x] = t;
            }
        }
    }
}

static uint32_t now_us32(void) { return (uint32_t)esp_timer_get_time(); }

static void render_task(void *arg)
{
    esp_lcd_panel_handle_t panel = (esp_lcd_panel_handle_t)arg;
    tank_t *tank = &s_m->tank;
    tank_app_t *app = &s_m->app;
    const tank_text_api_t *text = tank_text_lvgl();
    const int band_rows = s_band_rows;
    const int band_count = (TANK_H + band_rows - 1) / band_rows;
    bool prev_black[BAND_COUNT_MAX] = {0};
    uint8_t shown_mirror = 0xFF;
    int last_sent = 1;
    int battery = sys_battery_soc();
    int64_t prev_us = esp_timer_get_time(), battery_us = prev_us, pets_saved_us = prev_us, stats_us = prev_us;
    int64_t render_us_sum = 0, render_us_max = 0;
    int frames = 0, bands_sent = 0;
    // 每 5 秒的耗时分解(微秒累计),找出慢在哪一层。
    static tank_art_prof_t prof;
    uint32_t sim_us = 0, begin_us = 0, conv_us = 0, send_us = 0;
    memset(&prof, 0, sizeof(prof));
    tank_art_profile(now_us32, &prof);
    // 让 LVGL 任务先暂停刷屏、发完它最后一条 DMA,再开始画。
    vTaskDelay(pdMS_TO_TICKS(30));
    TickType_t wake = xTaskGetTickCount();
    ESP_LOGI(TAG, "render task running; free heap %u, largest block %u", (unsigned)sys_free_heap(),
             (unsigned)sys_largest_block());

    while (!s_quit) {
        tank_event_t e;
        while (xQueueReceive(s_events, &e, 0) == pdTRUE) {
            if (e.kind == EV_KNOCK) tank_app_knock(app, tank);
            else (void)tank_app_key(app, tank, (tank_key_t)e.key, (tank_press_t)e.press);
        }
        const int64_t now = esp_timer_get_time();
        float dt = (now - prev_us) / 1e6f;
        prev_us = now;
        if (dt > 0.1f) dt = 0.1f;
        uint32_t ts = now_us32();
        tank_app_events(app, tank, tank_step(tank, dt, 1));
        s_sens = app->set.sensitivity;
        s_listening = app->set.listening && app->mic_available;
        tank->decor = app->set.decor;
        if (now - battery_us > BATTERY_MS * 1000LL) {
            battery = sys_battery_soc();
            battery_us = now;
        }

        tank_ui_t ui;
        tank_app_ui(app, tank, dt, battery, &ui);
        sim_us += now_us32() - ts;

        xSemaphoreTake(s_frame_lock, portMAX_DELAY);
        if (!s_paused) {
            ts = now_us32();
            tank_art_begin_frame(tank, &ui, text);
            begin_us += now_us32() - ts;
            const uint8_t mirror = app->set.mirror;
            if (mirror != shown_mirror || s_redraw) {
                memset(prev_black, 0, sizeof(prev_black));
                shown_mirror = mirror;
                s_redraw = false;
            }
            const int64_t t0 = esp_timer_get_time();
            for (int b = 0; b < band_count; b++) {
                const int y0 = b * band_rows, rows = y0 + band_rows > TANK_H ? TANK_H - y0 : band_rows;
                uint16_t *band = s_band[1 - last_sent];   // 另一条可能还在 DMA 发送
                tank_art_render_band(band, y0, rows);
                const bool black = band_is_black(band, rows);
                if (black && prev_black[b]) continue;          // 屏幕上已经是黑的
                prev_black[b] = black;
                ts = now_us32();
                prepare_band(band, rows, mirror);
                conv_us += now_us32() - ts;
                const int py0 = mirror == TANK_MIRROR_UD ? TANK_H - y0 - rows : y0;
                // 只是排队一次 DMA 传输;驱动会先等上一条发完。
                ts = now_us32();
                const esp_err_t err = esp_lcd_panel_draw_bitmap(panel, 0, py0, TANK_W, py0 + rows, band);
                send_us += now_us32() - ts;
                if (err != ESP_OK) ESP_LOGW(TAG, "band %d send failed: %s", b, esp_err_to_name(err));
                last_sent = 1 - last_sent;
                bands_sent++;
            }
            const int64_t render_us = esp_timer_get_time() - t0;
            render_us_sum += render_us;
            if (render_us > render_us_max) render_us_max = render_us;
            frames++;
        }
        xSemaphoreGive(s_frame_lock);

        if (app->save_pets || now - pets_saved_us > PET_SAVE_MS * 1000LL) {
            app->save_pets = false;
            save_pets();
            pets_saved_us = now;
        }
        if (tank_app_take_settings_save(app)) save_settings();

        // 每 5 秒一行,画不出帧(frames=0)时也打印,便于看出是卡住还是暂停。
        if (now - stats_us > 5 * 1000000LL) {
            const int ms = (int)((now - stats_us) / 1000);
            const int fps10 = frames * 10000 / (ms > 0 ? ms : 1);
            ESP_LOGI(TAG, "%d.%d fps (%d frames), draw+send avg %d ms max %d ms, %d bands/frame, paused=%d, %u fish, "
                     "free heap %u", fps10 / 10, fps10 % 10, frames,
                     frames ? (int)(render_us_sum / frames / 1000) : 0, (int)(render_us_max / 1000),
                     frames ? bands_sent / frames : 0, (int)s_paused,
                     (unsigned)(tank->pet_count + TANK_SCHOOL), (unsigned)sys_free_heap());
            if (frames) {
                const int f = frames;
                ESP_LOGI(TAG, "per frame ms: sim %d.%d, setup %d.%d, decor %d.%d, fish %d.%d, effects %d.%d, text %d.%d, "
                         "convert %d.%d, send-wait %d.%d (tables in %s, %d-row bands)",
                         (int)(sim_us / f / 1000), (int)(sim_us / f / 100 % 10),
                         (int)(begin_us / f / 1000), (int)(begin_us / f / 100 % 10),
                         (int)(prof.decor_us / f / 1000), (int)(prof.decor_us / f / 100 % 10),
                         (int)(prof.fish_us / f / 1000), (int)(prof.fish_us / f / 100 % 10),
                         (int)(prof.effects_us / f / 1000), (int)(prof.effects_us / f / 100 % 10),
                         (int)(prof.overlay_us / f / 1000), (int)(prof.overlay_us / f / 100 % 10),
                         (int)(conv_us / f / 1000), (int)(conv_us / f / 100 % 10),
                         (int)(send_us / f / 1000), (int)(send_us / f / 100 % 10),
                         s_ram_tables ? "RAM" : "flash", band_rows);
            }
            memset(&prof, 0, sizeof(prof));
            sim_us = begin_us = conv_us = send_us = 0;
            stats_us = now;
            frames = 0;
            bands_sent = 0;
            render_us_sum = 0;
            render_us_max = 0;
        }
        // 按帧周期等待;至少让出一个 tick,保证 IDLE 能跑。
        if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(FRAME_MS)) == pdFALSE) {
            vTaskDelay(1);
            wake = xTaskGetTickCount();
        }
    }
    // 最后一条 DMA 发完再让 LVGL 接手,也再存一次。
    vTaskDelay(pdMS_TO_TICKS(20));
    save_pets();
    if (s_m->app.settings_dirty) save_settings();
    tank_art_profile(NULL, NULL);
    xSemaphoreGive(s_done);
    vTaskDelete(NULL);
}

// ----------------------------------------------------------------- 接口 ----
static void release_all(void)
{
    free(s_m);
    s_m = NULL;
    s_band[0] = s_band[1] = NULL;
    tank_art_deinit();
    free(s_ram_tables);
    s_ram_tables = NULL;
    if (s_events) vQueueDelete(s_events);
    if (s_done) vSemaphoreDelete(s_done);
    if (s_frame_lock) vSemaphoreDelete(s_frame_lock);
    s_events = NULL;
    s_done = NULL;
    s_frame_lock = NULL;
    s_task = NULL;
}

bool tank_svc_start(void *dma_buf, size_t dma_bytes)
{
    if (s_task) return true;
    esp_lcd_panel_handle_t panel = bsp_display_panel();
    int rows = (int)(dma_bytes / 2 / (TANK_W * sizeof(uint16_t)));
    if (rows > BAND_ROWS_MAX) rows = BAND_ROWS_MAX;
    if (!panel || !dma_buf || rows < BAND_ROWS_MIN) {
        ESP_LOGE(TAG, "no display buffer to borrow (%u bytes)", (unsigned)dma_bytes);
        return false;
    }
    s_band_rows = rows;
    s_band[0] = dma_buf;
    s_band[1] = (uint16_t *)dma_buf + TANK_W * rows;
    s_m = calloc(1, sizeof(*s_m));
    s_events = xQueueCreate(16, sizeof(tank_event_t));
    s_done = xSemaphoreCreateBinary();
    s_frame_lock = xSemaphoreCreateMutex();
    if (!s_m || !s_events || !s_done || !s_frame_lock || !tank_art_init()) {
        ESP_LOGE(TAG, "not enough memory for the tank (free %u, largest block %u)", (unsigned)sys_free_heap(),
                 (unsigned)sys_largest_block());
        release_all();
        return false;
    }

    // 查找表默认从 flash 读;C3 只有 16 KB 缓存,逐像素取纹理会频繁缺页。内存宽裕时
    // (拷完还剩 TABLES_KEEP_FREE 以上,且有一整块放得下)拷一份到 RAM,不够就继续用 flash。
    if (sys_largest_block() >= sizeof(tank_art_tables_t) + 1024 &&
        sys_free_heap() >= sizeof(tank_art_tables_t) + TABLES_KEEP_FREE) {
        s_ram_tables = malloc(sizeof(tank_art_tables_t));
        if (s_ram_tables) {
            memcpy(s_ram_tables, &tank_art_blob.t, sizeof(*s_ram_tables));
            tank_art_set_tables(s_ram_tables);
        }
    }

    tank_init(&s_m->tank, (uint32_t)esp_timer_get_time() ^ 0xA5F00D);
    tank_settings_t saved;
    bool have_saved;
    load_state(&saved, &have_saved);
    const bool mic = audio_available();
    tank_app_init(&s_m->app, have_saved ? &saved : NULL, mic);
    s_m->tank.decor = s_m->app.set.decor;
    s_sens = s_m->app.set.sensitivity;
    s_listening = s_m->app.set.listening && mic;
    tank_tap_init(&s_m->tap, s_sens);

    if (mic && !audio_pcm_tap_start(on_pcm, NULL)) {
        ESP_LOGW(TAG, "microphone unavailable; OK still feeds");
        s_m->app.mic_available = false;
        s_listening = false;
    }

    s_quit = false;
    s_paused = false;
    s_redraw = true;
    if (xTaskCreate(render_task, "tank_render", STACK_BYTES, panel, 3, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "cannot start the render task");
        audio_pcm_tap_stop();
        release_all();
        return false;
    }
    ESP_LOGI(TAG, "open: mic=%d fish=%u bands=%d rows, tables in %s, free heap %u, largest block %u", mic,
             (unsigned)(s_m->tank.pet_count + TANK_SCHOOL), rows, s_ram_tables ? "RAM" : "flash",
             (unsigned)sys_free_heap(),
             (unsigned)sys_largest_block());
    return true;
}

void tank_svc_stop(void)
{
    if (!s_task) return;
    audio_pcm_tap_stop();
    s_paused = false;
    s_quit = true;
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(2000)) != pdTRUE) {
        // 不该发生:任务没退出就不能释放它在用的内存,宁可泄漏。
        ESP_LOGE(TAG, "render task did not stop; leaking its memory");
        s_task = NULL;
        return;
    }
    release_all();
    ESP_LOGI(TAG, "closed; free heap %u", (unsigned)sys_free_heap());
}

void tank_svc_pause(bool paused)
{
    if (!s_task) return;
    if (paused) {
        s_paused = true;
        // 等正在画的这一帧发完
        if (xSemaphoreTake(s_frame_lock, pdMS_TO_TICKS(500)) == pdTRUE) xSemaphoreGive(s_frame_lock);
        vTaskDelay(pdMS_TO_TICKS(10));   // 最后一条 DMA
    } else {
        // LVGL 刚用完这块缓冲,它最后一条 DMA 可能还在发;等它发完再往里画。
        vTaskDelay(pdMS_TO_TICKS(20));
        s_redraw = true;
        s_paused = false;
    }
}

void tank_svc_key(tank_key_t key, tank_press_t press)
{
    if (!s_events) return;
    const tank_event_t e = {EV_KEY, (uint8_t)key, (uint8_t)press};
    (void)xQueueSend(s_events, &e, 0);
}
