#define _GNU_SOURCE
#include "keytest.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "pages.h"
#include "platform/input.h"
#include "platform/paths.h"
#include "ui/canvas.h"
#include "ui/text.h"
#include "ui/theme.h"

#define P theme_px

/* 28 个待测项。key 项按原始 code 匹配（L1/L2 都映射成 LK_L，只有 code 能分开），
 * 轴项按「轴 + 折出来的方向」匹配。 */
typedef struct {
    const char *name;
    int         kind;    /* FR_RAW_KEY / FR_RAW_AXIS_X / FR_RAW_AXIS_Y */
    int         code;    /* 按键原始 code */
    fr_key      key;     /* 轴项的方向 */
} kt_item;

static const kt_item IT[FR_KT_N] = {
    { "方向↑",   FR_RAW_KEY,    544, LK_UP },
    { "方向↓",   FR_RAW_KEY,    545, LK_DOWN },
    { "方向←",   FR_RAW_KEY,    546, LK_LEFT },
    { "方向→",   FR_RAW_KEY,    547, LK_RIGHT },
    { "A",       FR_RAW_KEY,    305, LK_A },
    { "B",       FR_RAW_KEY,    304, LK_B },
    { "X",       FR_RAW_KEY,    307, LK_X },
    { "Y",       FR_RAW_KEY,    308, LK_Y },
    { "L1",      FR_RAW_KEY,    310, LK_L },
    { "R1",      FR_RAW_KEY,    311, LK_R },
    { "L2",      FR_RAW_KEY,    312, LK_L },
    { "R2",      FR_RAW_KEY,    313, LK_R },
    { "Start",   FR_RAW_KEY,    315, LK_START },
    { "Select",  FR_RAW_KEY,    314, LK_SELECT },
    { "F",       FR_RAW_KEY,    316, LK_MENU },
    { "HOME",    FR_RAW_KEY,    309, LK_HOME },
    { "音量加",  FR_RAW_KEY,    115, LK_VOLUP },
    { "音量减",  FR_RAW_KEY,    114, LK_VOLDOWN },
    { "摇杆←",   FR_RAW_AXIS_X, 0,   LK_LEFT },
    { "摇杆→",   FR_RAW_AXIS_X, 0,   LK_RIGHT },
    { "摇杆↑",   FR_RAW_AXIS_Y, 0,   LK_UP },
    { "摇杆↓",   FR_RAW_AXIS_Y, 0,   LK_DOWN },
    { "右摇杆←", FR_RAW_AXIS_RX, 0,  LK_LEFT },
    { "右摇杆→", FR_RAW_AXIS_RX, 0,  LK_RIGHT },
    { "右摇杆↑", FR_RAW_AXIS_RY, 0,  LK_UP },
    { "右摇杆↓", FR_RAW_AXIS_RY, 0,  LK_DOWN },
    { "左摇按",  FR_RAW_KEY,    317, LK_L3 },
    { "右摇按",  FR_RAW_KEY,    318, LK_R3 },
};

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static const char *key_name(fr_key k)
{
    switch (k) {
    case LK_UP: return "UP";
    case LK_DOWN: return "DOWN";
    case LK_LEFT: return "LEFT";
    case LK_RIGHT: return "RIGHT";
    case LK_A: return "A";
    case LK_B: return "B";
    case LK_X: return "X";
    case LK_Y: return "Y";
    case LK_L: return "L";
    case LK_R: return "R";
    case LK_START: return "START";
    case LK_SELECT: return "SELECT";
    case LK_MENU: return "MENU";
    case LK_HOME: return "HOME";
    case LK_VOLUP: return "VOL+";
    case LK_VOLDOWN: return "VOL-";
    case LK_LID: return "LID";
    case LK_L3: return "L3";
    case LK_R3: return "R3";
    default: return "None";
    }
}

static const char *kind_name(int kind)
{
    switch (kind) {
    case FR_RAW_KEY: return "KEY";
    case FR_RAW_AXIS_X: return "ABS_X";
    case FR_RAW_AXIS_Y: return "ABS_Y";
    case FR_RAW_AXIS_RX: return "ABS_RX";
    case FR_RAW_AXIS_RY: return "ABS_RY";
    default: return "SW";
    }
}

static int passed(const fr_state *s)
{
    int n = 0;
    for (int i = 0; i < FR_KT_N; i++)
        if (s->kt.cnt[i] >= 3)
            n++;
    return n;
}

static void bump(fr_state *s, int i)
{
    if (i < 0 || i >= FR_KT_N)
        return;
    if (s->kt.cnt[i] < 3)
        s->kt.cnt[i]++;
    s->kt.last = i;
    s->dirty_top = s->dirty_bottom = true;
    if (passed(s) == FR_KT_N) {
        s->kt.done = 1;
        s->kt.done_at = now_ms();
    }
}

