#define _GNU_SOURCE
#include "wifi.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* 信号每秒最多变几 dBm，缓存 4 s 就够跟手，又不用每帧开文件 */
#define CACHE_MS 4000

/* 采样平滑：最近 5 次原始读数取中位数（4 s 一次 → 20 s 窗口）。
 * 为什么要平滑：
 * 2.4G 室内 RSSI 抖动 σ≈4 dB，而档位间距只有 10–12 dB，瞬时值直接分档
 * 会在阈值附近每 4 s 翻一次——按现状逻辑模拟 20 分钟，-56 dBm 要跳 143 次。
 * 中位数对孤立尖峰和持续抖动都有效，阶跃（走近/走远）约 2 个采样 = 8 s 跟到位。
 * 别改成均值：均值会被一个 -90 的深衰落拖低两三档，中位数不会。 */
#define SAMP_N 5

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* /proc/net/wireless 前两行是表头，之后每行一个接口：
 *   wlan0: 0000   70.  -40.  -256        0      0      0      0      2        0
 * 用 sscanf 取 接口名 / status / quality / level。level 可能是 -256（无效值）。 */
static int read_dbm(void)
{
    FILE *f = fopen("/proc/net/wireless", "r");
    if (!f)
        return 0;
    char line[512];
    int out = 0;
    for (int i = 0; i < 2 && fgets(line, sizeof line, f); i++)
        ;   /* 表头 */
    while (fgets(line, sizeof line, f)) {
        char ifn[32] = "";
        unsigned st = 0;
        float qual = 0, level = 0;
        if (sscanf(line, " %31[^:]: %x %f %f", ifn, &st, &qual, &level) != 4)
            continue;
        if (level < 0 && level > -200) {
            out = (int)level;
            break;
        }
    }
    fclose(f);
    return out;
}

static int read_up(void)
{
    FILE *f = fopen("/sys/class/net/wlan0/operstate", "r");
    if (!f)
        return 0;
    char buf[16] = "";
    int ok = fgets(buf, sizeof buf, f) != NULL;
    fclose(f);
    return ok && buf[0] == 'u' ? 1 : 0;   /* "up" */
}

static struct {
    int dbm, up;
    int raw[SAMP_N];      /* 最近几次原始 dBm，环形 */
    int n, idx;
    int64_t at;
} C;

/* 小数组插入排序取中位（n ≤ 5，不值得上 qsort） */
static int median_raw(int n)
{
    int t[SAMP_N];
    for (int i = 0; i < n; i++)
        t[i] = C.raw[i];
    for (int i = 1; i < n; i++) {
        int x = t[i], j = i - 1;
        while (j >= 0 && t[j] > x) {
            t[j + 1] = t[j];
            j--;
        }
        t[j + 1] = x;
    }
    return n & 1 ? t[n / 2] : (t[n / 2 - 1] + t[n / 2]) / 2;
}

int fr_wifi_dbm(void)
{
    int64_t now = mono_ms();
    if (C.at && now - C.at < CACHE_MS)
        return C.dbm;
    C.at = now;
    C.up = read_up();
    if (!C.up) {                      /* 断开就清窗口：重连后头几次采样才是真值 */
        C.n = 0;
        C.idx = 0;
        C.dbm = 0;
        return 0;
    }
    int raw = read_dbm();
    if (raw < 0) {                    /* 只收有效样本（-200..-1）；0 = 读不到 */
        C.raw[C.idx] = raw;
        C.idx = (C.idx + 1) % SAMP_N;
        if (C.n < SAMP_N)
            C.n++;
    }
    C.dbm = C.n ? median_raw(C.n) : raw;
    return C.dbm;
}

int fr_wifi_up(void)
{
    (void)fr_wifi_dbm();
    return C.up;
}
