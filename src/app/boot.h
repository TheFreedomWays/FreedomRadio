#ifndef FR_BOOT_H
#define FR_BOOT_H

#include "platform/drm.h"

/* 开机动画：CRT 通电 → 扫描铺满 → 雪花（载入台单就藏在这里）→ 亮带变进度 → 字标 + 音量格。
 * 只画屏、不改状态；`load` 由调用方给（app.c 传 act_init），在雪花铺开那一下调一次，
 * 解析 38335 台那几百毫秒正好被"没信号的雪花"盖住，不会出现"点了闪一下"。
 * 时长 1.7 s，任意键不打断（要打断就在 load 之后加，别在这个函数里读输入）。 */
void boot_play(fr_drm *drm, void (*load)(void *ctx), void *ctx);

#endif
