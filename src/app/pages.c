#define _GNU_SOURCE
#include "keytest.h"
#include "pages.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "data/audio.h"
#include "data/store.h"
#include "platform/battery.h"
#include "platform/wifi.h"
#include "rows.h"
#include "ui/i18n.h"
#include "ui/text.h"
#include "ui/theme.h"

/* ---------- 版式（基准 640×480，全部经 theme_px 缩放） ---------- */

static struct {
    int tab_h, crumb_h, row_h, hint_h;
    int list_y, rows;
    int mx, my, mw, mrow_h, mrow_n, mhead;   /* 覆盖菜单（全屏） */
    int tab_w3;
} L = { 52, 34, 56, 34, 86, 6, 0, 0, 0, 0, 0, 0, 213 };

static int P(int v) { return theme_px(v); }

/* 上屏「编码 · 码率」一律来自流内真值（台单里没有这两个字段了）：
 * 起播前没有值，那就只画分组路径；读不到就不画，不编数字。 */
static void now_tech(unsigned char *codec, int *kbps)
{
    *codec = fr_codec_from_name(au_codec_name());
    *kbps  = au_stream_kbps();
}

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---------- 滚动兜底（跑马灯） ----------
 * 字数多到连折行都放不下时（上屏台名 / 流内标题 / 下屏选中行），别留个省略号，
 * 让那一行慢慢横向滚。相位按「这段文字」记：文字一换就回到开头，否则换台后
 * 上一段剩下的位移会带到新台上。速度 30 ms/px（24px 字约 33 px/s，一字 ≈0.8 s）。 */
typedef struct {
    char    key[192];
    int64_t t0;
} marq;

static int marq_off(marq *m, const char *text, int ms_per_px)
{
    int64_t now = mono_ms();
    if (strcmp(m->key, text) != 0) {
        snprintf(m->key, sizeof m->key, "%s", text);
        m->t0 = now;
        return 0;
    }
    int64_t d = now - m->t0;
    if (d < 0)
        d = 0;
    return (int)(d / ms_per_px);
}

static marq M_NAME, M_ICY, M_CRUMB;
static marq M_ROW[16];   /* 下屏每一行各一份相位（多行同时滚时不能互踩 key） */

/* 上一帧哪块屏有字在滚：app.c 靠它把该屏持续标脏。渲染循环是「谁脏画谁」，
 * 不标脏跑马灯就只有第一帧。这里只记绘制事实，不改 app 状态。 */
static int g_anim[2];   /* [0] = 上屏，[1] = 下屏 */

int pages_need_anim(int role)
{
    return g_anim[role == FR_ROLE_TOP ? 0 : 1];
}

/* ---------- 文本小工具 ---------- */

/* 失败原因：audio.c 只记类别（中文原文只进日志），这里翻成当前语言。
 * 类别认不出来就返回空串，调用方退回 au_reason() 原文。 */
static int rsn_msg(int kind)
{
    switch (kind) {
    case FR_RSN_TIMEOUT:    return S_RSN_TIMEOUT;
    case FR_RSN_URL:        return S_RSN_URL;
    case FR_RSN_DECODE:     return S_RSN_DECODE;
    case FR_RSN_STREAM_END: return S_RSN_STREAM_END;
    default:                return S_N;          /* 空串 */
    }
}

static const char *state_word(fr_au_state st, uint32_t *col)
{
    switch (st) {
    case FR_AU_PLAYING:    *col = C_ACCENT; return T(S_PLAYING);
    case FR_AU_CONNECTING: *col = C_FG; return T(S_CONNECTING);
    case FR_AU_FAILED:     *col = C_FG;     return T(S_FAILED);
    default:               *col = C_FG_DIM; return T(S_IDLE);
    }
}

