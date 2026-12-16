// main/app_tank.c —— 赛博鱼缸:黑底发光的鱼,配分光棱镜看(默认左右镜像),敲桌子喂食。
//
// 画面由 esp_tank.c 的渲染任务直接送屏,这里只负责把屏幕在 LVGL 与鱼缸之间交接:
// 打开时暂停 LVGL 刷屏,提醒浮层出现时让回给 LVGL,关闭时恢复并整屏重画。
// 按键:OK 喂食 / 长按 OK 开关麦克风;▲ 敲击灵敏度;▼ 每条鱼的状态;
// 长按 ▼ 镜像方式;双击 ▼ 水草珊瑚;长按 ▲ 返回(shell 处理)。
#include "apps.h"
#include "icons.h"
#include "tank_svc.h"
#include "ui.h"

#define C_TANK 0x22D3EE

static bool s_running;   // 渲染任务在跑
static bool s_yielded;   // 屏幕暂时还给了 LVGL(提醒浮层)
static lv_obj_t *s_err;

// 把屏幕在 LVGL 和鱼缸之间交接。只暂停刷屏定时器不够:LVGL 9 里任何一次失效
// (状态栏时钟、后台服务改标签)都会发 REFR_REQUEST 把定时器重新唤醒,LVGL 就会和
// 鱼缸同时往同一块缓冲画、同时用 SPI 总线(真机上 14 秒后 spi_bus_lock 断言重启)。
// 所以还要关掉失效登记;交还时整屏失效一次,补上期间漏掉的改动。
static bool s_lvgl_off;

static void lvgl_refresh(bool on)
{
    lv_display_t *disp = lv_display_get_default();
    if (!disp || on == !s_lvgl_off) return;
    lv_timer_t *refr = lv_display_get_refr_timer(disp);
    if (on) {
        lv_display_enable_invalidation(disp, true);
        s_lvgl_off = false;
        if (refr) lv_timer_resume(refr);
        lv_obj_invalidate(lv_screen_active());   // 鱼缸画过的地方整屏重画
    } else {
        lv_display_enable_invalidation(disp, false);
        s_lvgl_off = true;
        if (refr) lv_timer_pause(refr);
    }
}

static void create(lv_obj_t *root)
{
    s_yielded = false;
    s_err = NULL;
    lv_obj_set_style_bg_color(root, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    // 鱼缸期间 LVGL 不刷屏,它的绘制缓冲借给鱼缸当两条 DMA 条带,省下 30 KB。
    lv_display_t *disp = lv_display_get_default();
    lv_draw_buf_t *buf = disp ? lv_display_get_buf_active(disp) : NULL;
    s_running = buf && tank_svc_start(buf->data, buf->data_size);
    if (!s_running) {
        s_err = ui_label_w(root, &ui_font_14, C_TEXT2, UI_W, LV_TEXT_ALIGN_CENTER,
                           "内存不够,鱼缸没能打开。\n关掉蓝牙遥控后再试。");
        lv_obj_align(s_err, LV_ALIGN_CENTER, 0, 0);
        shell_hints("长▲:返回");
        return;
    }
    shell_hints("OK:喂食|▲:灵敏度|▼:状态|长▲:返回");
    lvgl_refresh(false);
}

static void destroy(void)
{
    if (s_running) {
        tank_svc_stop();
        if (!s_yielded) lvgl_refresh(true);
    }
    s_running = false;
    s_yielded = false;
    s_err = NULL;
}

static bool key(sys_key_t k, sys_key_ev_t ev)
{
    if (!s_running) return false;
    tank_press_t press;
    switch (ev) {
    case SYS_EV_CLICK: press = TANK_PRESS_CLICK; break;
    case SYS_EV_DOUBLE: press = TANK_PRESS_DOUBLE; break;
    case SYS_EV_LONG: press = TANK_PRESS_LONG; break;
    default: return true;   // 按下/松开不单独处理
    }
    if (k == SYS_KEY_UP && press == TANK_PRESS_LONG) return false;   // 交给 shell 返回启动器
    tank_svc_key(k == SYS_KEY_UP ? TANK_KEY_UP : k == SYS_KEY_DOWN ? TANK_KEY_DOWN : TANK_KEY_OK, press);
    return true;
}

static void tick(int64_t now)
{
    (void)now;
    if (!s_running) return;
    const bool alert = shell_alert_active();
    if (alert && !s_yielded) {
        tank_svc_pause(true);
        lvgl_refresh(true);
        s_yielded = true;
    } else if (!alert && s_yielded) {
        lvgl_refresh(false);
        tank_svc_pause(false);
        s_yielded = false;
    }
}

const app_t APP_TANK = {
    .name = "赛博鱼缸",
    .desc = "敲敲桌子喂鱼,配棱镜看",
    .icon = &IC_FISH,
    .color = C_TANK,
    .create = create,
    .destroy = destroy,
    .key = key,
    .tick = tick,
    .flags = APP_FLAG_KEEP_AWAKE,
};
