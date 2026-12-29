#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "platform/evdev_uapi.h"
#include <fcntl.h>
#include <poll.h>
#include "data/audio.h"
#include "data/store.h"
#include "data/usercat.h"
#include "keytest.h"
#include "pages.h"
#include "ui/i18n.h"
#include "platform/mixer.h"
#include "platform/paths.h"
#include "rows.h"
#include "state.h"
#include "ui/canvas.h"
#include "ui/text.h"
#include "ui/theme.h"

/* 无界面自检：不需要 DRM，从命令行直接跑。
 *   freedom-radio --selftest        解析 stations.json + 收藏读写
 *   freedom-radio --selftest play   再把一台播 6 秒，看能不能出声
 *   freedom-radio --shot <dir>      把两块屏按真实绘制代码渲成 PPM，肉眼/工具比对
 *
 * 为什么要 --shot：设备没有 /dev/fb，抓不到整屏；这里走的就是 pages.c 的真代码，
 * 只是把底层从 DRM 后备缓冲换成 malloc 的位图，所以看到的就是上屏真会显示的样子。 */

/* boot.c 里的：按时刻渲染一帧开机画面（--bootshot 与真机动画共用同一个 frame()）。
 * 声明放这里而不是 app.h：app.h 不认识 fr_canvas，硬塞会逼它 include ui/canvas.h。 */
void boot_render(fr_canvas *c, int t, int top);

static int64_t ms_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void write_ppm(const char *path, const fr_canvas *c)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        printf("shot: 写不开 %s\n", path);
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", c->w, c->h);
    for (int y = 0; y < c->h; y++)
        for (int x = 0; x < c->w; x++) {
            uint32_t p = c->px[y * c->stride + x];
            unsigned char rgb[3] = { (unsigned char)(p >> 16), (unsigned char)(p >> 8),
                                     (unsigned char)p };
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    printf("shot: %s\n", path);
}


/* ---------- 按键诊断：--keys [秒] ----------
 * 目的：把「物理键 → evdev 键码」一次性钉死，不再靠猜。
 * 第一步输出每个 event 设备的名字与它支持的键码（十六进制），
 * 第二步在 N 秒内把收到的每个 EV_KEY 原样打出来（设备名/码/按下松开）。 */
#define BIT_ON(b, i) (((b)[(i) / 8] >> ((i) % 8)) & 1)

static const char *key_name(unsigned code)
{
    switch (code) {
    case 103: return "UP";
    case 108: return "DOWN";
    case 105: return "LEFT";
    case 106: return "RIGHT";
    case 304: return "BTN_A(SOUTH)";
    case 305: return "BTN_B(EAST)";
    case 306: return "BTN_C";
    case 307: return "BTN_X(NORTH)";
    case 308: return "BTN_Y(WEST)";
    case 309: return "BTN_Z";
    case 310: return "BTN_TL";
    case 311: return "BTN_TR";
    case 312: return "BTN_TL2";
    case 313: return "BTN_TR2";
    case 314: return "BTN_SELECT";
    case 315: return "BTN_START";
    case 316: return "BTN_MODE";
    case 317: return "BTN_THUMBL";
    case 318: return "BTN_THUMBR";
    case 28:  return "ENTER";
    case 57:  return "SPACE";
    case 1:   return "ESC";
    case 158: return "BACK";
    case 172: return "HOMEPAGE";
    case 102: return "HOME";
    case 114: return "VOL-";
    case 115: return "VOL+";
    case 113: return "MUTE";
    case 116: return "POWER";
    case 139: return "MENU";
    default:  return "?";
    }
}

