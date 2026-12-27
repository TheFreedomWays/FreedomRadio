/* 电量：只读系统自己的节点，口径与 launcher 一致。
 *   /sys/class/power_supply/battery/capacity → 0..100
 * capacity 30 s 才动一格，这里按 CACHE_MS 缓存，省掉每秒一次 open/read。
 * 读不到返回 -1：顶栏那一格就不画，不编数字。 */
#define _GNU_SOURCE
#include "battery.h"

#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define BAT_DIR "/sys/class/power_supply/battery"
#define CACHE_MS 20000

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int read_int(const char *path, int *out)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    int v = 0;
    int ok = fscanf(f, "%d", &v) == 1;
    fclose(f);
    if (!ok)
        return -1;
    *out = v;
    return 0;
}

static struct {
    int pct;      /* 0..100，-1 = 读不到 */
    int64_t at;   /* 上次刷新时刻（单调时钟 ms） */
} C = { -1, 0 };

static void refresh(void)
{
    int64_t now = mono_ms();
    if (C.at && now - C.at < CACHE_MS)
        return;
    C.at = now;

    int pct = -1;
    if (read_int(BAT_DIR "/capacity", &pct) == 0 && pct >= 0 && pct <= 100)
        C.pct = pct;
    else
        C.pct = -1;
}

int fr_bat_percent(void)
{
    refresh();
    return C.pct;
}
