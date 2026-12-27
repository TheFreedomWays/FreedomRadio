#ifndef FR_POWER_H
#define FR_POWER_H

/* 软关机（只给「定时关机」用）。
 *
 * 口径：**只走系统自己的关机命令**，不做 `reboot(RB_POWER_OFF)` 裸 syscall 兜底——
 * 裸 syscall 是不 sync / 不 umount 的硬掉电，`/data` 是 exFAT，有脏盘风险，
 * 要的是「软关机」（有序关机），不是把电掐掉。
 *
 * 顺序：
 *   sync ×2 → `/sbin/shutdown -h now`（→ /bin、/usr/sbin、/usr/bin 同名四个位置）
 *           → 失败才退 `/sbin/poweroff`（→ /bin、/usr/sbin、/usr/bin）
 * 为什么 shutdown 优先：它让 init 走完整关机序列（停服务 → sync → umount → 停机），
 * poweroff 只是让 init 直接跳到停机，顺序粗一档。
 *
 * 命令 8 s 内不返回**算成功**（关机命令常把活交给 init 后自己挂着），
 * 否则会在关机过程中重复触发第二个入口。
 * 返回 -1 = 所有入口都没成（调用方必须提示「关机失败」，不能当作已关）。 */
int fr_power_off(void);

#endif
