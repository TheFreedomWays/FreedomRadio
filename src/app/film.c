#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "actions.h"
#include "pages.h"
#include "state.h"
#include "ui/canvas.h"
#include "ui/i18n.h"
#include "ui/text.h"
#include "ui/theme.h"
#include "platform/paths.h"

/* 演示片渲染：不需要 DRM，也不需要真按键。
 *
 * 为什么要有这个模式：设备没有 /dev/fb，抓不到整屏；`--shot` 只能出静态页，
 * 拿它拼出来的「演示」就是幻灯片。这里按一条固定的时间轴反复喂 act_key()，
 * 每 66 ms 把两块屏按真代码渲一遍，变化的那一块才落盘（RLE），
 * 所以出来的是连续的、和真机逐帧一致的画面，逐帧解出来再压成视频。
 *
 * 帧文件格式（tools/mkfilm.py 的读法）：
 *   "FRFILM1\n"
 *   每帧: "F <ms> <role> <w> <h>\n" + RLE（每段 1 字节 n-1 + 3 字节 RGB，n ≤ 256）
 *
 * 只做「不会写坏真机」的动作：不进按键测试台、不息屏、不关机。
 * 收藏/最近会改动内存里的记录，退出时故意不 act_save()，落盘仍是原来的。 */

#define STEP_MS  66
#define DUR_MS   29600
#define REPEAT_DELAY 450     /* 和 app.c 的 key_repeat 一致：按住 450 ms 后每 90 ms 一次 */
#define REPEAT_GAP    90

typedef struct {
    int    ms;
    fr_key k;
    int    down;
} ev;

/* 时间轴。按住上下不放时由 expand() 按真机的连发节奏补事件，
 * 列表就会连续滚行 —— 短视频里「活的」就是这一段。 */
static const ev EVS[] = {
    {  800, LK_DOWN, 1 },    { 2500, LK_DOWN, 0 },     /* 根层快速滚一屏 */
    { 2900, LK_UP, 1 },      { 4400, LK_UP, 0 },       /* 再滚回来 */
    { 4800, LK_A, 1 },       { 4860, LK_A, 0 },        /* 根层 → 中国 */
    { 6000, LK_A, 1 },       { 6060, LK_A, 0 },        /* 中国 → 国家台 */
    { 7200, LK_DOWN, 1 },    { 7280, LK_DOWN, 0 },     /* 光标 → CNR-1 中国之声 */
    { 8100, LK_A, 1 },       { 8160, LK_A, 0 },        /* 播 CNR-1 */
    { 9400, LK_DOWN, 1 },    {10200, LK_DOWN, 0 },     /* 连发滚到 CNR-4 */
    {10600, LK_A, 1 },       {10660, LK_A, 0 },        /* 播 CNR-4 古典音乐广播 */
    {12100, LK_SELECT, 1 },  {13000, LK_SELECT, 0 },   /* 长按 SELECT 收藏 */
    {13700, LK_RIGHT, 1 },   {13780, LK_RIGHT, 0 },    /* 收藏 tab */
    {15000, LK_RIGHT, 1 },   {15080, LK_RIGHT, 0 },    /* 最近 tab */
    {16300, LK_LEFT, 1 },    {16380, LK_LEFT, 0 },
    {17000, LK_LEFT, 1 },    {17080, LK_LEFT, 0 },
    {17800, LK_R, 1 },       {17880, LK_R, 0 },        /* 下一台 */
    {19100, LK_START, 1 },   {19180, LK_START, 0 },    /* 开菜单 */
    {20100, LK_DOWN, 1 },    {20180, LK_DOWN, 0 },
    {20500, LK_DOWN, 1 },    {20580, LK_DOWN, 0 },
    {20900, LK_DOWN, 1 },    {20980, LK_DOWN, 0 },
    {21300, LK_DOWN, 1 },    {21380, LK_DOWN, 0 },     /* 光标到「主题」 */
    {21900, LK_RIGHT, 1 },   {21980, LK_RIGHT, 0 },    /* 夜视 */
    {23300, LK_RIGHT, 1 },   {23380, LK_RIGHT, 0 },    /* 深海 */
    {24700, LK_RIGHT, 1 },   {24780, LK_RIGHT, 0 },    /* 石墨 */
    {26100, LK_LEFT, 1 },    {26180, LK_LEFT, 0 },
    {26500, LK_LEFT, 1 },    {26580, LK_LEFT, 0 },
    {26900, LK_LEFT, 1 },    {26980, LK_LEFT, 0 },     /* 回苔原 */
    {27700, LK_B, 1 },       {27780, LK_B, 0 },        /* 关菜单 */
};

#define EV_N (int)(sizeof EVS / sizeof EVS[0])
#define EV_MAX 512

