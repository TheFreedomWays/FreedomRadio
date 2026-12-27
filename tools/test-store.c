/* store.c 的宿主端极端情况测试（x86 上跑，不需要设备）。
 * 关注：超长链接不写残链接、台名不截、坏 json 不崩、容量上限不越界。 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "data/store.h"

/* store.c 会调 fr_logf 记「跳过超长链接」这类事件；真机上由 platform/paths.c 提供，
 * 宿主端在这里补一个打 stderr 的桩，好让测试单链 store.c + json.c 就能编。 */
void fr_logf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs("[log] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

static int fails;

static void ck(int cond, const char *what)
{
    printf("%s %s\n", cond ? "  ok  " : "  FAIL", what);
    if (!cond)
        fails++;
}

/* 写一份 ["name","url","sub"] 数组的 json；url 由调用者给 */
static void put(FILE *f, int n, const char *name, const char *url, int last)
{
    fprintf(f, "%s{\"name\":\"%s\",\"url\":\"%s\",\"sub\":\"\"}",
            n ? ",\n" : "\n", name, url);
    if (last)
        fprintf(f, "\n");
}

int main(void)
{
    char path[] = "build/store_test.json";
    static char longurl[9000];
    static fr_item arr[FR_FAV_MAX];

    /* 1) 7833 字节链接（真实库最长）+ 两条正常：只应保留 2 条 */
    memset(longurl, 0, sizeof longurl);
    strcpy(longurl, "https://example.invalid/");
    while (strlen(longurl) < 7833)
        strcat(longurl, "a");
    FILE *f = fopen(path, "w");
    put(f, 0, "正常A", "http://a/1", 0);
    put(f, 1, "超长台", longurl, 0);
    put(f, 2, "正常B", "http://b/2", 1);
    fclose(f);
    int n = store_load(path, arr, FR_FAV_MAX);
    ck(n == 2, "超长链接被跳过，剩 2 条");
    ck(n == 2 && !strcmp(arr[0].name, "正常A") && !strcmp(arr[1].name, "正常B"), "跳过的是超长那条");

    /* 2) 边界：1023 字节保留、1024 字节跳过（字段 url[1024]，含结尾 0） */
    static char u1023[1200], u1024[1200];
    memset(u1023, 'u', 1023); u1023[1023] = 0;
    memset(u1024, 'v', 1024); u1024[1024] = 0;
    f = fopen(path, "w");
    put(f, 0, "u1023", u1023, 0);
    put(f, 1, "u1024", u1024, 1);
    fclose(f);
    n = store_load(path, arr, FR_FAV_MAX);
    ck(n == 1 && !strcmp(arr[0].name, "u1023"), "1023 保留 / 1024 跳过");

    /* 3) 台名 142 字节（真实库最长）不截 */
    char nm[200];
    memset(nm, 'N', 142); nm[142] = 0;
    f = fopen(path, "w");
    put(f, 0, nm, "http://c/3", 1);
    fclose(f);
    n = store_load(path, arr, FR_FAV_MAX);
    ck(n == 1 && strlen(arr[0].name) == 142, "142 字节台名不截");

    /* 4) 坏 json：截断 / 空文件 / 只有 [ */
    f = fopen(path, "w");
    fputs("[{\"name\":\"半条\",\"url\":\"http://d/4\"", f);
    fclose(f);
    n = store_load(path, arr, FR_FAV_MAX);
    ck(n >= 0 && n <= 1, "截断 json 不崩（读到几条算几条）");
    f = fopen(path, "w");
    fclose(f);
    ck(store_load(path, arr, FR_FAV_MAX) == 0, "空文件返回 0");
    f = fopen(path, "w");
    fputs("[\n", f);
    fclose(f);
    ck(store_load(path, arr, FR_FAV_MAX) == 0, "只有 [ 返回 0");

    /* 5) 超过容量上限：给 220 条，max=200，不越界 */
    f = fopen(path, "w");
    for (int i = 0; i < 220; i++) {
        char u[64];
        snprintf(u, sizeof u, "http://e/%d", i);
        put(f, i == 0 ? 0 : 1, "台", u, i == 219);
    }
    fclose(f);
    n = store_load(path, arr, FR_FAV_MAX);
    ck(n == FR_FAV_MAX, "220 条只收 FR_FAV_MAX 条");

    /* 6) store_find 语义：找不到 -1、找到下标 */
    static fr_item two[2];
    memset(two, 0, sizeof two);
    strcpy(two[0].url, "http://x");
    strcpy(two[1].url, "http://y");
    ck(store_find(two, 2, "http://y") == 1, "store_find 命中返下标");
    ck(store_find(two, 2, "http://z") == -1, "store_find 未命返 -1");

    /* 7) 存盘再读回：内容一致（含 1023 字节长链接与 142 字节长名） */
    static fr_item one[1];
    memset(one, 0, sizeof one);
    snprintf(one[0].name, sizeof one[0].name, "%s", nm);
    snprintf(one[0].url, sizeof one[0].url, "%s", u1023);
    snprintf(one[0].sub, sizeof one[0].sub, "国家台");
    remove(path);   /* Windows 的 rename 不覆盖同名文件；POSIX 上目标设备无所谓 */
    ck(store_save(path, one, 1) == 0, "store_save 成功");
    n = store_load(path, arr, FR_FAV_MAX);
    ck(n == 1 && !strcmp(arr[0].url, u1023) && strlen(arr[0].name) == 142
       && !strcmp(arr[0].sub, "国家台"), "存盘读回一致");

    remove(path);
    printf(fails ? "\n失败 %d 项\n" : "\n全部通过（%d 项检查）\n", fails ? fails : 12);
    return fails ? 1 : 0;
}