static void clock_str(char *buf, int cap)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    snprintf(buf, cap, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

/* ---------- 上屏：一台收音机的刻度窗 ---------- */

/* 序号在切台时已经算好（actions.c group_pos），这里只读 */
static int now_index_of(const fr_state *s, int *total)
{
    *total = s->now_cnt;
    return s->now_pos;
}

/* ---------- 上屏：面板 ---------- */

/* 顶栏三件：信号（左）· 时间（中）· 电池（右）。
 * 信号读 /proc/net/wireless 的 level(dBm)，电池读 /sys/class/power_supply，
 * 两样都是系统自己在用的口径（实测见 platform/wifi.c、platform/battery.h）。
 * 读不到就画空格/不画，不编数字。 */

static void draw_signal(fr_canvas *c, int x, int y_base)
{
    static const int hh[4] = { 7, 11, 15, 19 };
    int dbm = fr_wifi_dbm();
    int up = fr_wifi_up();
    int n = 0;
    if (up && dbm < 0)
        /* 分档门槛。满格线压低一点，否则近距离永远满格、稍远就在 3↔4 格之间闪。
         * 数值来自 wifi.c 的 5 点中位，这里只管分档，不要再加平滑（两处各一半就是双重滞后）。 */
        n = dbm >= -52 ? 4 : dbm >= -64 ? 3 : dbm >= -75 ? 2 : dbm >= -85 ? 1 : 0;
    int bw = P(6);
    for (int i = 0; i < 4; i++) {
        int bx = x + i * P(9);
        int h = P(hh[i]);
        int top = y_base - h;
        if (i < n) {
            cv_fill(c, bx, top, bw, h, C_FG);
        } else {
            cv_fill(c, bx, top, bw, 1, C_LINE);
            cv_fill(c, bx, y_base - 1, bw, 1, C_LINE);
            cv_fill(c, bx, top, 1, h, C_LINE);
            cv_fill(c, bx + bw - 1, top, 1, h, C_LINE);
        }
    }
    /* wlan0 没 up（没连上/没 IP）：格全空，右侧一个 ×，
     * 把"断了"和"连着但信号弱"这两件事分开——只给空格会被当成信号差。 */
    if (!up)
        tx_draw(c, x + 4 * P(9) + P(2), y_base - P(15), P(22), "×", TH.f_small, C_FG_DIM);
}

static void draw_battery(fr_canvas *c, int x, int y)
{
    int pct = fr_bat_percent();
    if (pct < 0)
        return;                       /* 读不到就不画 */
    int bw = P(36), bh = P(18);
    cv_fill(c, x, y, bw, 1, C_FG);
    cv_fill(c, x, y + bh - 1, bw, 1, C_FG);
    cv_fill(c, x, y, 1, bh, C_FG);
    cv_fill(c, x + bw - 1, y, 1, bh, C_FG);
    cv_fill(c, x + bw + P(1), y + P(5), P(3), bh - P(10), C_FG);   /* 正极凸点 */

    int on = (pct + 19) / 20;         /* 5 段，每段 20% */
    for (int i = 0; i < 5; i++) {
        int sx = x + P(4) + i * P(7);
        if (i < on)
            cv_fill(c, sx, y + P(4), P(5), bh - P(8), C_FG);
    }
    /* 不再写百分比数字：五段刻度本身就够读，顶栏留给时间和信号 */
}

/* 音量刻度：20 格，一格 = 5%，与系统音量键的步进一一对应，按一下正好亮一格。
 * 系统一档就是 5%，全量程 0..100 共 20 档。 */
#define LED_N 20
#define LED_SW P(12)
#define LED_GAP P(3)
#define LED_SH P(22)
#define LED_BD P(2)

static void draw_led(fr_canvas *c, int x, int y, int on_n)
{
    int sw = LED_SW, sh = LED_SH, gap = LED_GAP, bd = LED_BD;
    for (int i = 0; i < LED_N; i++) {
        int bx = x + i * (sw + gap);
        if (i < on_n) {
            cv_fill(c, bx, y, sw, sh, C_ACCENT);
        } else {
            cv_fill(c, bx, y, sw, bd, C_LINE);
            cv_fill(c, bx, y + sh - bd, sw, bd, C_LINE);
            cv_fill(c, bx, y, bd, sh, C_LINE);
            cv_fill(c, bx + sw - bd, y, bd, sh, C_LINE);
        }
    }
}

/* 流内标题的"占位值"过滤：mpv 在没有元数据时会拿文件名顶上（日志里 index.m3u8 /
 * 905.m3u8 / stream / icecast.audio 全是这么来的），有的台直接把台名当标题发
 * （Univox 发 RADIO-UNIVOX）。这些都不是"正在播什么"，一律当没有、画 —。
 * 判定放在 page 层，因为只有这里知道当前台叫什么。 */
static int title_is_placeholder(const char *t, const fr_state *s)
{
    static const char *exts[] = { ".m3u8", ".m3u", ".mp3", ".aac", ".aacp", ".pls", ".ts" };
    static const char *bare[] = { "stream", "index", "icecast.audio", "live" };
    if (!t || !*t)
        return 1;
    if (s->now_name[0] && strcmp(t, s->now_name) == 0)
        return 1;
    for (size_t i = 0; i < sizeof bare / sizeof bare[0]; i++)
        if (strcasecmp(t, bare[i]) == 0)
            return 1;
    size_t n = strlen(t);
    for (size_t i = 0; i < sizeof exts / sizeof exts[0]; i++) {
        size_t e = strlen(exts[i]);
        if (n > e && strcasecmp(t + n - e, exts[i]) == 0)
            return 1;
    }
    return 0;
}

/* 音量图标：字体里没有喇叭字形（fusion-pixel 只到基本符号，实测渲染成豆腐块），
 * 只能用方块拼。5 块：后块 + 号角两级 + 声波两道；0 档在右侧补一个 ×。
 * 尺寸全走 P()，1024 屏自动等比放大。 */
static void draw_speaker(fr_canvas *c, int x, int cy, int mute)
{
    cv_fill(c, x, cy - P(4), P(7), P(9), C_FG);            /* 后块 */
    cv_fill(c, x + P(7), cy - P(6), P(4), P(13), C_FG);    /* 号角第一级 */
    cv_fill(c, x + P(11), cy - P(10), P(4), P(21), C_FG);  /* 号角第二级（张开） */
    cv_fill(c, x + P(18), cy - P(4), P(2), P(9), C_FG);    /* 内侧声波 */
    cv_fill(c, x + P(21), cy - P(7), P(2), P(15), C_FG);   /* 外侧声波 */
    if (mute)
        tx_draw(c, x + P(25), cy - P(11), P(30), "×", TH.f_small, C_FG_DIM);
}

/* ---------- 字迹几何（全界面唯一口径） ----------
 * 按 640 屏逐像素量过：24px 字墨迹占字格 y+4..y+25（22 行），36px 占 y+6..y+38（33 行）。
 * 墨迹中线在字格顶 +0.6×px，而字格中心是 +0.5×px，所以「按字格居中」一律偏低 px/10。
 * 所有要在条带里竖直居中的文字与自绘图标（暂停竖条、音量刻度）都必须走下面四式，
 * 不要各写一套 (h - tx_line_height)/2 或手调 -2px。 */
static int ink_top_off(int px) { return px / 6; }               /* 24→4、36→6 */
static int ink_h(int px) { return px * 22 / 24; }               /* 24→22、36→33 */
static int ink_mid(int px) { return ink_top_off(px) + ink_h(px) / 2; }  /* 24→15、36→22 */
/* 让 px 号字的墨迹在 [top, top+h) 这条带里居中，返回 tx_draw 的行顶 */
static int ink_y(int top, int h, int px) { return top + h / 2 - ink_mid(px); }

/* 暂停图标：两个竖块自绘，返回总宽。
 * 不用字体的 "II"——那在本字体里是两个字母 I 的竖笔，间距一拉开就读成罗马数字 Ⅱ。
 * 竖条高度取 px-8，**块的垂直中线 = 同号字墨迹中线**（不是字格中线，见上文字迹几何）。 */
static int draw_pause_bars(fr_canvas *c, int x, int ytop, int px, uint32_t col)
{
    int bw = (px + 2) / 5;                     /* 24px → 5 */
    int bh = px - 8;                           /* 24px → 16 */
    int gap = bw;
    int top = ytop + ink_mid(px) - bh / 2;     /* 24px → +7 */
    cv_fill(c, x, top, bw, bh, col);
    cv_fill(c, x + bw + gap, top, bw, bh, col);
    return bw * 2 + gap;
}

/* 滚动速度与字号成反比：基准 24px 字 30 ms 移 1 px，即 720/px
 * （24 → 30、36 → 20、60 → 12）。固定 ms/px 会让大屏上的字相对字宽越走越慢。 */
static int scroll_ms(int px) { return px > 0 ? 720 / px : 30; }

static void draw_top(fr_state *s, fr_canvas *c)
{
    cv_clear(c, C_BG);
    int pad = P(24);
    int w = c->w;
    fr_au_state st = s->demo ? FR_AU_PLAYING : au_state();

    /* 顶栏：信号（左）· 时间（中）· 电池（右），三样底边落在同一条基线。
     * 文字墨迹底 ≈ 基线 = 行顶 + 字号（tx_draw 内部 base = y + px），所以时间行的行顶压在
     * base - f_body；信号柱与电池框同样以 base 为底，三样才在同一条线上。
     * base 按条带算，(H + f_body)/2：640 屏 = (68+24)/2 = 46，1024 屏 = (108+36)/2 = 72。
     * 不要写死数字，写死只在一档分辨率上居中。 */
    const int base = (P(68) + TH.f_body) / 2;
    draw_signal(c, pad, base);
    char clk[16];
    clock_str(clk, sizeof clk);
    tx_draw_center(c, 0, base - TH.f_body, w, clk, TH.f_body, C_FG);
    draw_battery(c, w - pad - P(40), base - P(18));
    cv_fill(c, 0, P(68), w, P(2), C_LINE);

    /* 这里没有铭牌：上屏不放英文标签，只留时间、台名、分组/编码、流内标题、音量。 */

    /* 内容区 = 两条横线之间 [P(70), P(400)]，整块（台名 / 路径 / 节目名 / 音量）
     * 按**墨迹高度**垂直居中：先写死墨迹间距（段间 20、组到音量 56），
     * 纵向余额由算式平分。不要写死各个 y——那样块头块尾留白不等，整块会往上吊。 */
    const int bt = P(70), bb = P(400);
    const int gap = P(20);
    const int group = ink_h(TH.f_huge) + gap + ink_h(TH.f_small) + gap + ink_h(TH.f_body);
    const int vgap = P(56);
    const int volh = TH.f_body;                /* 音量行墨迹高 ≈ 字高（喇叭 + 刻度 + 百分比） */
    int m = (bb - bt - group - volh - vgap) / 2;
    if (m < P(10))
        m = P(10);
    const int iy = bt + m;                     /* 台名墨迹顶 */
    const int y_name = iy - ink_top_off(TH.f_huge);
    const int y_meta = iy + ink_h(TH.f_huge) + gap - ink_top_off(TH.f_small);
    const int y_icy = iy + ink_h(TH.f_huge) + gap + ink_h(TH.f_small) + gap - ink_top_off(TH.f_body);
    const int y_vol = iy + group + vgap;       /* 音量行的墨迹顶（刻度块也从这里起） */

    /* 台名右侧是这台在所属分类里排第几。序号与台名**墨迹同一中线**，
     * 不要按序号自己的字格摆——会看着像掉下去一行。 */
    const char *name = s->now_url[0] ? s->now_name : T(S_NOSTATION);
    int total = 0, idx = now_index_of(s, &total);
    char ord[32] = "";
    if (idx > 0)
        snprintf(ord, sizeof ord, "%d / %d", idx, total);
    else if (total > 0)
        snprintf(ord, sizeof ord, "-- / %d", total);
    int ordw = ord[0] ? P(104) : 0;
    if (ord[0])
        tx_draw(c, w - pad - tx_width(ord, TH.f_small),
                iy + ink_h(TH.f_huge) / 2 - ink_mid(TH.f_small), P(140), ord, TH.f_small,
                C_FG);      /* 序号是「这台在这一类里第几」，扫列表要读，不许压成说明色 */
    {
        /* 台名一律用 f_huge（snap_font(theme_px(36))：640 屏 36px / 1024 屏 60px）：
         * 一行放得下就一行，放不下就横滚，不降字号折两行——两级字号切换会让扫列表时字号乱跳。 */
        int namew = w - pad * 2 - ordw - P(12);
        uint32_t ncol = s->now_url[0] ? C_FG : C_FG_DIM;
        if (tx_width(name, TH.f_huge) <= namew)
            tx_draw(c, pad, y_name, namew, name, TH.f_huge, ncol);
        else {
            tx_draw_scroll(c, pad, y_name, namew, name, TH.f_huge,
                           marq_off(&M_NAME, name, scroll_ms(TH.f_huge)), ncol);
            g_anim[0] = 1;
        }
    }

    /* 次级：分组路径 · 编码 · 码率（后两项来自流内，起播前没有就只画路径） */
    char meta[192] = "";
    if (s->now_url[0]) {
        unsigned char codec;
        int kbps;
        now_tech(&codec, &kbps);
        char br[48] = "";
        const char *cn = (codec != FR_CODEC_OTHER && codec != FR_CODEC_UNKNOWN)
                             ? fr_codec_name(codec) : NULL;
        if (kbps && cn)
            snprintf(br, sizeof br, " · %s · %d kbps", cn, kbps);
        else if (cn)
            snprintf(br, sizeof br, " · %s", cn);
        else if (kbps)
            snprintf(br, sizeof br, " · %d kbps", kbps);
        snprintf(meta, sizeof meta, "%s%s", s->now_sub, br);
    } else {
        snprintf(meta, sizeof meta, "%s", T(S_PICK_ONE));
    }
    /* 分组路径 · 编码 · 码率用 C_FG 不用 C_FG_DIM：这三样是这台台的真实信息
     * （编码与码率还是从流里现读的），压到 3.9:1 的说明色在苔原上基本读不出来。
     * 层次靠字号（24 vs 台名 36）分，不靠把字调淡。 */
    tx_draw(c, pad, y_meta, w - pad * 2, meta, TH.f_small, C_FG);

    /* 流内标题：不加英文标签，只占一行（P(198)），超出就横滚、不折行。
     * 和台名同一条口径：折行会让行数随标题长度跳，一整块版面跟着上下浮。 */
    const char *icy = s->demo ? s->demo_title : au_title();
    if (!title_is_placeholder(icy, s)) {
        if (!tx_need_scroll(icy, TH.f_body, w - pad * 2, 1))
            tx_draw(c, pad, y_icy, w - pad * 2, icy, TH.f_body, C_FG);
        else {
            tx_draw_scroll(c, pad, y_icy, w - pad * 2, icy, TH.f_body,
                           marq_off(&M_ICY, icy, scroll_ms(TH.f_body)), C_FG);
            g_anim[0] = 1;
        }
    } else
        tx_draw(c, pad, y_icy, w - pad * 2, "—", TH.f_body, C_LINE);

    /* 音量：喇叭图标 + 20 格刻度 + 百分比（一格 = 系统一档 5%）。
     * 喇叭比三个字母窄，所以 LED 起点在 pad + P(44)。
     * 三样共用一条墨迹中线：刻度块与百分比墨迹都从「墨迹顶」起、占 ink_h 高，
     * 所以喇叭也以 ink_h/2 为心（取 -1 让最高的那块以 cy+0.5 为心时正好落在中线）。 */
    const int vol_cy = y_vol + (ink_h(TH.f_body) - 1) / 2;
    draw_speaker(c, pad, vol_cy, s->vol == 0);
    {
        int shown = fr_vol_shown(s->vol);       /* 吸附到 20 档，不复述量化零头 */
        int seg = shown / 5;                    /* 一档一格 */
        if (seg > LED_N) seg = LED_N;
        if (s->vol > 0 && seg == 0) seg = 1;    /* 有声音至少亮一格 */
        draw_led(c, pad + P(44), y_vol, seg);
        char vb[16];
        snprintf(vb, sizeof vb, "%d%%", shown);
        tx_draw(c, pad + P(44) + LED_N * (LED_SW + LED_GAP) + P(10),
                y_vol - ink_top_off(TH.f_small), P(84), vb, TH.f_small, C_FG);
        /* 百分比与刻度同一行：左边 20 格是主色，右边数字压成说明色就成了「一格亮、字淡」，
         * 而且调音量本来就是要看这个数。整行同档。 */
    }

    cv_fill(c, 0, P(400), w, P(2), C_LINE);

    /* 底栏是 P(400)..屏底 的条带，状态行按**墨迹**在里面垂直居中（640 屏 = 425）。
     * 暂停竖条也传这个 y，块心才和字迹同一条线。不要按字格算（会低 3 px）。 */
    const int sby = ink_y(P(400), P(80), TH.f_body);

    /* 右下角只放一个一次性定时（两者互斥，最多一个非 0），必须写清是哪一种：
     * 「关机 04:37」会关机，「退出 04:37」只回菜单。都写「定时」时分不出这次会不会关机。
     * deadline 为 0（刚取消 / 刚触发）一律不画，别让一行残影留在屏上。
     * 先算定时再画状态行：状态行的可用宽度要扣掉它的实宽，否则长状态词会撞过去；
     * 两处同一条基线 sby。 */
    int tmin = 0;
    int64_t tdl = 0;
    const char *tpre = "";
    /* 两种定时都写主色：它们都是「到点会动手」的提醒，退出原来用 C_FG_DIM，
     * 在苔原上 3.9:1 基本看不见，跟关机一个亮一个淡还会让人以为是两种不同等级的事。
     * 真正要分的是「关机」和「退出」这两个词，已经写在 tpre 里。 */
    uint32_t tcol = C_ACCENT;
    if (s->power_min > 0 && s->power_deadline > 0) {
        tmin = s->power_min;
        tdl = s->power_deadline;
        tpre = T(S_TIMER_PRE_OFF);
    } else if (s->timer_min > 0 && s->timer_deadline > 0) {
        tmin = s->timer_min;
        tdl = s->timer_deadline;
        tpre = T(S_TIMER_PRE_EXIT);
    }
    char tm[40] = "";
    int tbw = 0;
    if (tmin > 0) {
        int64_t left = tdl - mono_ms();
        if (left < 0)
            left = 0;
        snprintf(tm, sizeof tm, "%s %02d:%02d", tpre, (int)(left / 60000), (int)(left / 1000) % 60);
        tbw = tx_width(tm, TH.f_small);
    }

    /* 底行：状态词（唯一状态位）。连接中给秒数，慢台（跨境 HLS 6–9 s）才看得出还在动；
     * 失败给具体原因而不是笼统的"播放异常"。下屏只留"怎么办"（见 draw_hint）。
     *
     * 用色只按「有没有台在手 / 活不活动」分三档，不按状态一档一色：
     * 主色 = 正在播；正文色 = 有台但不活动（暂停 / 缓冲 / 连接 / 失败，靠
     * ▶ ‖ … × 与文案区分）；次要色 = 还没选台。
     * 反例（改过，别回去）：把暂停/缓冲/连接压到 C_FG_DIM 只有 3.9:1，苔原与夜视低于
     * WCAG AA，屏上像禁用；失败却用 C_FG，在夜视/深海/石墨比播放中的主色还亮，
     * 正常播放发灰、出错才亮，顺序读反。
     * 苔原主题的主色与正文色同值（0x141F14），那一套里「播放中」与「失败」同色，
     * 靠 ▶ / × 区分——单色系配色本身决定的，不用为它另造颜色。 */
    uint32_t scol;
    const char *sw = state_word(st, &scol);
    char stbuf[64];
    int pause_icon = 0;
    if (s->paused) {
        sw = T(S_PAUSED);           /* 两个竖条由 draw_pause_bars 画，不用字体 II */
        scol = C_FG;
        pause_icon = 1;
    } else if (st == FR_AU_PLAYING && s->now_url[0] && au_buffering()) {
        /* CDN 挂住的第一时间就改口：mpv 说在等缓存，就不再声称「播放中」。
         * 之后 5 s 兜底会判重连或断流（data/audio.c 的 STALL_MS）。 */
        sw = T(S_BUFFERING);
        scol = C_FG;
    } else if (st == FR_AU_CONNECTING && s->now_url[0]) {
        int ws = au_wait_sec();
        if (ws > 0)
            snprintf(stbuf, sizeof stbuf, T(S_FMT_CONN_SEC), ws);
        else
            snprintf(stbuf, sizeof stbuf, "%s", T(S_CONNECTING));
        sw = stbuf;
        scol = C_FG;
    } else if (st == FR_AU_FAILED && s->now_url[0]) {
        /* 失败原因按流内报的类别翻（audio.c 只存类别，中文原文留给日志） */
        const char *why = T(rsn_msg(au_reason_kind()));
        if (!why[0])
            why = au_reason()[0] ? au_reason() : T(S_RSN_UNKNOWN);
        snprintf(stbuf, sizeof stbuf, "× %s", why);
        sw = stbuf;
        scol = C_FG;
    }
    int stx = pad;
    if (pause_icon)
        stx = pad + draw_pause_bars(c, pad, sby, TH.f_body, scol) + P(12);
    int stw = w - pad * 2 - (stx - pad) - (tbw > 0 ? tbw + P(16) : 0);
    tx_draw(c, stx, sby, stw, sw, TH.f_body, scol);
    if (tbw > 0)
        tx_draw(c, w - pad - tbw, sby, tbw + P(4), tm, TH.f_small, tcol);
}

/* ---------- 下屏：tab / 面包屑 / 列表 / 提示 ---------- */

static void draw_tabbar(fr_state *s, fr_canvas *c)
{
    const char *names[FR_TAB_N] = { T(S_TAB_STATIONS), T(S_TAB_FAV), T(S_TAB_RECENT) };
    int y = 0, h = L.tab_h, w3 = c->w / 3;
    L.tab_w3 = w3;
    cv_fill(c, 0, y, c->w, h, C_BG_ALT);
    for (int i = 0; i < FR_TAB_N; i++) {
        int x = i * w3;
        int active = (int)s->tab == i;
        /* 三格同底，选中只靠底部下划线 + 亮字。选中格整块换底色的话，
           切 tab 时一块色补丁在跳。 */
        if (active)
            cv_fill(c, x + P(24), y + h - P(3), w3 - P(48), P(3), C_ACCENT);
        tx_draw_center(c, x, ink_y(y, h, TH.f_body), w3, names[i], TH.f_body,
                       active ? C_FG : C_FG_DIM);
    }
    cv_hline(c, 0, y + h - 1, c->w, C_LINE);
}

static void draw_crumb(fr_state *s, fr_canvas *c)
{
    char buf[512];
    int y = L.tab_h;

    rows_crumb(s, buf, sizeof buf);

    /* 右边那个计数先算出来：英文「10 ITEMS」比中文「10 项」宽一截，
     * 给固定预算就会截成「10 ITE…」。按实宽让位，面包屑的可用宽随之收窄。 */
    char cnt[32] = "";
    int total = rows_count(s);
    if (rows_is_station(s) && total)
        snprintf(cnt, sizeof cnt, T(S_FMT_N_STN), total);
    else if (total)
        snprintf(cnt, sizeof cnt, T(S_FMT_N_ITEM), total);

    int cy = ink_y(y, L.crumb_h, TH.f_small);
    int cntw = cnt[0] ? tx_width(cnt, TH.f_small) : 0;
    int avail = c->w - P(16) - (cntw ? cntw + P(16) : 0) - P(16);
    /* 面包屑也会超宽（5 级组名一层比一层长）：按「只要超出就滚动」的同一口径横滚。
     * 不要用 tx_draw 硬截——右边被切掉就是路径显示不全。 */
    if (tx_width(buf, TH.f_small) <= avail)
        tx_draw(c, P(16), cy, avail, buf, TH.f_small, C_FG_DIM);
    else {
        tx_draw_scroll(c, P(16), cy, avail, buf, TH.f_small,
                       marq_off(&M_CRUMB, buf, scroll_ms(TH.f_small)), C_FG_DIM);
        g_anim[1] = 1;
    }

    if (cnt[0])
        tx_draw(c, c->w - P(16) - cntw, cy, cntw + P(8), cnt, TH.f_small, C_FG_DIM);
}

static void draw_list(fr_state *s, fr_canvas *c)
{    int view = rows_view(s);
    int total = rows_count(s);
    int rows = L.rows;

    if (total <= 0) {
        const char *hint = rows_empty_hint(s);
        tx_draw(c, P(16), L.list_y + P(30), c->w - P(32), hint, TH.f_body, C_FG_DIM);
        return;
    }

    if (s->scr[view] > total - rows)
        s->scr[view] = total - rows > 0 ? total - rows : 0;
    if (s->scr[view] < 0)
        s->scr[view] = 0;

    fr_row r[16];
    int n = rows_build(s, r, s->scr[view], rows > 16 ? 16 : rows);
    for (int i = 0; i < n; i++) {
        int idx = s->scr[view] + i;
        int y = L.list_y + i * L.row_h;
        int sel = (idx == s->cur[view]);
        uint32_t fg = sel ? C_ON_ACCENT : C_FG;

        if (sel)
            cv_fill(c, 0, y, c->w, L.row_h, C_ACCENT);

        /* 正在播的那台，左侧一条短线（选中行不画，避免和底色打架） */
        int playing = r[i].url && s->now_url[0] && !strcmp(r[i].url, s->now_url);
        if (playing && !sel)
            cv_fill(c, 0, y + P(10), P(4), L.row_h - P(20), C_ACCENT);
        if (playing && sel)
            cv_fill(c, 0, y + P(10), P(4), L.row_h - P(20), C_ON_ACCENT);

        /* 右侧那列（播放标记 / 码率 / 台数 / 地区）先算出来，
         * 名字再去抢剩下的宽度——不然固定的 96px 会把长台名白白挤掉。
         * 按行判断而不是按视图：台单里组行和台行本来就混在同一层。 */
        char right[48] = "";
        int pause_mark = 0;
        if (r[i].is_group) {
            snprintf(right, sizeof right, T(S_FMT_N_STN), r[i].kids);
        } else if (r[i].url) {
            if (playing) {
                /* 跟场台的状态标记与上屏底行同一套词：▶ 播放 / … 连接 / 暂停 / × 失败。
                 * 失败时原来还画 ▶，看着像还在播，所以换成 ×。
                 * 暂停改自绘两个竖条——字体的 "II" 会被读成罗马数字 2。 */
                fr_au_state pst = s->demo ? FR_AU_PLAYING : au_state();
                if (s->paused)
                    pause_mark = 1;
                else if (pst == FR_AU_FAILED)
                    snprintf(right, sizeof right, "×");
                else if (pst == FR_AU_CONNECTING || au_buffering())
                    snprintf(right, sizeof right, "…");
                else
                    snprintf(right, sizeof right, "▶");
            }
        } else if (r[i].sub && r[i].sub[0]) {
            snprintf(right, sizeof right, "%s", r[i].sub);
        }
        /* 右列统一 f_small：f_tiny(12px) 只给按键测试台，主界面用它太小，
         * 台数、码率、播放标记读不清。 */
        int rw = 0;
        int pw = ((TH.f_small + 2) / 5) * 3;   /* 竖条总宽 = 块宽 ×2 + 间距，随字号缩 */
        if (pause_mark)
            rw = pw + P(10);
        else if (right[0])
            rw = tx_width(right, TH.f_small) + P(10);
        /* 右列的播放标记别压成说明色：未选中行也只有这几个符号能告诉你
         * 「这台正在插播 / 这台挂了 / 这台在缓冲」，3.9:1 的淡色在苔原上扫不出来。
         * 右列只有真有状态的行才画（right[0] 为空就整块不画），所以九行不会花。 */
        if (pause_mark)
            draw_pause_bars(c, c->w - P(16) - pw, ink_y(y, L.row_h, TH.f_small),
                            TH.f_small, sel ? C_ON_ACCENT : C_FG);
        else if (right[0])
            tx_draw(c, c->w - P(16) - tx_width(right, TH.f_small),
                    ink_y(y, L.row_h, TH.f_small), rw + P(16), right,
                    TH.f_small, sel ? C_ON_ACCENT : C_FG);

        /* 组行不加任何符号：右列本来就有「N 台」，
         * 底部提示也会随选中项变成「A 进入」。试过两种装饰都被否掉了——
         * 空心方框像缺字豆腐块、名字后面挂「/」像文件路径，不如不加。 */
        int tx = P(16);
        int namew = c->w - tx - rw - P(8);
        /* 已收藏的台：名字后面挂一个星号。右列放的是播放态，塞不下，挂在名字尾部。
         * 「收藏」页里本来全是收藏，再挂星号是废话，所以那个视图不画。 */
        char nbuf[300];
        const char *nm = r[i].name;
        if (view != V_FAV && r[i].url && store_find(s->fav, s->nfav, r[i].url) >= 0) {
            snprintf(nbuf, sizeof nbuf, "%s *", r[i].name);
            nm = nbuf;
        }
        /* 台名只占一行，放不下就横滚，不折行——折行会让同一列表里的行高观感不齐，
         * 单行 + 行高 40 一屏能放 9 台。行内垂直居中：实测墨迹在字格里天然偏下
         * （640 差 2px、1024 差 1.5px），按字格算居中会看着往下沉，统一上移 2px；
         * 名字、横滚、右列文字与暂停竖条必须同一条偏移，否则一行里三样高度不齐。 */
        int ny = ink_y(y, L.row_h, TH.f_body);
        if (tx_width(nm, TH.f_body) <= namew)
            tx_draw(c, tx, ny, namew, nm, TH.f_body, fg);
        else {
            /* 相位必须按行分开存（M_ROW[i]）：共用一个相位时每行都会改 key，谁也滚不起来。 */
            tx_draw_scroll(c, tx, ny, namew, nm, TH.f_body,
                           marq_off(&M_ROW[i], nm, scroll_ms(TH.f_body)), fg);
            g_anim[1] = 1;
        }
    }
}

/* 提示行排版：段与段之间用「·」分隔，间距按**墨迹**算、两侧固定 gap。
 * 不能直接画一整串「A 播放 · Y 暂停 …」：fusion-pixel 里 `·` 是整字宽字形
 * （字身自带左右 bearing 各近半个字），串在字符串里两侧各空近一个字，宽窄不匀。
 * 放不下就退回单串交给 tx_draw（自己补省略号），不缩字号。 */
static void hint_segs(fr_canvas *c, int x, int y, int w, const char *const *seg, int n,
                      int px, uint32_t col, int center)
{
    int dotw = tx_width_ink("·", px);
    /* 点两侧的留白必须**大于**串内那个空格的墨迹（640 实测空格 14 px）：
     * 给 12 时点比空格还挤，读起来像「A 播放·Y 暂停」。P(20) 才看得出是分段。 */
    int gap = P(20);
    int total = (n - 1) * (dotw + 2 * gap);
    for (int i = 0; i < n; i++)
        total += tx_width_ink(seg[i], px);

    if (total > w) {
        char buf[192];
        size_t cap = sizeof buf, off = 0;
        for (int i = 0; i < n && cap > 8; i++) {
            int k = snprintf(buf + off, cap, "%s%s", i ? " · " : "", seg[i]);
            if (k < 0) break;
            off += (size_t)k;
            cap -= (size_t)k;
        }
        tx_draw(c, x, y, w, buf, px, col);
        return;
    }

    int cx = x;
    /* 第一段的墨迹左界补回首字左 bearing：列表行名、面包屑都是 tx_draw 按**笔位**
     * 对齐的，墨迹实际落在 x+bearing；这里若把 x 当墨迹左界，整行会比上面
     * 几行再往左 2–4 px。 */
    int l0 = 0, r0 = 0;
    tx_ink_bounds(seg[0], px, &l0, &r0);
    cx += l0;
    /* center=1：整行在 [x-P(16), 屏右-P(16)] 里居中，用于列表的提示行——
     * 它自成一档条带、上面还有分隔线，贴左只剩右边一大片空。
     * 菜单那条传 0 仍贴左，要和菜单行同一个左边距。 */
    if (center) cx += (w - total) / 2;
    for (int i = 0; i < n; i++) {
        tx_draw_ink_left(c, cx, y, seg[i], px, col);
        cx += tx_width_ink(seg[i], px);
        if (i + 1 < n) {
            /* 「·」也按墨迹左对齐：用 tx_draw_center 且 w 只给墨迹宽时会被夹到 x 上，
             * 结果点距前段过远、距后段几乎贴住。 */
            tx_draw_ink_left(c, cx + gap, y, "·", px, col);
            cx += 2 * gap + dotw;
        }
    }
}

static void draw_hint(fr_state *s, fr_canvas *c)
{
    int y = L.list_y + L.rows * L.row_h;
    cv_hline(c, 0, y, c->w, C_LINE);
    int hy = ink_y(y, L.hint_h, TH.f_small);
    int w = c->w - P(32);
    /* toast 是一句话、不是键位串，照单串画（同一档条带，同样居中） */
    if (s->toast[0] && mono_ms() < s->toast_until) {
        tx_draw_center(c, P(16), hy, w, s->toast, TH.f_small, C_ACCENT);
        return;
    }
    /* 失败只说"怎么办"：原因在上屏底行，这里不重复第二遍。
     * 用色与上屏底行同一档（C_FG = 有台但不活动），同一件事屏上两处不许一深一浅 */
    if (au_state() == FR_AU_FAILED && s->now_url[0]) {
        const char *fail[] = { T(S_H_NOLINK), T(S_H_RETRY), T(S_H_OTHER) };
        hint_segs(c, P(16), hy, w, fail, 3, TH.f_small, C_FG, 1);
        return;
    }
    const char *live[] = { T(S_H_PLAY), T(S_H_PAUSE), T(S_H_FAV), T(S_H_BACK) };
    const char *grp[] = { T(S_H_ENTER), T(S_H_BACK) };
    fr_row cur;
    int have = rows_cur_row(s, &cur) == 0;
    if (have && cur.is_group) {
        hint_segs(c, P(16), hy, w, grp, 2, TH.f_small, C_FG_DIM, 1);
    } else if ((have && cur.url) || rows_is_station(s)) {
        hint_segs(c, P(16), hy, w, live, 4, TH.f_small, C_FG_DIM, 1);
    } else {
        hint_segs(c, P(16), hy, w, grp, 2, TH.f_small, C_FG_DIM, 1);
    }
}

/* 定时行的值：设了就写「还剩多少」（12:34 后），不设就是「关」。
 * 只写「15 分钟」时设完屏幕一动不动，看不出定时到底在不在跑。 */
static const char *timer_left_label(int v, int64_t deadline, char *buf, int cap)
{
    if (v <= 0)
        snprintf(buf, cap, "%s", T(S_OFF));
    else if (deadline > 0) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        int64_t now = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        int64_t left = deadline - now;
        if (left < 0) left = 0;
        int sec = (int)(left / 1000);
        snprintf(buf, cap, T(S_FMT_LEFT), sec / 60, sec % 60);
    } else
        snprintf(buf, cap, T(S_FMT_MIN), v);
    return buf;
}

