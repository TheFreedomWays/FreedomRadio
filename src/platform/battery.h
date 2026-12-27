#ifndef FR_BATTERY_H
#define FR_BATTERY_H

/* 电量：只读 /sys/class/power_supply/battery/capacity（0..100）。
 * 顶栏只画 5 段刻度、不写百分比；读不到返回 -1，那一格就不画。 */
int fr_bat_percent(void);   /* 0..100；读不到 -1 */

#endif
