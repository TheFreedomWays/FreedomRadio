#define _GNU_SOURCE
#include "paths.h"

#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define APP_DEFAULT "/data/store/apps/freedom-radio"

static char g_app[512];
static char g_data[512];
static FILE *g_log;

static void ensure_dir(const char *p)
{
    if (mkdir(p, 0755) != 0 && errno != EEXIST)
        fprintf(stderr, "freedom-radio: mkdir %s: %s\n", p, strerror(errno));
}

const char *fr_app_dir(void)
{
    if (!g_app[0]) {
        const char *env = getenv("FREEDOM_RADIO_HOME");
        snprintf(g_app, sizeof g_app, "%s", (env && *env) ? env : APP_DEFAULT);
    }
    return g_app;
}

const char *fr_data_dir(void)
{
    if (!g_data[0]) {
        snprintf(g_data, sizeof g_data, "%s/data", fr_app_dir());
        ensure_dir(g_data);
    }
    return g_data;
}

int fr_log_open(void)
{
    if (g_log)
        return 0;
    char path[600];
    snprintf(path, sizeof path, "%s/freedom-radio.log", fr_app_dir());
    g_log = fopen(path, "a");
    if (!g_log) {
        fprintf(stderr, "freedom-radio: open %s: %s\n", path, strerror(errno));
        return -1;
    }
    return 0;
}

void fr_logf(const char *fmt, ...)
{
    char line[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);

    /* 只写日志文件。launch.sh 已经把 stderr 重定向到同一个文件，
     * 再往 stderr 打一份就会变成"每行两遍"。 */
    if (fr_log_open() == 0) {
        fprintf(g_log, "%s\n", line);
        fflush(g_log);
    } else {
        fprintf(stderr, "%s\n", line);
    }
}