static void draw_menu(fr_state *s, fr_canvas *c)
{
    /* 菜单页 = 和「电台」页**同一张骨架**：
     *   0..tab_h         tab 条（C_BG_ALT + 底部 3px C_ACCENT 下划线 + 居中亮字），这里写「设置」
     *   tab_h..+crumb_h  面包屑条（左「设置 · N 项」，和列表的路径条同高同字号）
     *   head..           行块，行高 P(40)、左边距 P(16)、右列 P(16)、选中整条 C_ACCENT
     *   底部 P(34)       提示行，上方一条 C_LINE（列表提示行也有这条线）
     * 整页与列表同一套节奏，切列表/菜单不会觉得换了版式。
     * 项数少于满屏时底部留白属正常列表收尾，不要为填满去抬行高。 */
    int n = MI_N ? MI_N : 1;
    int rowh = P(40);
    int tab_h = L.tab_h ? L.tab_h : P(52);
    int crumb_h = L.crumb_h ? L.crumb_h : P(34);
    int head = tab_h + crumb_h;
    int hint_h = P(34);
    int mw = c->w;
    int mx = 0;
    int my = 0;
    L.mx = mx; L.my = my; L.mw = mw; L.mrow_h = rowh; L.mrow_n = n; L.mhead = head;

    cv_clear(c, C_BG);
    /* 顶部 tab 条：和列表同一个底、同一条下划线、字同样居中（菜单只有一格，整条都是「选中」）。
     * 下划线宽度跟列表一样**只比字宽一圈**，不要拉满整条——拉满会变成一条分隔线。 */
    cv_fill(c, mx, 0, mw, tab_h, C_BG_ALT);
    {
        /* 下划线宽度按**墨迹**算（`tx_width` 是字格、含左右 bearing），
         * 否则左右留白不对称，看着字偏左。 */
        int uw = tx_width_ink(T(S_TAB_MENU), TH.f_body) + P(48);
        cv_fill(c, mx + (mw - uw) / 2, tab_h - P(3), uw, P(3), C_ACCENT);
    }
    tx_draw_center(c, mx, ink_y(0, tab_h, TH.f_body), mw, T(S_TAB_MENU), TH.f_body, C_FG);
    cv_hline(c, mx, tab_h - 1, mw, C_LINE);

    /* 面包屑条：和列表一样左边一句、右边不重复画（列表右边是「N 项」，菜单的项数在左边） */
    char crumb[48];
    snprintf(crumb, sizeof crumb, T(S_FMT_SETTINGS), n);
    tx_draw(c, mx + P(16), ink_y(tab_h, crumb_h, TH.f_small), mw - P(32), crumb, TH.f_small,
            C_FG_DIM);

    for (int i = 0; i < n; i++) {
        int y = my + head + i * rowh;
        int sel = i == s->mi;
        if (sel)
            cv_fill(c, mx, y, mw, rowh, C_ACCENT);
        const char *label = "";
        char val[48] = "";
        switch (i) {
        case MI_TIMER: {
            char t[32];
            timer_left_label(s->timer_min, s->timer_deadline, t, sizeof t);
            label = T(S_M_TIMER);
            snprintf(val, sizeof val, "%s", t);
            break;
        }
        case MI_POWER: {
            char t[32];
            timer_left_label(s->power_min, s->power_deadline, t, sizeof t);
            label = T(S_M_POWER);
            snprintf(val, sizeof val, "%s", t);
            break;
        }
        case MI_AUTOOFF:
            label = T(S_M_AUTOOFF);
            if (s->auto_off_sec <= 0) snprintf(val, sizeof val, "%s", T(S_ALWAYS));
            else if (s->auto_off_sec % 60 == 0) snprintf(val, sizeof val, T(S_FMT_MIN_SHORT), s->auto_off_sec / 60);
            else snprintf(val, sizeof val, T(S_FMT_SEC), s->auto_off_sec);
            break;
        case MI_VOL:
            label = T(S_M_VOL);
            snprintf(val, sizeof val, "%d / 100", fr_vol_shown(s->vol));
            break;
        case MI_THEME:
            label = T(S_M_THEME);
            snprintf(val, sizeof val, "%s", theme_palette_name());
            break;
        case MI_LANG:
            label = T(S_M_LANG);
            /* 值列两个语言都写自己的名字：看不懂当前语言的人也点得到 */
            snprintf(val, sizeof val, "%s", i18n_name(i18n_lang()));
            break;
        case MI_TUNE:
            label = T(S_M_TUNE);
            snprintf(val, sizeof val, "%s", au_tune_sel() > 0 ? T(S_ON) : T(S_OFF));
            break;
        case MI_QUIT:
            label = T(S_M_QUIT);
            break;
        default:
            break;
        }
        uint32_t fg = sel ? C_ON_ACCENT : C_FG;
        tx_draw(c, mx + P(16), ink_y(y, rowh, TH.f_body), mw - P(32), label, TH.f_body, fg);
        if (val[0])
            tx_draw(c, mx + mw - P(16) - tx_width(val, TH.f_small), ink_y(y, rowh, TH.f_small),
                    mw, val, TH.f_small, sel ? C_ON_ACCENT : C_FG_DIM);
    }
    /* 光标落在这行时提示「长按 A 退出」：单击只弹这句（见 actions.c 的长按判定） */
    cv_hline(c, mx, c->h - hint_h, mw, C_LINE);
    int hy = ink_y(c->h - hint_h, hint_h, TH.f_small);
    if (s->mi == MI_QUIT) {
        const char *hint = s->menu_a_down ? T(S_H_KEEP_A) : T(S_H_HOLD_A_QUIT);
        tx_draw(c, mx + P(16), hy, c->w - P(32), hint, TH.f_small,
                s->menu_a_down ? C_ACCENT : C_FG_DIM);
    } else {
        const char *hv[] = { T(S_H_LR), T(S_H_OK), T(S_H_CLOSE) };
        hint_segs(c, mx + P(16), hy, mw - P(32), hv, 3, TH.f_small, C_FG_DIM, 0);
    }
}