int fr_keys_dump(int seconds)
{
    printf("### keys dump, %d s\n", seconds);

    int fd[16];
    char nm[16][48];
    int n = 0;
    for (int i = 0; i < 16; i++)
        fd[i] = -1;

    for (int i = 0; i < 16; i++) {
        char path[64];
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int f = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (f < 0)
            continue;
        unsigned char evb[(EV_SW + 8) / 8 + 1] = { 0 };
        unsigned char keyb[KEY_MAX / 8 + 1];
        unsigned char absb[ABS_MAX / 8 + 1];
        memset(keyb, 0, sizeof keyb);
        memset(absb, 0, sizeof absb);
        ioctl(f, EVIOCGBIT(0, sizeof evb), evb);
        if (BIT_ON(evb, EV_KEY))
            ioctl(f, EVIOCGBIT(EV_KEY, sizeof keyb), keyb);
        if (BIT_ON(evb, EV_ABS))
            ioctl(f, EVIOCGBIT(EV_ABS, sizeof absb), absb);

        char name[64] = "?";
        ioctl(f, EVIOCGNAME(sizeof name - 1), name);
        printf("dev %s = %s\n", path, name);

        if (BIT_ON(evb, EV_KEY)) {
            printf("  keys:");
            for (int c = 0; c <= KEY_MAX; c++)
                if (BIT_ON(keyb, c))
                    printf(" %d(%s)", c, key_name((unsigned)c));
            printf("\n");
        }
        if (BIT_ON(evb, EV_ABS)) {
            printf("  abs:");
            for (int c = 0; c <= ABS_MAX; c++)
                if (BIT_ON(absb, c))
                    printf(" %d", c);
            printf("\n");
            {
                struct fr_input_absinfo ax = { 0 }, ay = { 0 };
                if (ioctl(f, EVIOCGABS(ABS_X), &ax) == 0 && BIT_ON(absb, ABS_X))
                    printf("  ABS_X min=%d max=%d flat=%d fuzz=%d\n", ax.minimum, ax.maximum,
                           ax.flat, ax.fuzz);
                if (ioctl(f, EVIOCGABS(ABS_Y), &ay) == 0 && BIT_ON(absb, ABS_Y))
                    printf("  ABS_Y min=%d max=%d flat=%d fuzz=%d\n", ay.minimum, ay.maximum,
                           ay.flat, ay.fuzz);
            }
        }
        snprintf(nm[n], sizeof nm[n], "%s", name);
        fd[n] = f;
        n++;
    }
    printf("### now press keys\n");
    fflush(stdout);

    int64_t t0 = ms_now();
    while (ms_now() - t0 < (int64_t)seconds * 1000) {
        struct pollfd p[16];
        for (int i = 0; i < n; i++) {
            p[i].fd = fd[i];
            p[i].events = POLLIN;
            p[i].revents = 0;
        }
        int r = poll(p, (nfds_t)n, 200);
        if (r <= 0)
            continue;
        for (int i = 0; i < n; i++) {
            if (!(p[i].revents & POLLIN))
                continue;
            struct fr_input_event ev;
            while (read(fd[i], &ev, sizeof ev) == (ssize_t)sizeof ev) {
                if (ev.type != EV_KEY && ev.type != EV_ABS)
                    continue;
                printf("%5dms %-28.28s type=%u code=%3u(%s) val=%d\n",
                       (int)(ms_now() - t0), nm[i], ev.type, ev.code,
                       ev.type == EV_KEY ? key_name((unsigned)ev.code) : "-", ev.value);
                fflush(stdout);
            }
        }
    }
    for (int i = 0; i < n; i++)
        if (fd[i] >= 0)
            close(fd[i]);
    printf("### end\n");
    return 0;
}

/* ---------- 截图现场用的小工具 ---------- */

/* 这一层的第一个组（没有就 -1）：截图要落在一个真实存在的组上，不编数据 */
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

/* 开机动画离屏渲一份：走的就是 boot.c 的 frame()，字体/主题用的都是真机上那套。
 *   freedom-radio --bootshot <dir>
 *   FR_SCREEN_W=1024 FR_SCREEN_H=768 freedom-radio --bootshot <dir>
 * 为什么需要：开机动画只在真机上跑（要 DRM），没有 /dev/fb 抓不到屏，
 * 只能在设备上按同一套算式渲成 PPM 拉回来核对。 */
