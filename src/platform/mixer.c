#define _GNU_SOURCE
#include "mixer.h"

#include <stdio.h>
#include <stdlib.h>

/* bananad 的音量键与"设置 > 音量"都走这个脚本；它自己处理 rk817（-M 映射）、
 * aw88166 功放（查表）与蓝牙耳机（AVRCP 0..127）三种情况，我们不要重造。 */
#define MX_CMD "/usr/libexec/banana/volume"

static const char *mx_cmd(void)
{
    const char *e = getenv("FR_VOLUME_CMD");
    return (e && *e) ? e : MX_CMD;
}

int mx_get(void)
{
    char buf[320];
    snprintf(buf, sizeof buf, "%s get 2>/dev/null", mx_cmd());
    FILE *f = popen(buf, "r");
    if (!f)
        return -1;
    int v = -1;
    if (fscanf(f, "%d", &v) != 1)
        v = -1;
    pclose(f);
    if (v < 0)
        return -1;
    return v > 100 ? 100 : v;
}

int mx_set(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    char buf[320];
    snprintf(buf, sizeof buf, "%s set %d >/dev/null 2>&1", mx_cmd(), pct);
    if (system(buf) != 0)
        return -1;
    return pct;
}
