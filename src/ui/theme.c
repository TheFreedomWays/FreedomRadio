#define _GNU_SOURCE
#include "theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/i18n.h"    /* 主题名要跟界面语言走（中文「苔原」/ 英文 TUNDRA） */

fr_theme TH;

/* 配色板。语义固定：accent 既当选中行底，也当 ON AIR 灯 / 刻度指针 / 音量灯；
 * on_accent 是压在 accent 上的字色。四套在菜单「主题」项左右拨切换，记忆在 theme.txt。 */

typedef struct {
    const char *name;
    const char *en;     /* 英文名：界面语言是 English 时用它 */
    uint32_t bg, bg_alt, fg, fg_dim, accent, accent_dk, on_accent, line;
} palette;

static const palette PALS[] = {
    /* 编号即菜单顺序，也就是 theme.txt 里记的值：
     *   1 苔原   机身那套椰绿整体压暗（0x91A944），像军规设备的橄榄绿漆；默认。
     *   2 夜视   近黑底 + 浅绿正文 + 荧光绿高亮，选中行反白；音量刻度同为荧光绿。
     *   3 深海   藏青底 0x101C2C + 冷白正文 0xCFEAF2 + 青亮高亮 0x35C2D8。
     *   4 石墨   纯黑底 0x080808 + 冷白正文 + 白高亮（选中行白底近黑字）。
     * 名字一律「两字的场景/材质」，不用颜色描述名。
     * 加主题只准追加在末尾：排在前面就会让已有 theme.txt 的编号错位。 */
    { "苔原",   "TUNDRA",   0x91A944u, 0x8BA242u, 0x141F14u, 0x374621u,
      0x141F14u, 0x27341Bu, 0x91A944u, 0x141F14u },
    { "夜视",  "NIGHT VISION", 0x0A0F0Bu, 0x121A13u, 0xC8F0C2u, 0x4C7A4Cu,
      0x39D353u, 0x1B3A22u, 0x07110Au, 0x1F3324u },
    { "深海",  "DEEP SEA", 0x101C2Cu, 0x17263Au, 0xCFEAF2u, 0x5E8298u,
      0x35C2D8u, 0x123240u, 0x061318u, 0x1E3646u },
    { "石墨",  "GRAPHITE", 0x080808u, 0x141414u, 0xEDEDEDu, 0x8A8A8Au,
      0xE8E8E8u, 0x2A2A2Au, 0x0A0A0Au, 0x262626u },
};

static int g_pal = 1;   /* 默认第 1 套「苔原」（设备 theme.txt 未写时用它） */

static void apply(int id)
{
    if (id < 1 || id > (int)(sizeof PALS / sizeof PALS[0]))
        id = 1;
    const palette *p = &PALS[id - 1];
    C_BG = p->bg;
    C_BG_ALT = p->bg_alt;
    C_FG = p->fg;
    C_FG_DIM = p->fg_dim;
    C_ACCENT = p->accent;
    C_ACCENT_DK = p->accent_dk;
    C_ON_ACCENT = p->on_accent;
    C_LINE = p->line;
    g_pal = id;
}

uint32_t C_BG, C_BG_ALT, C_FG, C_FG_DIM, C_ACCENT, C_ACCENT_DK, C_ON_ACCENT, C_LINE;

const char *theme_palette_name(void)
{
    /* 菜单/提示里显示的那个名字：跟界面语言走，配色本身不变 */
    return (i18n_lang() == FR_LANG_EN) ? PALS[g_pal - 1].en : PALS[g_pal - 1].name;
}

int theme_palette(int id)
{
    apply(id);
    return g_pal;
}

int theme_id(void) { return g_pal; }

int theme_palette_count(void) { return (int)(sizeof PALS / sizeof PALS[0]); }

int theme_save(const char *data_dir, int id)
{
    theme_palette(id);
    if (!data_dir || !*data_dir)
        return g_pal;
    char path[512];
    snprintf(path, sizeof path, "%s/theme.txt", data_dir);
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%d\n", g_pal);
        fclose(f);
    }
    return g_pal;
}

int theme_palette_auto(const char *data_dir)
{
    char buf[128] = "";
    const char *env = getenv("FR_THEME");
    if (env && *env)
        snprintf(buf, sizeof buf, "%s", env);
    else if (data_dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/theme.txt", data_dir);
        FILE *f = fopen(path, "r");
        if (f) {
            if (fgets(buf, sizeof buf, f))
                buf[strcspn(buf, "\r\n")] = 0;
            fclose(f);
        }
    }
    int id = atoi(buf);
    return theme_palette(id ? id : 1);
}

int theme_px(int base)
{
    return (base * TH.k + 50) / 100;
}

/* 像素字的唯一硬约束：字号必须落在 12 的整数倍上，否则 freetype 出来的字带灰边。
 * 640×480（k=100）原样通过；1024×768（k=160）时 24→38.4→36、36→57.6→60、12→19.2→24。
 * 只有字号过这一步，坐标（边距/行高/tab）仍走 theme_px 的等比，不必吸附。 */
static int snap_font(int px)
{
    int q = (px + 6) / 12;
    if (q < 1)
        q = 1;
    return q * 12;
}

/* 对外的字号换算：等比之后吸到 12 的倍数。
 * 要大字的地方（开机字标这类）走它，别在页面里自己写吸附，否则同一个字号
 * 在两屏上会算出两种灰边。 */
int theme_font(int base)
{
    return snap_font(theme_px(base));
}

/* 版式基准（640×480 下的值）：
 *   边距 24 / 行高 50 / 6 行 / 底栏 56 */
void theme_init(int w, int h)
{
    apply(g_pal);   /* 没显式选过也要有颜色 */

    if (w <= 0 || h <= 0) {
        w = FR_BASE_W;
        h = FR_BASE_H;
    }
    TH.w = w;
    TH.h = h;
    /* 缩放系数取宽高两边小的那个（四舍五入到 1%）：
     * 4:3 面板（640×480 / 1024×768）两边都是 100 / 160；
     * 万一 Plus 是 16:9 之类，取小的才不会横向溢出。 */
    int kw = (w * 100 + FR_BASE_W / 2) / FR_BASE_W;
    int kh = (h * 100 + FR_BASE_H / 2) / FR_BASE_H;
    TH.k = kw < kh ? kw : kh;

    TH.pad_x = theme_px(24);
    TH.top_h = theme_px(70);
    TH.row_h = theme_px(40);   /* 台名单行 24px + 上下各 8（下屏实际版式在 pages.c） */
    TH.bottom_h = theme_px(56);
    TH.bottom_y = h - TH.bottom_h;
    TH.list_y = TH.top_h + theme_px(2);

    int avail = TH.bottom_y - TH.list_y - theme_px(8);
    TH.rows_per_page = avail / TH.row_h;
    if (TH.rows_per_page < 3)
        TH.rows_per_page = 3;

    /* fusion-pixel 是 12px 设计的像素字，字号只取 12 的倍数，否则发糊（16/18/20 都出灰边）。
     * 正文 24，台名 f_huge 36（snap_font(theme_px(36))），f_tiny 12 只给按键测试台。
     * 字号走 snap_font，坐标走 theme_px：1024×768 上字号落在 36/60，几何量落在 1.6 倍。 */
    TH.f_small = snap_font(theme_px(24));
    TH.f_tiny  = snap_font(theme_px(12));   /* 只给按键测试台：格子要一屏放下，24px 会挤爆 */
    TH.f_body = snap_font(theme_px(24));
    TH.f_title = snap_font(theme_px(24));
    TH.f_huge = snap_font(theme_px(36));
}