/* 把「按住不放」展开成真机的连发序列（首延 450 ms、之后每 90 ms 一次） */
static int expand(ev *out, int cap)
{
    int n = 0;
    for (int i = 0; i < EV_N && n < cap; i++) {
        out[n++] = EVS[i];
        if (EVS[i].down != 1)
            continue;
        int j = i + 1;
        while (j < EV_N && !(EVS[j].k == EVS[i].k && EVS[j].down == 0))
            j++;
        if (j >= EV_N)
            continue;
        for (int t = EVS[i].ms + REPEAT_DELAY; t < EVS[j].ms && n < cap; t += REPEAT_GAP) {
            out[n].ms = t;
            out[n].k = EVS[i].k;
            out[n].down = 1;
            n++;
        }
    }
    return n;
}

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* 这一层的第一个组（没有就 -1） */
static int first_group(const fr_usercat *u, int node)
{
    int nn = uc_entry_n(u, node);
    for (int k = 0; k < nn; k++) {
        int isg = 0;
        int e = uc_entry(u, node, k, &isg);
        if (e >= 0 && isg)
            return e;
    }
    return -1;
}

/* 路径串「中国/国家台」→「中国 · 国家台」，上屏 meta 用 */
static void path_sub(const fr_usercat *u, int item, char *out, int cap)
{
    char tmp[256];
    int n = uc_path_of(u, item, tmp, sizeof tmp);
    if (n < 0 || n >= (int)sizeof tmp) { out[0] = 0; return; }
    int w = 0;
    for (int i = 0; i < n && w < cap - 4; i++) {
        if (tmp[i] == '/') {
            out[w++] = ' '; out[w++] = 0xC2; out[w++] = 0xB7; out[w++] = ' ';
        } else {
            out[w++] = tmp[i];
        }
    }
    out[w] = 0;
}

/* 一行一行地压：像素风界面大片同色，一段平均几百像素，一屏几 KB */
static void put_rle(FILE *f, const fr_canvas *c)
{
    size_t cap = (size_t)c->w * c->h * 4 + 16;
    unsigned char *buf = malloc(cap);
    if (!buf)
        return;
    size_t n = 0;
    for (int y = 0; y < c->h; y++) {
        int x = 0;
        while (x < c->w) {
            uint32_t p = c->px[y * c->stride + x];
            int run = 1;
            while (x + run < c->w && run < 256 && c->px[y * c->stride + x + run] == p)
                run++;
            buf[n++] = (unsigned char)(run - 1);
            buf[n++] = (unsigned char)(p >> 16);
            buf[n++] = (unsigned char)(p >> 8);
            buf[n++] = (unsigned char)p;
            x += run;
        }
    }
    fwrite(buf, 1, n, f);
    free(buf);
}

/* boot.c 里的：按时刻渲染一帧开机画面（和真机动画共用同一个 frame()） */
void boot_render(fr_canvas *c, int t, int top);

/* 开机动画也按帧落盘（BOOT_MS 覆盖「CRT 通电 → 张开 → 掉落 → 打字标」全段） */
#define BOOT_MS 3600