void kt_enter(fr_state *s)
{
    memset(&s->kt, 0, sizeof s->kt);
    s->kt.last = -1;
    s->kt.last_mapped = LK_NONE;
    s->dirty_top = s->dirty_bottom = true;
    fr_logf("keytest: 进入");
}

int kt_key(fr_state *s, fr_key k, int pressed, int raw_kind, int raw_code, const char *dev)
{
    if (!pressed) {
        if (raw_kind == FR_RAW_KEY && raw_code == 316)
            s->kt.f_down = 0;          /* F 松开，取消长按计时 */
        return 1;
    }
    s->last_input_ms = now_ms();

    s->kt.last_kind = raw_kind;
    s->kt.last_code = raw_code;
    s->kt.last_mapped = k;
    s->kt.last_unknown = 1;
    snprintf(s->kt.last_dev, sizeof s->kt.last_dev, "%s", dev ? dev : "?");

    for (int i = 0; i < FR_KT_N; i++) {
        if (IT[i].kind < 0)
            continue;
        if (IT[i].kind != raw_kind)
            continue;
        if (raw_kind == FR_RAW_KEY ? (IT[i].code == raw_code) : (IT[i].key == k)) {
            s->kt.last_unknown = 0;
            bump(s, i);
            break;
        }
    }

    if (raw_kind == FR_RAW_KEY && raw_code == 316)
        s->kt.f_down = now_ms();       /* 长按 F 退出（短按照样算一次测试） */

    s->dirty_top = s->dirty_bottom = true;
    return 1;
}

void kt_tick(fr_state *s)
{
    int64_t t = now_ms();
    if (s->kt.f_down && t - s->kt.f_down >= 1500) {
        s->kt.f_down = 0;
        s->ov = FR_OV_NONE;
        fr_logf("keytest: 长按 F 退出");
        s->dirty_top = s->dirty_bottom = true;
        return;
    }
    if (s->kt.done && t - s->kt.done_at >= 3000) {
        s->ov = FR_OV_NONE;
        fr_logf("keytest: 全部过完，自动返回");
        s->dirty_top = s->dirty_bottom = true;
    }
}

/* ---------------- 绘制 ---------------- */

static void draw_progress(fr_canvas *c, int x, int y, int w, int h, int done, int total,
                          uint32_t fg, uint32_t bg)
{
    cv_fill(c, x, y, w, h, bg);
    int fw = total ? w * done / total : 0;
    if (fw > 0)
        cv_fill(c, x, y, fw, h, fg);
}

static void draw_top(fr_state *s, fr_canvas *c)
{
    int pad = P(20);
    int npass = passed(s);
    char buf[96];

    cv_clear(c, C_BG);

    /* 标题行 */
    tx_draw(c, pad, P(10), c->w / 2, "按键测试", TH.f_body, C_FG);
    snprintf(buf, sizeof buf, "%d / %d 项已过", npass, FR_KT_N);
    tx_draw(c, P(150), P(10), c->w - P(160), buf, TH.f_body,
            npass == FR_KT_N ? C_ACCENT : C_FG_DIM);
    cv_hline(c, 0, P(44), c->w, C_LINE);

    if (s->kt.last < 0) {
        tx_draw_center(c, 0, P(120), c->w, "按任意键开始", TH.f_huge, C_FG_DIM);
        tx_draw_center(c, 0, P(180), c->w, "每项按 3 次", TH.f_body, C_FG_DIM);
    } else if (s->kt.last_unknown) {
        tx_draw_center(c, 0, P(80), c->w, "未识别", TH.f_huge, C_FG);
        snprintf(buf, sizeof buf, "%s %d", kind_name(s->kt.last_kind), s->kt.last_code);
        tx_draw_center(c, 0, P(132), c->w, buf, TH.f_title, C_FG);
        snprintf(buf, sizeof buf, "%s", s->kt.last_dev);
        tx_draw_center(c, 0, P(168), c->w, buf, TH.f_tiny, C_FG_DIM);
    } else {
        int i = s->kt.last;

        /* 台名式的超大项名 */
        tx_draw_center(c, 0, P(62), c->w, IT[i].name, P(48), C_FG);

        /* 关键一行：程序把这个键当成什么（错映射一眼看出） */
        snprintf(buf, sizeof buf, "%s %d  →  程序动作 %s", kind_name(s->kt.last_kind),
                 s->kt.last_code, key_name((fr_key)s->kt.last_mapped));
        tx_draw_center(c, 0, P(126), c->w, buf, TH.f_title, C_ACCENT);

        snprintf(buf, sizeof buf, "%s", s->kt.last_dev);
        tx_draw_center(c, 0, P(162), c->w, buf, TH.f_tiny, C_FG_DIM);

        /* 本项计数：大数字，3 次满 */
        snprintf(buf, sizeof buf, "%d / 3", s->kt.cnt[i]);
        tx_draw_center(c, 0, P(196), c->w, buf, TH.f_huge,
                       s->kt.cnt[i] >= 3 ? C_ACCENT : C_FG);
        tx_draw_center(c, 0, P(240), c->w, "本项已按次数", TH.f_tiny, C_FG_DIM);
    }

    /* 进度条 */
    draw_progress(c, pad, c->h - P(58), c->w - 2 * pad, P(10), npass, FR_KT_N, C_ACCENT,
                  C_BG_ALT);
    snprintf(buf, sizeof buf, "已过 %d 项 · 全部 %d 项", npass, FR_KT_N);
    tx_draw(c, pad, c->h - P(42), c->w - 2 * pad, buf, TH.f_tiny, C_FG_DIM);
    tx_draw(c, pad, c->h - P(22), c->w - 2 * pad,
            s->kt.done ? "全部完成，即将返回" : "长按 F 退出测试", TH.f_tiny,
            s->kt.done ? C_ACCENT : C_FG_DIM);
}

