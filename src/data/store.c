/*
 * store —— 收藏 / 最近 / 界面状态的落盘。两套格式，别混：
 *
 *   favorites.json、recent.json —— `[{name,sub,url}, …]`，有序，先出现的在前。
 *     读盘是**宽松的**：超长条目整条跳过（铁律 10：截断出来是一条点不开的残链接，
 *     比不收更坏），所以进收藏时先由调用方判长度，这里只负责跳过与计数。
 *     写盘走临时文件再 rename，掉电不会留半份 JSON —— 但 rename 之后没 sync，
 *     作用是「不会读到写了一半的文件」，不是「一定还在」。
 *
 *   state.txt —— `key=value` 一行一条（vol / theme / lang / tab …）。
 *     未知 key 直接忽略：老版本多写的字段、新版本删掉的字段都不该让 app 起不来，
 *     所以这里**没有版本号、也不升级**，读不懂的一律当默认值。
 */
#define _GNU_SOURCE
#include "store.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "json.h"
#include "platform/paths.h"

/* ---------- 收藏 / 最近（JSON 数组） ---------- */

int store_load(const char *path, fr_item *arr, int max)
{
    char *buf = NULL;
    size_t len = 0;
    if (fr_js_load(path, &buf, &len) != 0)
        return 0;

    fr_js j;
    fr_js_begin(&j, buf, len);
    int n = 0;
    while (j.p < j.end && n < max) {
        fr_js_ws(&j);
        int ch = fr_js_ch(&j);
        if (ch == '[' || ch == ',') {
            j.p++;
            continue;
        }
        if (ch == ']' || ch < 0)
            break;
        if (ch != '{') {
            fr_js_skip(&j);
            continue;
        }
        j.p++;

        const char *k;
        int kn;
        fr_item it;
        memset(&it, 0, sizeof it);
        int too_long = 0;
        while (fr_js_next_key(&j, &k, &kn)) {
            const char *v;
            int vn;
            if (fr_js_str(&j, &v, &vn) != 0) {
                fr_js_skip(&j);
                continue;
            }
            /* 超长一律不截断：截了就是一条点不开的残链接，宁可不收（上限见 store.h） */
            if (vn >= (int)sizeof it.url) {
                too_long = 1;
                continue;
            }
            char tmp[1024];
            if (vn >= (int)sizeof tmp)
                vn = (int)sizeof tmp - 1;
            fr_js_unescape(v, vn, tmp);
            if (kn == 4 && !strncmp(k, "name", 4))
                snprintf(it.name, sizeof it.name, "%s", tmp);
            else if (kn == 3 && !strncmp(k, "url", 3))
                snprintf(it.url, sizeof it.url, "%s", tmp);
            else if (kn == 3 && !strncmp(k, "sub", 3))
                snprintf(it.sub, sizeof it.sub, "%s", tmp);
        }
        if (too_long) {
            fr_logf("store: 跳过一条超长链接（>%d 字节）的收藏/最近记录", (int)sizeof it.url - 1);
            continue;
        }
        if (it.url[0])
            arr[n++] = it;
    }
    free(buf);
    return n;
}

static void put_escaped(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '"' || ch == '\\')
            fprintf(f, "\\%c", ch);
        else if (ch == '\n')
            fputs("\\n", f);
        else if (ch < 0x20)
            fprintf(f, "\\u%04X", ch);
        else
            fputc(ch, f);
    }
    fputc('"', f);
}

int store_save(const char *path, const fr_item *arr, int n)
{
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        fr_logf("store: 写 %s 失败", tmp);
        return -1;
    }
    fputs("[\n", f);
    for (int i = 0; i < n; i++) {
        fputs("  {\"name\":", f);
        put_escaped(f, arr[i].name);
        fputs(",\"url\":", f);
        put_escaped(f, arr[i].url);
        fputs(",\"sub\":", f);
        put_escaped(f, arr[i].sub);
        fputs(i + 1 < n ? "},\n" : "}\n", f);
    }
    fputs("]\n", f);
    fclose(f);
    if (rename(tmp, path) != 0) {
        fr_logf("store: rename %s 失败", tmp);
        unlink(tmp);
        return -1;
    }
    return 0;
}

int store_find(const fr_item *arr, int n, const char *url)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(arr[i].url, url))
            return i;
    return -1;
}

int store_remove(fr_item *arr, int n, const char *url)
{
    int i = store_find(arr, n, url);
    if (i < 0)
        return n;
    memmove(&arr[i], &arr[i + 1], (size_t)(n - i - 1) * sizeof *arr);
    return n - 1;
}

/* ---------- state.txt ---------- */

int store_state_load(const char *path, fr_saved *s)
{
    memset(s, 0, sizeof *s);
    s->vol = 60;
    s->tab = 1;
    s->auto_off_sec = 120;   /* 新机默认：无操作 2 分钟息屏（档位 0 / 60 / 120 / 300） */
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[8320];                 /* last_url 最长 8191，行缓冲要跟得上 */
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq)
            continue;
        *eq = 0;
        char *v = eq + 1;
        char *nl = strchr(v, '\n');
        if (nl)
            *nl = 0;
        if (!strcmp(line, "vol")) s->vol = atoi(v);
        else if (!strcmp(line, "tab")) s->tab = atoi(v);
        else if (!strcmp(line, "timer_min")) s->timer_min = atoi(v);
        else if (!strcmp(line, "auto_off_sec")) s->auto_off_sec = atoi(v);
        else if (!strcmp(line, "screen_off")) s->screen_off = atoi(v);
        else if (!strcmp(line, "last_name")) snprintf(s->last_name, sizeof s->last_name, "%s", v);
        else if (!strcmp(line, "last_url")) snprintf(s->last_url, sizeof s->last_url, "%s", v);
    }
    fclose(f);
    if (s->vol < 0 || s->vol > 100)   /* 0..100 感知百分比，与系统音量同源 */
        s->vol = 60;
    if (s->tab < 0 || s->tab > 2)
        s->tab = 1;
    return 0;
}

int store_state_save(const char *path, const fr_saved *s)
{
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return -1;
    fprintf(f, "vol=%d\ntab=%d\ntimer_min=%d\nauto_off_sec=%d\nscreen_off=%d\n",
            s->vol, s->tab, s->timer_min, s->auto_off_sec, s->screen_off);
    fprintf(f, "last_name=%s\nlast_url=%s\n", s->last_name, s->last_url);
    fclose(f);
    if (rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}
