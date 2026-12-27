/* 本机（Windows）跑台单解析：不走真机也能验层级 / 排序 / 容错
 * 用法: uc_host.exe <目录>     目录里放 *.json
 * 只链 usercat.c + json.c，fr_logf 在这里补一个打 stderr 的桩。 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "data/usercat.h"
#include "platform/paths.h"

void fr_logf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        printf("usage: uc_host <dir> [quiet]\n");
        return 2;
    }
    fr_usercat u;
    clock_t t0 = clock();
    int ok = uc_load(argv[1], &u);
    double ms = (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC;
    printf("load=%d files=%d items=%d nodes=%d skipped=%d toolong=%d capped=%d time=%.0fms\n",
           ok, u.files, u.nitem, u.nnode, u.skipped, u.toolong, u.capped, ms);

    int maxu = 0, maxn = 0, over = 0;
    for (int i = 0; i < u.nitem; i++) {
        int ul = (int)strlen(u.item[i].url);
        int nl = (int)strlen(u.item[i].name);
        if (ul > maxu) maxu = ul;
        if (nl > maxn) maxn = nl;
        if (ul > 384) over++;
    }
    printf("max_url=%d max_name=%d urls_over_384=%d groups_max_kids=", maxu, maxn, over);
    int mk = 0;
    for (int i = 0; i < u.nnode; i++) {
        int nc = 0;
        for (int c = u.node[i].first_child; c >= 0; c = u.node[c].next_sib) nc++;
        if (nc > mk) mk = nc;
    }
    printf("%d\n", mk);
    if (argc < 3)
        uc_dump(&u);
    uc_free(&u);
    return 0;
}