int fr_bootshot(const char *dir)
{
    fr_log_open();
    theme_palette_auto(fr_data_dir());     /* 用设备上存的主题，不是写死的苔原 */
    i18n_load(fr_data_dir());              /* 开机帧也跟设备语言（FR_LANG 可临时覆盖） */

    char font_rel[512];
    snprintf(font_rel, sizeof font_rel, "%s/assets/fonts/main.ttf", fr_app_dir());
    const char *fonts[3] = { FONT_PATH_SYS, FONT_PATH_SYS2, font_rel };
    tx_init_paths(fonts, 3);

    int sw = FR_BASE_W, sh = FR_BASE_H;
    {
        const char *ew = getenv("FR_SCREEN_W"), *eh = getenv("FR_SCREEN_H");
        if (ew && atoi(ew) > 0) sw = atoi(ew);
        if (eh && atoi(eh) > 0) sh = atoi(eh);
    }
    printf("bootshot: %dx%d pal=%d(%s)\n", sw, sh, theme_id(), theme_palette_name());

    fr_canvas top, bot;
    cv_init(&top, sw, sh);
    cv_init(&bot, sw, sh);

    /* 时间点覆盖每一段：黑场 / 亮线 / 张开中 / 张开完成 / 下落中 / 触底 / 站定 / 打字标 / 全出 */
    static const int ts[] = { 60, 300, 450, 800, 1160, 1400, 1560, 1690, 2000, 2300, 3000, 3520 };
    char path[512];
    for (unsigned i = 0; i < sizeof ts / sizeof ts[0]; i++) {
        int t = ts[i];
        int tb = t - 120;                  /* 下屏晚 BOOT_LAG_MS 上电，跟 boot_play 一致 */
        if (tb < 0)
            tb = 0;
        theme_init(sw, sh);                /* 版式逐屏算，跟真机同一条路径 */
        boot_render(&top, t, 1);
        snprintf(path, sizeof path, "%s/boot-t%04d-top.ppm", dir, t);
        write_ppm(path, &top);
        boot_render(&bot, tb, 0);
        snprintf(path, sizeof path, "%s/boot-t%04d-bottom.ppm", dir, t);
        write_ppm(path, &bot);
    }
    cv_free(&top);
    cv_free(&bot);
    return 0;
}

