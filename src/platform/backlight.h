#ifndef FR_BACKLIGHT_H
#define FR_BACKLIGHT_H

#include <stdbool.h>

/* RG DS 两块屏各有一条背光：/sys/class/backlight/backlight0、backlight1。
 * 真正的"息屏"是关背光（brightness=0），不是往屏上画黑帧。
 * 关之前记住原亮度，唤醒时恢复；息屏期间被 bananad 的 dim/blank 改回来就重申。 */

#define FR_BL_MAX 4
#define FR_BL_PATH 128

typedef struct {
    char path[FR_BL_PATH]; /* /sys/class/backlight/backlightN */
    int  max;              /* max_brightness */
    int  saved;            /* 息屏前的 brightness */
    bool usable;
} fr_bl_panel;

typedef struct {
    fr_bl_panel panel[FR_BL_MAX];
    int  count;
    bool blanked;
} fr_backlight;

/* 枚举背光设备；返回可用面板数（0 表示这台机器没有可写背光） */
int  fr_backlight_init(fr_backlight *bl);

/* 记下当前亮度并把两路背光关掉（真黑屏） */
void fr_backlight_blank(fr_backlight *bl);

/* 恢复息屏前的亮度 */
void fr_backlight_unblank(fr_backlight *bl);

/* 息屏期间调用：如果亮度被别人改回来了，重新压到 0 */
void fr_backlight_guard(fr_backlight *bl);

#endif
