// main/tank_svc.h —— 赛博鱼缸的运行时(esp_tank.c):渲染任务、麦克风敲击检测、存档。
//
// 鱼缸不走 LVGL 绘制:打开时 app_tank.c 暂停 LVGL 的刷屏定时器,渲染任务把画面按
// 条带直接送到屏幕,条带缓冲借用 LVGL 的绘制缓冲;关闭或有提醒浮层时再把屏幕还给 LVGL。
// 所有函数都在 LVGL 任务里调用(app_tank.c 的回调)。
#pragma once

#include "tank_app.h"

#include <stdbool.h>
#include <stddef.h>

// 分配内存(约 14 KB)、读存档、启动渲染任务与敲击检测。dma_buf 是借来的 DMA 缓冲
// (LVGL 的绘制缓冲),对半分成两条条带,在 tank_svc_stop() 之前 LVGL 不能用它。
// 内存不够时返回 false,什么都不留下。
bool tank_svc_start(void *dma_buf, size_t dma_bytes);
// 存档并停止渲染与敲击检测,释放全部内存。等渲染任务退出后才返回。
void tank_svc_stop(void);
// 暂停/继续往屏幕画(提醒浮层期间让给 LVGL)。暂停时等当前这一帧画完才返回。
void tank_svc_pause(bool paused);
// 按键交给渲染任务处理(入队,不阻塞)。
void tank_svc_key(tank_key_t key, tank_press_t press);