int fr_shot(const char *dir)
{
    fr_log_open();
    const char *home = fr_data_dir();
    i18n_load(home);   /* 语言要在第一次渲染之前定下来（FR_LANG=2 出英文图） */
    char path[512];
    snprintf(path, sizeof path, "%s/stations", home);

    /* 字体必须真的装上，否则渲出来全是方块，看不出配色 */
    char font_rel[512];
    snprintf(font_rel, sizeof font_rel, "%s/assets/fonts/main.ttf", fr_app_dir());
    const char *fonts[3] = { FONT_PATH_SYS, FONT_PATH_SYS2, font_rel };
    tx_init_paths(fonts, 3);

    static fr_state s;   /* 同上：fr_state 太大，走 BSS */
    memset(&s, 0, sizeof s);
    s.uc_ok = uc_load(path, &s.uc) == 0;
    if (!s.uc_ok)
        return 1;

    /* 造一个「正在播 中国 · 国家台 第一台」的现场，和真机界面一致 */
    s.tab = FR_TAB_LIST;
    s.my_node = UC_ROOT;
    s.my_depth = 0;
    {
        int sv = mx_get();          /* 截图跟着真机音量走，别写死 */
        s.vol = sv >= 0 ? sv : 60;
    }
    s.demo = true;   /* 截图要看得见 ON AIR / 指针，真机正常跑时 demo=0 */

    int g1 = first_group(&s.uc, UC_ROOT);
    int g2 = (g1 >= 0) ? first_group(&s.uc, g1) : -1;
    int node = (g2 >= 0) ? g2 : g1;
    int cnt = 0, sel = -1;
    if (node >= 0) {
        int nn = uc_entry_n(&s.uc, node);
        for (int k = 0; k < nn; k++) {
            int isg = 0;
            int e = uc_entry(&s.uc, node, k, &isg);
            if (e >= 0 && !isg) { cnt++; if (sel < 0) sel = e; }
        }
    }
    if (sel >= 0) {
        const fr_uc_item *it = uc_item(&s.uc, sel);
        snprintf(s.now_name, sizeof s.now_name, "%s", it->name);
        snprintf(s.now_url, sizeof s.now_url, "%s", it->url);
        path_sub(&s.uc, sel, s.now_sub, sizeof s.now_sub);
        s.now_pos = 1;
        s.now_cnt = cnt;
    }
    s.my_node = (node >= 0) ? node : UC_ROOT;
    s.my_depth = (g2 >= 0) ? 2 : (g1 >= 0 ? 1 : 0);
    s.cur[V_LIST] = 1;

    char out[512];
    fr_canvas top, bot;
    /* 截图尺寸默认 640×480（真机面板），可用 FR_SCREEN_W/H 换成别的分辨率：
     * 这是纯离屏渲染、不碰 DRM，所以没有 Plus 机器也能验 1024×768 的版式与字号。
     * 例：FR_SCREEN_W=1024 FR_SCREEN_H=768 ./bin/freedom-radio --shot data */
    int sw = FR_BASE_W, sh = FR_BASE_H;
    {
        const char *ew = getenv("FR_SCREEN_W"), *eh = getenv("FR_SCREEN_H");
        if (ew && atoi(ew) > 0) sw = atoi(ew);
        if (eh && atoi(eh) > 0) sh = atoi(eh);
    }
    printf("shot: %dx%d\n", sw, sh);
    cv_init(&top, sw, sh);
    cv_init(&bot, sw, sh);

    /* 四套配色各出一张上屏 + 一张下屏，方便并排挑。
     * FR_THEME=<n> 只出那一套：循环结束后主题停在本轮最后一套（石墨），
     * 后面那些非 pN 页面会跟着它走，出成套的文档图时就得把色调钉死。 */
    int pal_lo = 1, pal_hi = theme_palette_count();
    {
        const char *et = getenv("FR_THEME");
        if (et && atoi(et) >= 1 && atoi(et) <= theme_palette_count())
            pal_lo = pal_hi = atoi(et);
    }
    for (int pal = pal_lo; pal <= pal_hi; pal++) {
        theme_palette(pal);
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_TOP, &top);
        snprintf(out, sizeof out, "%s/shot-p%d-top.ppm", dir, pal);
        write_ppm(out, &top);

        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-p%d-bottom.ppm", dir, pal);
        write_ppm(out, &bot);
    }

    /* 长台名的上屏：验证 48px 放不下时降档 24px 折两行，别只露半截 */
    {
        char keep[96];
        snprintf(keep, sizeof keep, "%s", s.now_name);
        snprintf(s.now_name, sizeof s.now_name, "%s",
                 "内蒙古草原之声 Inner Mongolia Voice of Grassland");
        snprintf(s.now_sub, sizeof s.now_sub, "%s", "内蒙古");
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_TOP, &top);
        snprintf(out, sizeof out, "%s/shot-longname.ppm", dir);
        write_ppm(out, &top);
        snprintf(s.now_name, sizeof s.now_name, "%s", keep);
        snprintf(s.now_sub, sizeof s.now_sub, "%s", "国家台");
    }

    /* 上屏底行的两种定时：「关机 14:37」/「退出 59:05」，
     * 用来看它和左边状态词是否同一条基线、状态词变长时会不会撞字。 */
    {
        struct timespec tsv;
        clock_gettime(CLOCK_MONOTONIC, &tsv);
        int64_t nowm = (int64_t)tsv.tv_sec * 1000 + tsv.tv_nsec / 1000000;

        s.power_min = 15;
        s.power_deadline = nowm + 14 * 60000 + 37000;
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_TOP, &top);
        snprintf(out, sizeof out, "%s/shot-top-power.ppm", dir);
        write_ppm(out, &top);
        s.power_min = 0;
        s.power_deadline = 0;

        s.timer_min = 120;              /* 顶到档位上限：三位数的分钟数不能挤到状态词 */
        s.timer_deadline = nowm + 119 * 60000 + 5000;
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_TOP, &top);
        snprintf(out, sizeof out, "%s/shot-top-timer.ppm", dir);
        write_ppm(out, &top);
        s.timer_min = 0;
        s.timer_deadline = 0;
    }

    /* 其余两个视图（收藏 / 最近）也各出一张下屏：
     * 24px 之后有没有裁字、行距够不够，只看首页是看不出来的。 */
    {
        static const char *fn[5] = {
            "内蒙古草原之声 Inner Mongolia Voice of Grassland",
            "BIGCOWFM大牛网络电台 | 马来西亚中文网络电台",
            "北京广播电视台交通广播", "上海广播电视台经典947",
            "广东广播电视台珠江经济台",
        };
        static const char *fs[5] = { "国家台", "国家台", "北京", "上海", "广东" };

        theme_init(sw, sh);
        s.tab = FR_TAB_FAV;
        s.nfav = 4;
        for (int i = 0; i < 4; i++) {
            snprintf(s.fav[i].name, sizeof s.fav[i].name, "%s", fn[i]);
            snprintf(s.fav[i].sub, sizeof s.fav[i].sub, "%s", fs[i]);
            snprintf(s.fav[i].url, sizeof s.fav[i].url, "http://shot.invalid/%d", i);
        }
        s.cur[V_FAV] = 1;
        s.scr[V_FAV] = 0;
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-fav.ppm", dir);
        write_ppm(out, &bot);

        s.tab = FR_TAB_RECENT;
        s.nrecent = 5;
        for (int i = 0; i < 5; i++) {
            snprintf(s.recent[i].name, sizeof s.recent[i].name, "%s", fn[i]);
            snprintf(s.recent[i].sub, sizeof s.recent[i].sub, "%s", fs[i]);
            /* 前 4 台与收藏表同 url：截图里应当只有这 4 台带星号、
             * 第 5 台不带，一次覆盖"收藏 / 未收藏"两种情况。 */
            snprintf(s.recent[i].url, sizeof s.recent[i].url, "http://shot.invalid/%d", i);
        }
        s.cur[V_RECENT] = 0;
        s.scr[V_RECENT] = 0;
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-recent.ppm", dir);
        write_ppm(out, &bot);
    }

    /* 电台树：根层（只有组的国家层）与再进一层各一张 */
    {
        s.tab = FR_TAB_LIST;
        s.my_node = UC_ROOT;
        s.my_depth = 0;
        s.cur[V_LIST] = 0;
        s.scr[V_LIST] = 0;
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-root.ppm", dir);
        write_ppm(out, &bot);

        if (g1 >= 0) {
            s.my_node = g1;
            s.my_depth = 1;
            theme_init(sw, sh);
            pages_render(&s, FR_ROLE_BOTTOM, &bot);
            snprintf(out, sizeof out, "%s/shot-group.ppm", dir);
            write_ppm(out, &bot);
        }

        /* 深层面包屑（最多 5 级）：实库最多 3 级，想看满级得配一套五级台单再看——
         *   FREEDOM_RADIO_HOME=<临时目录> ./bin/freedom-radio --shot <输出目录>
         * 这时候面包屑一行长不下，应当横滚（tx_draw_scroll），不是把右边裁掉。 */
        if (g1 >= 0) {
            int nd = g1, dep = 1;
            while (dep < FR_UC_LV) {
                int nx = first_group(&s.uc, nd);
                if (nx < 0)
                    break;
                nd = nx;
                dep++;
            }
            s.my_node = nd;
            s.my_depth = dep;
            s.cur[V_LIST] = 1;
            s.scr[V_LIST] = 0;
            theme_init(sw, sh);
            pages_render(&s, FR_ROLE_BOTTOM, &bot);
            snprintf(out, sizeof out, "%s/shot-deep.ppm", dir);
            write_ppm(out, &bot);

            /* 同一页再出 3 个相位：静态图只能看到「开头被裁」，看不出它在滚。
             * marq_off 是时间驱动（相位 0 在第一次渲染），所以两次渲染之间真的等一会儿。 */
            for (int k = 1; k <= 3; k++) {
                usleep(3000 * 1000);
                theme_init(sw, sh);
                pages_render(&s, FR_ROLE_BOTTOM, &bot);
                snprintf(out, sizeof out, "%s/shot-deep-scroll%d.ppm", dir, k);
                write_ppm(out, &bot);
            }
        }
    }

    /* 菜单态跟随当前生效的主题（theme.txt / FR_THEME），不再写死 */
    theme_palette(theme_palette_auto(dir));
    s.ov = FR_OV_MENU;
    s.mi = MI_TIMER;
    theme_init(sw, sh);
    pages_render(&s, FR_ROLE_BOTTOM, &bot);
    snprintf(out, sizeof out, "%s/shot-menu.ppm", dir);
    write_ppm(out, &bot);

    /* 菜单落在「退出回菜单」行：提示行必须变成「长按 A 退出回菜单」（单击不退） */
    {
        s.mi = MI_QUIT;
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-menu-quit.ppm", dir);
        write_ppm(out, &bot);
        s.mi = MI_TIMER;
    }

    /* 定时关机的 5 s 倒计时（造一个"还剩 3 秒"的现场） */
    {
        struct timespec tsv;
        clock_gettime(CLOCK_MONOTONIC, &tsv);
        s.ov = FR_OV_POWER;
        s.power_min = 30;
        s.power_fire_at = (int64_t)tsv.tv_sec * 1000 + tsv.tv_nsec / 1000000 + 3000;
        theme_init(sw, sh);
        pages_render(&s, FR_ROLE_BOTTOM, &bot);
        snprintf(out, sizeof out, "%s/shot-power.ppm", dir);
        write_ppm(out, &bot);
        s.ov = FR_OV_NONE;
        s.power_min = 0;
        s.power_fire_at = 0;
    }

    /* 按键测试台：造一个"按了 6 项、正在按 X"的现场 */
    kt_enter(&s);
    s.ov = FR_OV_KEYTEST;
    for (int i = 0; i < 6; i++)
        s.kt.cnt[i] = 3;
    s.kt.cnt[6] = 2;
    s.kt.cnt[8] = 1;
    s.kt.last = 6;
    s.kt.last_kind = FR_RAW_KEY;
    s.kt.last_code = 307;
    s.kt.last_mapped = LK_X;
    snprintf(s.kt.last_dev, sizeof s.kt.last_dev, "retrogame_joypad");
    theme_init(sw, sh);
    pages_render(&s, FR_ROLE_TOP, &top);
    snprintf(out, sizeof out, "%s/shot-keys-top.ppm", dir);
    write_ppm(out, &top);
    theme_init(sw, sh);
    pages_render(&s, FR_ROLE_BOTTOM, &bot);
    snprintf(out, sizeof out, "%s/shot-keys-bottom.ppm", dir);
    write_ppm(out, &bot);

    /* 跑马灯多帧（FR_SHOT_MARQ=1）：把一条超宽台名按 6 个相位各渲一帧。
     * 为什么单独出这一组：--shot 每次跑起来相位都是 0，静态图只能看到"开头被裁"，
     * 看不出滚动窗口对不对、末尾会不会露出来、字有没有被截半。
     * 只验渲染（tx_draw_scroll 的窗口与裁剪），时间轴在 pages.c 的 marq_off，不在这里。 */
    if (getenv("FR_SHOT_MARQ")) {
        static const char LN[] = "内蒙古草原之声 Inner Mongolia Voice of Grassland";
        static const char SH[] = "中华之声";
        int px = TH.f_huge;
        int maxw = sw - theme_px(104) - theme_px(24) * 2;
        int full = tx_width(LN, px);
        printf("marq: %dx%d px=%d maxw=%d textw=%d need=%d\n",
               sw, sh, px, maxw, full, tx_need_scroll(LN, px, maxw, 1));
        int step = full / 5;
        for (int k = 0; k < 6; k++) {
            theme_init(sw, sh);
            cv_clear(&top, C_BG);
            tx_draw_scroll(&top, theme_px(24), theme_px(96), maxw, LN, px, k * step, C_FG);
            snprintf(out, sizeof out, "%s/shot-marq-%d.ppm", dir, k);
            write_ppm(out, &top);
        }
        /* 对照组：放得下的短名，off 再大也不该动（否则短名会无故左移） */
        theme_init(sw, sh);
        cv_clear(&top, C_BG);
        tx_draw_scroll(&top, theme_px(24), theme_px(96), maxw, SH, px, full, C_FG);
        snprintf(out, sizeof out, "%s/shot-marq-short.ppm", dir);
        write_ppm(out, &top);
    }

    cv_free(&top);
    cv_free(&bot);
    uc_free(&s.uc);
    printf("shot done\n");
    return 0;
}

