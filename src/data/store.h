#ifndef FR_STORE_H
#define FR_STORE_H

/* 收藏 / 最近按「人能看的长度」存：链接超过 1024 字节的不往这里塞（实测最长 7833，
 * 是 laut.fm 那类把参数全拼进路径的垃圾地址），界面会提示。上次播放的链接要完整存，
 * 否则下次启动重连是断的 —— 所以 last_url 单独给到 8 KB。 */

#define FR_FAV_MAX    200
#define FR_RECENT_MAX 20

/* 收藏 / 最近的一条。
 * name / url 的宽度按真实库实测取：台名最长 142 字节（>96 的有 79 台）、
 * 链接 p99 = 247、最长 7833（>1024 的只有 12 台）。这里给 160 / 1024，
 * 台名一个不截；超 1024 的 12 条链接不写残链接，收藏/记录时直接跳过并记日志。 */
typedef struct {
    char name[160];
    char url[1024];
    char sub[48];
} fr_item;

int  store_load(const char *path, fr_item *arr, int max);
int  store_save(const char *path, const fr_item *arr, int n);

int  store_find(const fr_item *arr, int n, const char *url);   /* 下标或 -1 */
int  store_remove(fr_item *arr, int n, const char *url);       /* 返回新条数 */

typedef struct {
    int  vol;            /* 0..100 感知百分比，0 也有效 */
    int  tab;            /* 0 电台 / 1 收藏 / 2 最近 */
    int  timer_min;      /* 0 = 关 */
    int  auto_off_sec;   /* 0 = 常亮 */
    int  screen_off;     /* 退出前是否处于息屏 */
    char last_name[96];
    char last_url[8192];
} fr_saved;

int  store_state_load(const char *path, fr_saved *s);
int  store_state_save(const char *path, const fr_saved *s);

#endif
