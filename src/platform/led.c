/*
 * led —— 机身常亮指示灯的开关（green:power、red:status、amber:charging 这类）。
 *
 * 存在的理由只有一个：晚上躺着听，那两个常亮灯会照得整间屋子发绿。
 * 所以 app 起来就把可控的状态灯压到 0，退出前按进 app 时读到的原值还回去
 * （saved=-1 表示「没读到原值」，这种情况按 0 处理，不去猜）。
 *
 * **活动灯一律不碰**（is_activity：mmc / rtw / phy 开头）：它们本身就是"有读写才闪"，
 * 压成 0 会让人以为 SD 卡挂了、WiFi 断了，反而制造假故障。别为了"全黑"把它们加回来。
 *
 * 与背光同一套性格：全 sysfs，失败只记日志。没有可关的灯、或写不进去，都照常跑完。
 */
#define _GNU_SOURCE
#include "led.h"
#include "paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LED_ROOT "/sys/class/leds"

static int sysfs_read_int(const char *dir, const char *name, int *out)
{
    char path[FR_LED_PATH + 32];
    char buf[32];
    snprintf(path, sizeof path, "%s/%s", dir, name);

    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';
    char *end;
    long v = strtol(buf, &end, 10);
    if (end == buf)
        return -1;
    *out = (int)v;
    return 0;
}

static int sysfs_write_int(const char *dir, const char *name, int value)
{
    char path[FR_LED_PATH + 32];
    char buf[16];
    snprintf(path, sizeof path, "%s/%s", dir, name);

    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int n = snprintf(buf, sizeof buf, "%d\n", value);
    ssize_t w = write(fd, buf, (size_t)n);
    close(fd);
    return (w == n) ? 0 : -1;
}

/* 活动指示灯不归我们管：`mmc0::`（读写 SD 会闪）、`rtw88-*`（WiFi 吞吐会闪）
 * 本来就是"有动作才亮"，睡眠时自然不闪；把它们压成 0 反而让人以为卡/WiFi 停了。
 * 实测本机 /sys/class/leds 有 5 个：amber:charging、green:power、mmc0::、red:status、
 * rtw88-mmc2:0001:1 —— 前三个里前两个是常亮状态灯（128/255），夜里刺眼的就是那两个。 */
static bool is_activity(const char *name)
{
    return strncmp(name, "mmc", 3) == 0 || strncmp(name, "rtw", 3) == 0 ||
           strncmp(name, "phy", 3) == 0;
}

int fr_leds_init(fr_leds *l)
{
    memset(l, 0, sizeof *l);

    DIR *d = opendir(LED_ROOT);
    if (!d) {
        fr_logf("led: %s: %s", LED_ROOT, strerror(errno));
        return 0;
    }

    struct dirent *de;
    while ((de = readdir(d)) && l->count < FR_LED_MAX) {
        if (de->d_name[0] == '.')
            continue;
        if (is_activity(de->d_name))
            continue;

        fr_led *p = &l->item[l->count];
        snprintf(p->path, sizeof p->path, "%s/%s", LED_ROOT, de->d_name);

        int max = 0;
        if (sysfs_read_int(p->path, "max_brightness", &max) != 0 || max <= 0) {
            fr_logf("led: %s 不可控（无 max_brightness）", p->path);
            continue;
        }
        int cur = -1;
        sysfs_read_int(p->path, "brightness", &cur);
        p->saved = -1;
        p->usable = true;
        l->count++;
        fr_logf("led: %s max=%d cur=%d", p->path, max, cur);
    }
    closedir(d);

    if (l->count == 0)
        fr_logf("led: 没有可关的指示灯");
    return l->count;
}

void fr_leds_off(fr_leds *l)
{
    if (!l || l->off || l->count == 0)
        return;

    int ok = 0;
    for (int i = 0; i < l->count; i++) {
        fr_led *p = &l->item[i];
        if (!p->usable)
            continue;
        int cur = 0;
        if (sysfs_read_int(p->path, "brightness", &cur) == 0)
            p->saved = cur;
        if (sysfs_write_int(p->path, "brightness", 0) == 0)
            ok++;
    }
    if (ok > 0) {
        l->off = true;
        fr_logf("led: 熄灯 %d 个", ok);
    } else
        fr_logf("led: 熄灯失败");
}

void fr_leds_on(fr_leds *l)
{
    if (!l || !l->off)
        return;

    for (int i = 0; i < l->count; i++) {
        fr_led *p = &l->item[i];
        if (!p->usable)
            continue;
        /* 原值本来就是 0 的（比如 red:status）恢复成 0，不猜别的亮度 */
        int target = (p->saved > 0) ? p->saved : 0;
        sysfs_write_int(p->path, "brightness", target);
    }
    l->off = false;
    fr_logf("led: 指示灯恢复");
}

void fr_leds_guard(fr_leds *l)
{
    if (!l || !l->off)
        return;
    for (int i = 0; i < l->count; i++) {
        fr_led *p = &l->item[i];
        if (!p->usable)
            continue;
        int cur = 0;
        if (sysfs_read_int(p->path, "brightness", &cur) == 0 && cur != 0)
            sysfs_write_int(p->path, "brightness", 0);
    }
}