int fr_film(const char *dir)
{
    fr_log_open();
    const char *home = fr_data_dir();
    i18n_load(home);
    i18n_set(FR_LANG_ZH);      /* 演示片统一中文，不跟机器上的 lang.txt 走 */

    char font_rel[512];
    snprintf(font_rel, sizeof font_rel, "%s/assets/fonts/main.ttf", fr_app_dir());
    const char *fonts[3] = { FONT_PATH_SYS, FONT_PATH_SYS2, font_rel };
    tx_init_paths(fonts, 3);

    static fr_state s;
    act_init(&s);
    /* act_init 会沿用上次的 tab/光标，演示要固定从「电台 · 根层 · 第一行」开始 */
    s.tab = FR_TAB_LIST;
    s.cur[V_LIST] = 0;
    s.cur[V_FAV] = 0;
    s.cur[V_RECENT] = 0;
    s.scr[V_LIST] = s.scr[V_FAV] = s.scr[V_RECENT] = 0;
    s.my_node = UC_ROOT;
    s.my_depth = 0;
    s.demo = true;          /* 状态词按「正在播」画；标题留空 → 上屏画 — */
    s.demo_title[0] = 0;
    s.dirty_top = s.dirty_bottom = true;

    /* 上屏一开始就得是完整的「正在听这一台」：从台单里取根层 → 第一组 → 第一组 → 第一台，
     * 分组路径与序号都按真数据填，不编。否则 act_init 只恢复了台名，上屏会缺分组和 1 / N。 */
    {
        int g1 = first_group(&s.uc, UC_ROOT);
        int g2 = (g1 >= 0) ? first_group(&s.uc, g1) : -1;
        int node = (g2 >= 0) ? g2 : g1;
        if (node >= 0) {
            int nn = uc_entry_n(&s.uc, node), cnt = 0, first = -1;
            for (int k = 0; k < nn; k++) {
                int isg = 0;
                int e = uc_entry(&s.uc, node, k, &isg);
                if (e >= 0 && !isg) {
                    cnt++;
                    if (first < 0)
                        first = e;
                }
            }
            if (first >= 0) {
                const fr_uc_item *it = uc_item(&s.uc, first);
                snprintf(s.now_name, sizeof s.now_name, "%s", it->name);
                snprintf(s.now_url, sizeof s.now_url, "%s", it->url);
                path_sub(&s.uc, first, s.now_sub, sizeof s.now_sub);
                s.now_pos = 1;
                s.now_cnt = cnt;
            }
        }
    }

    int sw = FR_BASE_W, sh = FR_BASE_H;
    const char *ew = getenv("FR_SCREEN_W"), *eh = getenv("FR_SCREEN_H");
    if (ew && atoi(ew) > 0) sw = atoi(ew);
    if (eh && atoi(eh) > 0) sh = atoi(eh);
    printf("film: %dx%d step=%dms dur=%dms\n", sw, sh, STEP_MS, DUR_MS);

    fr_canvas top, bot;
    cv_init(&top, sw, sh);
    cv_init(&bot, sw, sh);

    /* FR_FILM_BOOT=1：只出开机动画（0..BOOT_MS，每 33 ms 一帧，两块屏都写）。
     * 演示片的开头直接用它，省得另画一套假片头。 */
    if (getenv("FR_FILM_BOOT")) {
        char bpath[512];
        snprintf(bpath, sizeof bpath, "%s/boot.frf", dir);
        FILE *bf = fopen(bpath, "wb");
        if (!bf) {
            printf("film: 写不开 %s\n", bpath);
            return 1;
        }
        fputs("FRFILM1\n", bf);
        theme_palette(1);              /* 开机段固定苔原，和演示主体一致 */
        int nb = 0;
        for (int t = 0; t < BOOT_MS; t += 33) {   /* 33 ms：开机段按 30 fps 出，别用主体那档 */
            theme_init(sw, sh);
            boot_render(&top, t, 1);
            fprintf(bf, "F %d 0 %d %d\n", t, sw, sh);
            put_rle(bf, &top);
            theme_init(sw, sh);
            boot_render(&bot, t - 120 < 0 ? 0 : t - 120, 0);
            fprintf(bf, "F %d 1 %d %d\n", t, sw, sh);
            put_rle(bf, &bot);
            nb += 2;
        }
        fclose(bf);
        printf("bootfilm done: %d frames / %s\n", nb, bpath);
        return 0;
    }

    char path[512];
    snprintf(path, sizeof path, "%s/film.frf", dir);
    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("film: 写不开 %s\n", path);
        return 1;
    }
    fputs("FRFILM1\n", f);

    int64_t t0 = mono_ms();
    ev seq[EV_MAX];
    int nseq = expand(seq, EV_MAX);
    int ei = 0;
    int step = 0;
    int nframes = 0;
    long bytes = 0;

    for (;;) {
        int64_t el = mono_ms() - t0;
        if (el >= DUR_MS)
            break;

        while (ei < nseq && seq[ei].ms <= (int)el) {
            act_key(&s, seq[ei].k, seq[ei].down);
            ei++;
        }
        act_tick(&s);

        /* 跑马灯：这一帧真有长字在滚，就把那块屏接着标脏 */
        if (pages_need_anim(FR_ROLE_TOP))
            s.dirty_top = true;
        if (pages_need_anim(FR_ROLE_BOTTOM))
            s.dirty_bottom = true;

        for (int role = FR_ROLE_TOP; role <= FR_ROLE_BOTTOM; role++) {
            int need = (role == FR_ROLE_TOP) ? s.dirty_top : s.dirty_bottom;
            if (!need)
                continue;
            theme_init(sw, sh);
            pages_render(&s, role, role == FR_ROLE_TOP ? &top : &bot);
            long before = ftell(f);
            fprintf(f, "F %lld %d %d %d\n", (long long)el, role, sw, sh);
            put_rle(f, role == FR_ROLE_TOP ? &top : &bot);
            bytes += ftell(f) - before;
            nframes++;
        }
        s.dirty_top = s.dirty_bottom = false;

        /* 对齐到下一个 66 ms 网格；渲得太慢就跳过网格往前追，不补帧 */
        step++;
        int64_t target = t0 + (int64_t)step * STEP_MS;
        int64_t now = mono_ms();
        if (target > now)
            usleep((useconds_t)((target - now) * 1000));
    }

    fclose(f);
    printf("film done: %d frames / %ld bytes / %s\n", nframes, bytes, path);
    /* 故意不调 act_save()：收藏与最近只停在内存里，真机数据不动 */
    return 0;
}
