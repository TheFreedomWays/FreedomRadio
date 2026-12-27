#ifndef FR_APP_H
#define FR_APP_H

/* 整个程序只有这一个入口：打开硬件 → 装载数据 → 主循环 → 干净退出。
 * 退出必须回到主菜单可用的状态（背光复原、DRM 关掉、子进程收干净）。 */

int fr_app_run(void);
int fr_selftest(int with_audio);
/* 把两块屏渲成 PPM（不需要 DRM，用来核对版式与配色） */
int fr_shot(const char *dir);
/* 把开机动画渲成一串 PPM（同一个 frame()，用来在真机字体/主题下核对开机画面） */
int fr_bootshot(const char *dir);
/* 按固定时间轴喂按键，把两块屏的变化帧连续落盘（演示片素材，不需要 DRM） */
int fr_film(const char *dir);
int fr_keys_dump(int seconds);
/* 只看电台表：扫 data/stations 下的 *.json 建树，按显示顺序把每层打出来 */
int fr_stations_dump(void);
/* 无界面连播拉流测试：静音跑 N 台，每台的起播延迟/时长/失败原因落到 audiotest.log */
int fr_audiotest(int n, int secs);
/* 单台复核：打印状态机快照，确认是没连上 / 判超时 / 解码失败 */
int fr_audiotest_url(const char *url, int secs);
/* 按清单（每行一个 url）批量测，用来按 codec 分类验「HLS/AAC+ 能不能播」 */
int fr_audiotest_list(const char *file, int secs);

#endif