/* 关机倒计时：整屏压掉，只剩大字 + 一行提示。
 * 倒计时数字必须是真实的剩余秒数（读的是 power_fire_at，不是自己数帧），
 * 否则卡一帧显示的秒数就跟实际关机时间对不上。 */
static void draw_power(fr_state *s, fr_canvas *c)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    int64_t now = (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
    int left = (int)((s->power_fire_at - now + 999) / 1000);
    if (left < 0) left = 0;

    cv_fill(c, 0, 0, c->w, c->h, C_BG_ALT);
    char buf[32];
    snprintf(buf, sizeof buf, T(S_FMT_POWER_SEC), left);
    int y = (c->h - tx_line_height(TH.f_huge)) / 2 - P(24);
    tx_draw(c, (c->w - tx_width(buf, TH.f_huge)) / 2, y, c->w, buf, TH.f_huge, C_FG);

    /* 按住 B 期间把提示换成"继续按住"，让人看得出按下去有反应（`FR_LONG_MS`=600 才算数） */
    const char *hint = s->power_b_down ? T(S_H_KEEP_B) : T(S_H_HOLD_B);
    tx_draw(c, (c->w - tx_width(hint, TH.f_body)) / 2, y + tx_line_height(TH.f_huge) + P(24),
            c->w, hint, TH.f_body, C_FG_DIM);
}

