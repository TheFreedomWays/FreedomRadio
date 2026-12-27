#ifndef FR_LED_H
#define FR_LED_H

#include <stdbool.h>

/* 指示灯（/sys/class/leds）：电源灯 green:power、充电灯 amber:charging、red:status 这类
 * 常亮状态灯，睡觉时最碍眼。和背光是两套独立节点——背光管面板，这里管机身灯。
 * 口径：**息屏且有声播放时才灭**，其余情况（不播 / 暂停 / 连接中 / 失败）保持亮
 * （不播/暂停/流断时息屏灯是亮的，见 actions.c led_want_off）。本层只管开关，不判场景。
 *
 * 单位约定与 backlight.c 一致：路径长度用固定数组，不 malloc。 */

#define FR_LED_MAX 8
#define FR_LED_PATH 96

typedef struct {
    char path[FR_LED_PATH];
    int saved;          /* 熄掉之前读到的 brightness，-1 = 没记到 */
    bool usable;
} fr_led;

typedef struct {
    fr_led item[FR_LED_MAX];
    int count;          /* 可控的灯有几个；0 = 没有可关的灯 */
    bool off;           /* 当前是不是被我们熄掉的 */
} fr_leds;

int  fr_leds_init(fr_leds *l);          /* 扫 /sys/class/leds，跳过活动指示灯 */
void fr_leds_off(fr_leds *l);           /* 记原值 → 写 0 */
void fr_leds_on(fr_leds *l);            /* 恢复原值 */
void fr_leds_guard(fr_leds *l);         /* 熄着的时候谁把它写回非 0，再压回 0 */

#endif
