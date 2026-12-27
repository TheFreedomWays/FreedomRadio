/*
 * backlight —— 双屏背光，走 /sys/class/backlight/<dev>/brightness。
 *
 * 息屏的口径是**真关背光**（两路都写 0），不是往屏上画一张黑帧：黑帧还亮着，
 * 光会从面板缝隙里漏出来，合盖前最明显。唤醒时把每路原来的 brightness 写回去
 * （blank 前先读一遍存进 saved；读不到就按 max 恢复）。
 *
 * 面板是启动时扫目录找的，不写死 backlight0/1 —— 本机是 backlight0/1 两路，
 * 换机型（比如 RG DS Plus）数量与命名都靠这个扫描兜住。
 *
 * 全是 sysfs，失败只打日志不返回错误：① 一个可写面板都没有 → 记「降级为黑帧」，
 * 上层照旧画黑帧顶一下；② 写 0 全失败 → blanked 保持 false，下次进入息屏还会再试。
 * 谁都不许在这里抛致命错误，息屏关不上不该让 app 退出。
 */
#define _GNU_SOURCE
#include "backlight.h"
#include "paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BL_ROOT "/sys/class/backlight"

static int sysfs_read_int(const char *dir, const char *name, int *out)
{
    char path[FR_BL_PATH + 32];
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
    char path[FR_BL_PATH + 32];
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

int fr_backlight_init(fr_backlight *bl)
{
    memset(bl, 0, sizeof *bl);

    DIR *d = opendir(BL_ROOT);
    if (!d) {
        fr_logf("backlight: %s: %s", BL_ROOT, strerror(errno));
        return 0;
    }

    struct dirent *de;
    while ((de = readdir(d)) && bl->count < FR_BL_MAX) {
        if (strncmp(de->d_name, "backlight", 9) != 0)
            continue;

        fr_bl_panel *p = &bl->panel[bl->count];
        snprintf(p->path, sizeof p->path, "%s/%s", BL_ROOT, de->d_name);

        if (sysfs_read_int(p->path, "max_brightness", &p->max) != 0 || p->max <= 0) {
            fr_logf("backlight: %s unusable (no max_brightness)", p->path);
            continue;
        }
        p->usable = true;
        p->saved = -1;
        bl->count++;
        fr_logf("backlight: %s max=%d", p->path, p->max);
    }
    closedir(d);

    if (bl->count == 0)
        fr_logf("backlight: no writable backlight — 息屏降级为黑帧");
    return bl->count;
}

void fr_backlight_blank(fr_backlight *bl)
{
    if (bl->blanked)
        return;

    int ok = 0;
    for (int i = 0; i < bl->count; i++) {
        fr_bl_panel *p = &bl->panel[i];
        if (!p->usable)
            continue;

        int cur = 0;
        if (sysfs_read_int(p->path, "brightness", &cur) == 0)
            p->saved = cur;
        if (sysfs_write_int(p->path, "brightness", 0) == 0)
            ok++;
    }

    if (ok > 0) {
        bl->blanked = true;
        fr_logf("backlight: blanked %d panel(s)", ok);
    } else {
        fr_logf("backlight: blank failed, 息屏降级为黑帧");
    }
}

void fr_backlight_unblank(fr_backlight *bl)
{
    if (!bl->blanked)
        return;

    for (int i = 0; i < bl->count; i++) {
        fr_bl_panel *p = &bl->panel[i];
        if (!p->usable)
            continue;
        /* 没记到原值就回到 60%，总比全黑好 */
        int target = (p->saved > 0) ? p->saved : (p->max * 3) / 5;
        sysfs_write_int(p->path, "brightness", target);
    }
    bl->blanked = false;
    fr_logf("backlight: unblanked");
}

void fr_backlight_guard(fr_backlight *bl)
{
    if (!bl->blanked)
        return;

    for (int i = 0; i < bl->count; i++) {
        fr_bl_panel *p = &bl->panel[i];
        if (!p->usable)
            continue;
        int cur = 0;
        if (sysfs_read_int(p->path, "brightness", &cur) == 0 && cur != 0)
            sysfs_write_int(p->path, "brightness", 0);
    }
}