static void draw_bottom(fr_state *s, fr_canvas *c)
{
    int pad = P(8);
    int head = P(26);
    int foot = P(22);
    int gap = P(6);
    const int cols = 4, rows = (FR_KT_N + cols - 1) / cols;

    cv_clear(c, C_BG);

    /* 头 */
    tx_draw(c, pad, P(4), c->w / 2, "每项按 3 次", TH.f_tiny, C_FG_DIM);
    {
        const char *r = "长按 F 退出";
        tx_draw(c, c->w - pad - tx_width(r, TH.f_tiny), P(4), c->w / 2, r, TH.f_tiny,
                C_FG_DIM);
    }
    cv_hline(c, 0, head - P(4), c->w, C_LINE);

    int cw = (c->w - 2 * pad - (cols - 1) * gap) / cols;
    int ch = (c->h - head - foot - (rows - 1) * gap) / rows;

    for (int i = 0; i < FR_KT_N; i++) {
        int x = pad + (i % cols) * (cw + gap);
        int y = head + (i / cols) * (ch + gap);
        int pass = s->kt.cnt[i] >= 3;
        int last = i == s->kt.last;
        uint32_t bg = pass ? C_ACCENT : C_BG_ALT;
        uint32_t fg = pass ? C_ON_ACCENT : C_FG;

        cv_fill(c, x, y, cw, ch, bg);
        if (!pass) {
            cv_hline(c, x, y, cw, last ? C_ACCENT : C_LINE);
            cv_hline(c, x, y + ch - 1, cw, last ? C_ACCENT : C_LINE);
            cv_vline(c, x, y, ch, last ? C_ACCENT : C_LINE);
            cv_vline(c, x + cw - 1, y, ch, last ? C_ACCENT : C_LINE);
        }

        tx_draw_center(c, x, y + P(6), cw, IT[i].name, TH.f_tiny, fg);

        /* 3 个格子：按几次亮几个 */
        int d = P(9), g = P(5);
        int bw = 3 * d + 2 * g;
        int bx = x + (cw - bw) / 2;
        int by = y + ch - P(8) - d;
        for (int j = 0; j < 3; j++) {
            uint32_t col = j < s->kt.cnt[i] ? (pass ? C_ON_ACCENT : C_ACCENT) : C_LINE;
            cv_fill(c, bx + j * (d + g), by, d, d, col);
        }
    }

    /* 脚：最近原始值 */
    {
        char buf[96];
        if (s->kt.last < 0)
            snprintf(buf, sizeof buf, "等待按键…");
        else if (s->kt.last_unknown)
            snprintf(buf, sizeof buf, "未识别 %s %d · %s", kind_name(s->kt.last_kind),
                     s->kt.last_code, s->kt.last_dev);
        else
            snprintf(buf, sizeof buf, "最近 %s = %s %d", IT[s->kt.last].name,
                     kind_name(s->kt.last_kind), s->kt.last_code);
        cv_hline(c, 0, c->h - foot, c->w, C_LINE);
        tx_draw(c, pad, c->h - foot + P(3), c->w - 2 * pad, buf, TH.f_tiny, C_FG_DIM);
    }
}

void kt_render(fr_state *s, int role, fr_canvas *c)
{
    if (role == FR_ROLE_TOP)
        draw_top(s, c);
    else
        draw_bottom(s, c);
}