static void draw_bottom(fr_state *s, fr_canvas *c)
{
    L.tab_h = P(52);
    L.crumb_h = P(34);
    L.row_h = P(40);   /* 台名单行 24px + 上下各 8：480-52-34-34 = 360 → 9 行 */
    L.hint_h = P(34);
    L.list_y = L.tab_h + L.crumb_h;
    /* 行块高度 = 屏高减去 tab / 面包屑 / 提示行，640 屏得 360 → 9 行；每行等分，不留余量 */
    int avail = c->h - L.hint_h - L.list_y;
    L.rows = avail / L.row_h;
    if (L.rows > 10) L.rows = 10;
    if (L.rows < 1) L.rows = 1;

    cv_clear(c, C_BG);
    draw_tabbar(s, c);
    draw_crumb(s, c);
    draw_list(s, c);
    draw_hint(s, c);
    if (s->ov == FR_OV_MENU)
        draw_menu(s, c);   /* 模态：整屏压掉，只剩菜单面板 */
    else if (s->ov == FR_OV_POWER)
        draw_power(s, c);  /* 关机倒计时：同样整屏压掉 */
}

void pages_render(fr_state *s, int role, fr_canvas *c)
{
    if (s->ov == FR_OV_KEYTEST) {      /* 测试台占满两屏 */
        g_anim[0] = g_anim[1] = 0;
        kt_render(s, role, c);
        return;
    }
    /* 先清零再画：这一帧谁真的滚了字，谁再把它置 1（app.c 下一帧据此标脏） */
    g_anim[role == FR_ROLE_TOP ? 0 : 1] = 0;
    if (role == FR_ROLE_TOP)
        draw_top(s, c);
    else
        draw_bottom(s, c);
}

/* ---------- 版式查询 ---------- */

int pages_rows_per_page(void) { return L.rows; }
