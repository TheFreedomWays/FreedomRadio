#ifndef FR_THEME_H
#define FR_THEME_H

#include <stdint.h>

/* 视觉唯一真源：颜色、字号、行高、边距。
 * 同一个数字在这里出现第二次才算正常；页面里只引用符号，不写坐标常数。
 *
 * 分辨率无关：版式由 theme_init(w, h) 按 640×480 基准等比推出，
 * 所以 RG DS（640×480）与 RG DS Plus（更高分辨率的面板）用同一套代码，
 * 只换传入的 w/h。颜色不随分辨率变。
 *
 * 配色可选：theme_palette(id) 换一套（启动时读 FR_THEME 或 <data>/theme.txt），
 * 页面里只用符号名，不写死颜色值。 */

/* 五个角色色 + 两个辅助色（不再是"红橙错误色"，失败态用 C_FG 反白表达） */
extern uint32_t C_BG;        /* 底 */
extern uint32_t C_BG_ALT;    /* 分区底：tab 条、斑马纹 */
extern uint32_t C_FG;        /* 主文字 */
extern uint32_t C_FG_DIM;    /* 次要文字 */
extern uint32_t C_ACCENT;    /* 主色：选中条、强调、进度 */
extern uint32_t C_ACCENT_DK; /* 主色暗部 */
extern uint32_t C_ON_ACCENT; /* 主色上的字 */
extern uint32_t C_LINE;      /* 分隔线 */

extern const char *theme_palette_name(void);
/* 1 = 苔原（默认）  2 = 夜视  3 = 深海  4 = 石墨 */
int  theme_palette(int id);
/* 读 FR_THEME 环境变量或 <data>/theme.txt，返回生效的编号 */
int  theme_palette_auto(const char *data_dir);
/* 把编号写进 <data>/theme.txt，下次启动继续用；返回写入的编号 */
int  theme_save(const char *data_dir, int id);
int  theme_id(void);
int  theme_palette_count(void);

/* 字体：优先用系统自带的（这台机器上有），找不到再用随包的。
 * fusion-pixel 是像素风，12px 设计——字号取 12 的整数倍才锐利。 */
#define FONT_PATH_SYS  "/usr/share/banana/rnds/fonts/fusion-pixel-12px-proportional-zh_hans.ttf"
#define FONT_PATH_SYS2 "/usr/share/banana/media/manganana/assets/fonts/zpix.ttf"
#define FONT_PATH_REL  "assets/fonts/main.ttf"

/* 基准分辨率：所有版式常数按它定，实际值由 theme_init 等比缩放 */
#define FR_BASE_W 640
#define FR_BASE_H 480

typedef struct {
    int w, h;             /* 当前屏的逻辑分辨率 */
    int k;                /* 缩放系数 ×100（640×480 → 100） */

    int pad_x;            /* 左右安全边距 */
    int top_h;            /* 顶栏高度 */
    int list_y;           /* 列表起始 y */
    int row_h;            /* 列表行高 */
    int rows_per_page;    /* 一屏几行（按可用高度推） */
    int bottom_y;         /* 底栏分隔线 y */
    int bottom_h;

    int f_small, f_body, f_title, f_huge;   /* 字号（像素，全是 12 的倍数） */
    int f_tiny;   /* 12px，只给按键测试台 30 格这种密排页用，不进主界面 */
} fr_theme;

extern fr_theme TH;

void theme_init(int w, int h);
int  theme_px(int base);
/* 字号 = 等比之后再吸到 12 的倍数（像素字体只锐利在 12 的整数倍上）。
 * 所有字号都走这个，页面里不要自己吸附。 */
int  theme_font(int base);

#endif