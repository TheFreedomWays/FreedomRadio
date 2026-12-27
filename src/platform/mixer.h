#ifndef FR_MIXER_H
#define FR_MIXER_H

/* 系统音量（0..100，感知曲线）。
 *
 * 为什么不自己调 mpv 音量：bananad 已经接管硬件音量键（114/115），它调的就是系统混音，
 * 而且会弹系统 OSD。app 再各调一份就是双重衰减，同一个键改两处，永远调不准。
 * 这里直接走系统自带脚本 `/usr/libexec/banana/volume`——音量键、设置里的音量、我们，
 * 三处用的是同一个口径：0..100，50% 约 -17 dB（ALSA mapped volume，不是线性步进）。
 *
 * 读不到（脚本不存在/没权限）一律返回 -1，调用方退回旧的自管音量，不崩。 */

int mx_get(void);            /* 0..100；-1 = 读不到 */
int mx_set(int pct);         /* 0..100；返回生效值，-1 = 设置失败 */

#endif
