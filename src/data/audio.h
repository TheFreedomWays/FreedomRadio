#ifndef FR_AUDIO_H
#define FR_AUDIO_H

/* 播放层：运行时 dlopen 邻 App（bilinana/qmunana）自带的 libmpv，一整套 libmpv +
 * libav* 随其分发（0.8.3 在 /data/store/apps/<app>/lib/mpv，旧固件在只读根
 * /usr/share/banana/media/<app>/lib/mpv），因此：
 *   · 不打包 ffmpeg / mpv，不链任何多媒体库（编译期只依赖 libdl）；
 *   · 编解码、HTTP、缓冲、重连全交给 mpv，我们只管状态机。
 * 找不到 libmpv 时不是崩，而是进 FAILED 并给一句「解码器缺失」。 */

typedef enum {
    FR_AU_OFF = 0,      /* 没在播 */
    FR_AU_CONNECTING,   /* 已下发 loadfile，等首帧 */
    FR_AU_PLAYING,
    FR_AU_FAILED
} fr_au_state;

int   au_init(int vol /*0..100*/);
void  au_shutdown(void);

void  au_play(const char *url);      /* 直接起播：开机自动播 / 暂停恢复 / 失败重试 */
void  au_tune(const char *url);      /* 手动换台：调台声与电台排一个队列播（见 audio.c） */
int   au_tune_sel(void);             /* 换台声开关 0=关 / 1=开 */
void  au_tune_sel_set(int sel);      /* 改开关并落 <data>/tune.txt */
void  au_tune_sel_load(void);        /* 启动时读 <data>/tune.txt（au_init 之后调） */
void  au_stop(void);
void  au_set_volume(int vol /*0..100*/);

void  au_tick(void);          /* 主循环每 100 ms 调一次：拉事件与属性 */

fr_au_state au_state(void);
double au_time(void);         /* 已播秒数 */
const char *au_title(void);   /* 流里的 icy-title，可能为空串 */
const char *au_reason(void);  /* 失败原因短语（中文原文，只给日志与兜底用） */

/* 失败原因类别：界面按当前语言取词用（中文原文不跟着语言变，见 ui/i18n.c）。
 * 页面层只认这个枚举，别去比 au_reason() 的字符串。 */
typedef enum {
    FR_RSN_NONE = 0,
    FR_RSN_TIMEOUT,      /* 等首帧超时 */
    FR_RSN_URL,          /* loadfile 直接被拒（地址打不开） */
    FR_RSN_DECODE,       /* 解码错误 */
    FR_RSN_STREAM_END    /* 播到流末尾/被断开 */
} fr_rsn;

int   au_reason_kind(void);
/* 流内真值：起播后由 libmpv 报出，不依赖台单字段。
 * 编码名是解码器名（"aac"/"mp3"，AAC+ 也报 aac），码率单位 kbps。
 * 没读到分别返回空串 / 0 —— 上屏的技术行据此只画分组路径，不编数字。 */
const char *au_codec_name(void);
int   au_stream_kbps(void);
int   au_wait_sec(void);      /* 连接中已等几秒（非连接中恒 0） */
/* 播放中但 mpv 在等缓存（paused-for-cache）。
 * 它比「5 s 没往前走」早得多——CDN 一挂就到，界面据此立刻改「… 缓冲中」，
 * 不必等看门狗确认失败才承认「已经没声」。 */
int   au_buffering(void);

/* 起播等待上限（毫秒）。默认 6 s：实测慢台最慢 4.0 s 起播，6 s 够用、提示也更快。
 * 环境变量 FR_AU_CONNECT_MS 可覆盖（2–60 s，现场排查慢台用），测试工具会打这个值。 */
#include <stdint.h>
int64_t au_connect_ms(void);

#endif