int fr_selftest(int with_audio)
{
    fr_log_open();
    const char *dir = fr_data_dir();
    printf("dir=%s\n", dir);

    char path[512];
    snprintf(path, sizeof path, "%s/stations", dir);

    fr_usercat u;
    int64_t t0 = ms_now();
    int rc = uc_load(path, &u);
    int64_t t1 = ms_now();
    printf("uc_load rc=%d %lldms files=%d items=%d nodes=%d skipped=%d toolong=%d capped=%d\n",
           rc, (long long)(t1 - t0), rc == 0 ? u.files : 0, rc == 0 ? u.nitem : 0,
           rc == 0 ? u.nnode : 0, rc == 0 ? u.skipped : 0, rc == 0 ? u.toolong : 0,
           rc == 0 ? u.capped : 0);
    if (rc != 0)
        return 1;

    /* 根层每一项（组）：子组数 / 子树台数 —— 顺序对不对，一眼能看出来 */
    int nr = uc_entry_n(&u, UC_ROOT);
    for (int k = 0; k < nr && k < 16; k++) {
        int isg = 0;
        int e = uc_entry(&u, UC_ROOT, k, &isg);
        if (e < 0)
            break;
        const fr_uc_node *nd = uc_node(&u, e);
        printf("  [%2d] %-24s %6d 台  子组 %d\n", k, isg ? nd->name : "(台)", nd->count,
               uc_entry_n(&u, e));
    }

    for (int i = 0; i < 3 && i < u.nitem; i++) {
        const fr_uc_item *it = uc_item(&u, i);
        char sub[256];
        path_sub(&u, i, sub, sizeof sub);
        printf("  st[%d] %s | %s\n", i, it->name, sub);
    }

    fr_item fav[4];
    memset(fav, 0, sizeof fav);
    snprintf(fav[0].name, sizeof fav[0].name, "自检台");
    snprintf(fav[0].url, sizeof fav[0].url, "http://example.invalid/x.mp3");
    snprintf(path, sizeof path, "%s/favorites.json", dir);
    store_save(path, fav, 1);
    fr_item back[4];
    int n = store_load(path, back, 4);
    printf("fav 往返 n=%d name=%s url=%s\n", n, n ? back[0].name : "-",
           n ? back[0].url : "-");
    unlink(path);

    if (with_audio) {
        int ai = au_init(3);
        printf("au_init=%d\n", ai);
        if (ai == 0) {
            const fr_uc_item *it = uc_item(&u, 0);
            printf("play: %s\n", it->name);
            au_play(it->url);
            for (int i = 0; i < 60; i++) {
                au_tick();
                if (i % 10 == 0)
                    printf("  t=%dms state=%d time=%.1f title=%s reason=%s\n", i * 100,
                           (int)au_state(), au_time(), au_title(), au_reason());
                usleep(100 * 1000);
            }
            au_stop();
            au_shutdown();
        }
    }

    uc_free(&u);
    printf("selftest done\n");
    return 0;
}

/* ---------- 电台表：--stations ----------
 *
 * 只验数据层，不碰界面：扫 data/stations 下的 *.json → 建树 → 按显示顺序把每层打出来。
 * 真机上跑这个，就能确认解析、层级、排序、容错是不是对的，不用开机进菜单。 */
int fr_stations_dump(void)
{
    char dir[512];
    snprintf(dir, sizeof dir, "%s/stations", fr_data_dir());

    fr_usercat u;
    if (uc_load(dir, &u) != 0) {
        printf("[stations] %s 下没有可读的 *.json\n", dir);
        printf("[stations] 放一个进去再跑：格式见 README「Stations」一节\n");
        uc_free(&u);
        return 1;
    }
    printf("[stations] %d 文件 / %d 台 / %d 组 / 跳过 %d（超长 %d）\n", u.files, u.nitem,
           u.nnode, u.skipped, u.toolong);
    uc_dump(&u);
    uc_free(&u);
    return 0;
}
