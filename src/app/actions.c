#define _GNU_SOURCE
#include "actions.h"
#include "keytest.h"

#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "data/audio.h"
#include "pages.h"
#include "platform/backlight.h"
#include "platform/led.h"
#include "platform/mixer.h"
#include "platform/paths.h"
#include "platform/power.h"
#include "rows.h"
#include "ui/i18n.h"
#include "ui/theme.h"

/* 背光由 app.c 持有，这里只调 */
extern fr_backlight *act_backlight(void);
extern fr_leds *act_leds(void);

static char P_FAV[512], P_RECENT[512], P_STATE[512];

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void dirty(fr_state *s)
{
    s->dirty_top = true;
    s->dirty_bottom = true;
}

static void toast(fr_state *s, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->toast, sizeof s->toast, fmt, ap);
    va_end(ap);
    s->toast_until = now_ms() + 1800;
    s->dirty_bottom = true;
}

/* ---------- 列表几何：让光标始终在可见区 ---------- */

static void follow(fr_state *s)
{
    int view = rows_view(s);
    int total = rows_count(s);
    int rows = pages_rows_per_page();
    if (s->cur[view] >= total)
        s->cur[view] = total - 1;
    if (s->cur[view] < 0)
        s->cur[view] = 0;
    if (s->cur[view] < s->scr[view])
        s->scr[view] = s->cur[view];
    if (s->cur[view] >= s->scr[view] + rows)
        s->scr[view] = s->cur[view] - rows + 1;
    if (s->scr[view] < 0)
        s->scr[view] = 0;
}

static void move(fr_state *s, int delta)
{
    int view = rows_view(s);
    s->cur[view] += delta;
    follow(s);
    s->dirty_bottom = true;
}

static void set_tab(fr_state *s, fr_tab t)
{
    if (t < 0 || t >= FR_TAB_N)
        return;
    s->tab = t;
    s->saved.tab = (int)t;
    s->dirty_bottom = true;
}

/* ---------- 电台表（唯一数据源） ---------- */

/* 读 data/stations 下所有 *.json。quiet = 启动时静默，不弹回执 */
static void reload_stations(fr_state *s, int quiet)
{
    char dir[512];
    snprintf(dir, sizeof dir, "%s/stations", fr_data_dir());

    uc_free(&s->uc);
    int64_t t0 = now_ms();
    s->uc_ok = uc_load(dir, &s->uc) == 0;
    fr_logf("[stations] 解析耗时 %lld ms", (long long)(now_ms() - t0));
    s->my_node = UC_ROOT;
    s->my_depth = 0;
    memset(s->my_cur, 0, sizeof s->my_cur);
    memset(s->my_scr, 0, sizeof s->my_scr);
    s->cur[V_LIST] = 0;
    s->scr[V_LIST] = 0;
    if (!quiet) {
        if (s->uc_ok)
            toast(s, T(S_T_LIST), s->uc.nitem, s->uc.nnode - 1);
        else
            toast(s, "%s", T(S_T_NO_JSON));
    }
    s->dirty_top = s->dirty_bottom = true;
}

/* ---------- 播放 ---------- */

static void push_recent(fr_state *s, const char *name, const char *url, const char *sub)
{
    if ((int)strlen(url) >= (int)sizeof s->recent[0].url) {
        toast(s, "%s", T(S_T_URL_LONG));
        return;
    }
    int i = store_find(s->recent, s->nrecent, url);
    if (i >= 0) {
        memmove(&s->recent[0] + 1, &s->recent[0], (size_t)i * sizeof(fr_item));
    } else {
        if (s->nrecent >= FR_RECENT_MAX)
            s->nrecent = FR_RECENT_MAX - 1;
        memmove(&s->recent[1], &s->recent[0], (size_t)s->nrecent * sizeof(fr_item));
        s->nrecent++;
    }
    snprintf(s->recent[0].name, sizeof s->recent[0].name, "%s", name);
    snprintf(s->recent[0].url, sizeof s->recent[0].url, "%s", url);
    snprintf(s->recent[0].sub, sizeof s->recent[0].sub, "%s", sub ? sub : "");
    store_save(P_RECENT, s->recent, s->nrecent);
}

/* 同一个组里这台排第几 / 组里共几台 —— 上屏右上角那个「12/536」 */
static void group_pos(const fr_state *s, int item, int *pos, int *cnt)
{
    *pos = 0;
    *cnt = 0;
    const fr_uc_item *it = uc_item(&s->uc, item);
    if (!it)
        return;
    const fr_uc_node *g = uc_node(&s->uc, it->grp);
    if (!g)
        return;
    int n = 0;
    for (int i = g->first; i >= 0; i = uc_item(&s->uc, i)->next) {
        n++;
        if (i == item) {
            *pos = n;
            break;
        }
    }
    *cnt = g->count;                 /* 直属台数（不含子组），与 pos 同口径 */
}

static void set_now(fr_state *s, const char *name, const char *url, const char *sub, int item,
                    int pos, int cnt)
{
    snprintf(s->now_name, sizeof s->now_name, "%s", name ? name : "");
    snprintf(s->now_url, sizeof s->now_url, "%s", url ? url : "");
    snprintf(s->now_sub, sizeof s->now_sub, "%s", sub ? sub : "");
    (void)item;
    s->now_pos = pos;
    s->now_cnt = cnt;
    snprintf(s->saved.last_name, sizeof s->saved.last_name, "%s", s->now_name);
    snprintf(s->saved.last_url, sizeof s->saved.last_url, "%s", s->now_url);
}

/* 连按 A 的节流（设计 §9）：300 ms 内只记最后一次。
 * 不节流的话一次 10 次/秒的连按会把 mpv 灌成一串 loadfile，表现是卡顿甚至叠音。 */
static int64_t g_last_commit;
static int     g_pending;

static void commit_play(fr_state *s)
{
    g_pending = 0;
    g_last_commit = now_ms();
    s->paused = false;
    au_tune(s->now_url);       /* 手动换台响一下调台声（au_play 不响：恢复/重试走它） */
    push_recent(s, s->now_name, s->now_url, s->now_sub);
    dirty(s);
}

/* 「中国/国家台」→「中国 · 国家台」（UTF-8 的 · 是 C2 B7） */
static void path_dot(const char *src, char *dst, int cap)
{
    int w = 0;
    for (int i = 0; src[i] && w < cap - 5; i++) {
        if (src[i] == '/') {
            dst[w++] = ' ';
            dst[w++] = (char)0xC2;
            dst[w++] = (char)0xB7;
            dst[w++] = ' ';
        } else {
            dst[w++] = src[i];
        }
    }
    dst[w] = 0;
}

static void play_row(fr_state *s, int idx)
{
    fr_row r[1];
    int nb = rows_build(s, r, idx, 1);
    if (nb != 1 || !r[0].url || !r[0].url[0])
        return;              /* 组行或空：不该走到这里（调用方先判过 is_group） */
    /* 台行没有 sub 字段，就把它的分组路径当副标题（中国 · 国家台），
     * 这样上屏和「最近」都能看出这台是从哪一层听来的。
     * uc_path_of 给的是「中国/国家台」，分隔符要换成 · 再上屏 —— 和台单里的写法、
     * 和列表面包屑是同一套，不能一处斜杠一处点。 */
    char path[128] = "", pretty[192];
    const char *sub = r[0].sub;
    if (!sub && r[0].item >= 0) {
        uc_path_of(&s->uc, r[0].item, path, sizeof path);
        if (path[0]) {
            path_dot(path, pretty, sizeof pretty);
            sub = pretty;
        }
    }
    int pos = 0, cnt = 0;
    if (r[0].item >= 0)
        group_pos(s, r[0].item, &pos, &cnt);
    set_now(s, r[0].name, r[0].url, sub, r[0].item, pos, cnt);
    /* 上屏立刻换名（手指按下去就有反馈），音频按 300 ms 节流后跟上 */
    if (g_last_commit && now_ms() - g_last_commit < 300) {
        g_pending = 1;
        s->dirty_top = true;
        return;
    }
    commit_play(s);
}

/* L / R：在当前视图里跳到上一台 / 下一台并直接起播（组行跳过，到头绕回）。
 * 听广播时换台不必回列表上下挪，和掌机用肩键翻页一个手感。 */
static void skip_play(fr_state *s, int dir)
{
    int view = rows_view(s);
    int n = rows_count(s);
    if (n <= 0)
        return;
    int i = s->cur[view];
    for (int k = 0; k < n; k++) {
        i += dir;
        if (i < 0)
            i = n - 1;
        if (i >= n)
            i = 0;
        fr_row r[1];
        if (rows_build(s, r, i, 1) != 1 || !r[0].url || !r[0].url[0])
            continue;
        s->cur[view] = i;
        follow(s);
        play_row(s, i);
        s->dirty_bottom = true;
        return;
    }
}

static void toggle_pause(fr_state *s)
{
    if (!s->now_url[0])
        return;
    fr_au_state st = au_state();
    if (st == FR_AU_PLAYING || st == FR_AU_CONNECTING) {
        au_stop();              /* 暂停即断流：真的不再收数据 */
        s->paused = true;
        toast(s, "%s", T(S_T_PAUSED));
    } else {
        int was_paused = s->paused;
        s->paused = false;
        au_play(s->now_url);
        /* 同一个 Y 在两种处境下是两件事，提示要分开：
         *   · 暂停后按 Y = 恢复，说「已恢复」；
         *   · 失败（超时/断流）后按 Y = 重试，这时上屏已经立刻变成「… 连接中 0s」，
         *     再说「已恢复」就是假话——连不连得上要等它自己出结论，静着走就行。 */
        if (was_paused)
            toast(s, "%s", T(S_T_RESUMED));
    }
    dirty(s);
}

/* ---------- 收藏 ---------- */

static void toggle_fav(fr_state *s, int idx)
{
    fr_row r[1];
    if (rows_build(s, r, idx, 1) != 1 || r[0].is_group || !r[0].url)
        return;              /* 组行不是台，长按无动作 */
    int i = store_find(s->fav, s->nfav, r[0].url);
    if (i >= 0) {
        s->nfav = store_remove(s->fav, s->nfav, r[0].url);
        toast(s, "%s", T(S_T_UNFAV));
    } else {
        if ((int)strlen(r[0].url) >= (int)sizeof s->fav[0].url) {
            toast(s, "%s", T(S_T_FAV_LONG));
            return;
        }
        if (s->nfav >= FR_FAV_MAX) {
            toast(s, T(S_FMT_FAV_FULL), FR_FAV_MAX);
            return;
        }
        for (int k = s->nfav; k > 0; k--)
            s->fav[k] = s->fav[k - 1];
        snprintf(s->fav[0].name, sizeof s->fav[0].name, "%s", r[0].name);
        snprintf(s->fav[0].url, sizeof s->fav[0].url, "%s", r[0].url);
        snprintf(s->fav[0].sub, sizeof s->fav[0].sub, "%s", r[0].sub ? r[0].sub : "");
        s->nfav++;
        toast(s, T(S_FMT_FAVED), s->nfav);
    }
    store_save(P_FAV, s->fav, s->nfav);
    s->dirty_bottom = true;
}

/* ---------- 音量 ---------- */

/* 音量：优先走系统混音（bananad 的 /usr/libexec/banana/volume，0..100 感知曲线）。
 * 读不到系统音量才退回 mpv 自带音量，保证换台本上也能用。 */
static void set_vol(fr_state *s, int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == s->vol)
        return;
    if (mx_set(v) < 0)
        au_set_volume(v);           /* 没有系统音量脚本时的兜底 */
    s->vol = v;
    s->saved.vol = v;
    toast(s, "VOL %d", fr_vol_shown(v));
    store_state_save(P_STATE, &s->saved);
    dirty(s);
}

/* 音量键由 bananad 改，我们不重复改；这里只把新值读回来上屏 */
static void vol_refresh(fr_state *s)
{
    int v = mx_get();
    if (v < 0 || v == s->vol)
        return;
    s->vol = v;
    s->saved.vol = v;
    dirty(s);
}

/* 音量键按下后排两次补读：bananad 处理按键比我们晚一点点，单次读可能还是旧值 */
static int64_t vol_due1, vol_due2;

static void vol_recheck(int64_t t)
{
    vol_due1 = t + 120;
    vol_due2 = t + 400;
}

/* ---------- 指示灯（息屏 + 真有声音才灭） ---------- */

/* 灯只在「息屏 + 有声播放」时灭：屏黑但没播（暂停 / 连接中 / 失败）时灯留着，
 * 一眼能看出机器还在。两个条件同时成立才灭。 */
static bool led_want_off(const fr_state *s)
{
    if (!s->screen_off || s->paused)
        return false;
    return au_state() == FR_AU_PLAYING;
}

static void led_sync(fr_state *s)
{
    fr_leds *ld = act_leds();
    if (!ld || ld->count == 0)
        return;

    bool want = led_want_off(s);
    if (want != ld->off) {
        if (want) {
            fr_leds_off(ld);
            fr_logf("led: 息屏且有声，熄灯");
        } else {
            fr_leds_on(ld);
            fr_logf("led: 亮灯（%s）", s->screen_off ? "息屏但没声" : "屏幕亮着");
        }
        return;
    }
    if (want) {                     /* 熄灯期间每 ~1 s 压回一次，别每帧写 sysfs */
        static int64_t last_guard_ms;
        int64_t t = now_ms();
        if (t - last_guard_ms >= 1000) {
            last_guard_ms = t;
            fr_leds_guard(ld);
        }
    }
}

/* ---------- 息屏（真关背光） ---------- */

static void set_off(fr_state *s, bool off)
{
    fr_backlight *bl = act_backlight();
    /* 指示灯不在这里管：它跟"有没有声音"走，统一由 act_tick 的 led_sync() 决断
     * （set_off 只在按 X 这一下发生一次，过后流断/起播它看不到）。 */
    if (!bl || bl->count == 0)
        return;
    if (off) {
        fr_backlight_blank(bl);
        s->screen_off = true;
        s->sel_down = 0;      /* 息屏期间不留半截长按计时：亮屏那一下不该顺手收藏 */
    } else {
        fr_backlight_unblank(bl);
        s->screen_off = false;
        s->last_input_ms = now_ms();   /* 唤醒 = 一次操作，别立刻又自动息屏 */
    }
    dirty(s);
    led_sync(s);                       /* 立刻跟一次，不等下一帧 */
}

/* ---------- 进入 / 返回 ---------- */

/* 进一个组：本层光标压栈，退出来时原样还原 */
static void mine_enter_group(fr_state *s, int node)
{
    int view = rows_view(s);
    if (s->my_depth < FR_UC_LV) {
        s->my_cur[s->my_depth] = s->cur[view];
        s->my_scr[s->my_depth] = s->scr[view];
        s->my_depth++;
    }
    s->my_node = node;
    s->cur[view] = 0;
    s->scr[view] = 0;
    s->dirty_bottom = true;
}

static int mine_back(fr_state *s)
{
    if (s->my_depth <= 0)
        return 0;
    const fr_uc_node *nd = uc_node(&s->uc, s->my_node);
    int view = rows_view(s);
    s->my_depth--;
    s->my_node = nd && nd->parent >= 0 ? nd->parent : UC_ROOT;
    s->cur[view] = s->my_cur[s->my_depth];
    s->scr[view] = s->my_scr[s->my_depth];
    s->dirty_bottom = true;
    return 1;
}

static void enter(fr_state *s)
{
    if (s->tab == FR_TAB_LIST && s->uc_ok) {
        fr_row r[1];
        if (rows_cur_row(s, r) == 0 && r[0].is_group) {
            mine_enter_group(s, r[0].node);
            return;
        }
    }
    play_row(s, s->cur[rows_view(s)]);
}

static void back(fr_state *s)
{
    if (s->ov != FR_OV_NONE) {
        s->ov = FR_OV_NONE;
        s->dirty_bottom = true;
        return;
    }
    if (s->tab == FR_TAB_LIST && s->uc_ok && mine_back(s))
        return;                  /* 先一层层退出组 */
    if (s->tab != FR_TAB_LIST) { /* 我的 / 最近 → 回电台列表 */
        set_tab(s, FR_TAB_LIST);
        return;
    }
    /* B 只返回、不退出：退出统一走 HOME 长按或菜单里的「退出」，
     * 免得在顶层误按一下就被踹出 app。 */
    toast(s, "%s", T(S_T_AT_TOP));
}

/* ---------- 覆盖菜单 ---------- */

static void menu_open(fr_state *s, int item)
{
    s->ov = FR_OV_MENU;
    s->mi = item;
    s->menu_a_down = 0;
    s->sel_down = 0;      /* 按住 SELECT 开菜单时不留下半截长按计时 */
    s->dirty_bottom = s->dirty_top = true;   /* 上屏顺带刷一次：定时行别留旧数字 */
}

/* 定时档位：0 / 5 / 15 / 30 / 45 / 60 / 90 / 120 分钟，定时退出与定时关机共用。
 * 阶梯按专业播放器的做法递增（5 → 15 → 30 → 45 → 60 → 90 → 120），上限 120；
 * 45 是一集剧 / 一次午睡的标准长度，5 分钟档留给验收与睡前小憩。 */
static const int TIMER_STEPS[] = { 0, 5, 15, 30, 45, 60, 90, 120 };
#define TIMER_N ((int)(sizeof TIMER_STEPS / sizeof TIMER_STEPS[0]))

static int timer_pick(int cur, int dir)
{
    int i = 0;
    for (int k = 0; k < TIMER_N; k++)
        if (TIMER_STEPS[k] == cur)
            i = k;
    i += dir;
    if (i < 0) i = 0;
    if (i >= TIMER_N) i = TIMER_N - 1;
    return TIMER_STEPS[i];
}

/* 自动息屏档位（配置项，落盘延续）：关 / 60 / 120 / 300 秒，默认 120。
 * 没有更短的档：唤醒要按一次键，30 秒档在听台看时长或翻长台名时很容易误黑。 */
static const int AUTOOFF_STEPS[] = { 0, 60, 120, 300 };
#define AUTOOFF_N ((int)(sizeof AUTOOFF_STEPS / sizeof AUTOOFF_STEPS[0]))

/* 旧库里 30 这类已不在档位表上的值吸附到最近的档。
 * 平票取大的一档（更不激进）：30 → 60、90 → 120。
 * 少了这步，读回 30 时左右拨一下会从"最左"跳到一格，看着像跳了两档。 */
static int auto_off_snap(int sec)
{
    int best = AUTOOFF_STEPS[0], bd = 1 << 30;
    for (int k = 0; k < AUTOOFF_N; k++) {
        int d = sec > AUTOOFF_STEPS[k] ? sec - AUTOOFF_STEPS[k] : AUTOOFF_STEPS[k] - sec;
        if (d <= bd) {
            bd = d;
            best = AUTOOFF_STEPS[k];
        }
    }
    return best;
}

static void menu_adjust(fr_state *s, int dir)
{
    switch (s->mi) {
    case MI_TIMER: {
        s->timer_min = timer_pick(s->timer_min, dir);
        s->timer_deadline = s->timer_min ? now_ms() + (int64_t)s->timer_min * 60000 : 0;
        /* 两个定时互斥：设了"退出"就把"关机"清掉，否则到点谁先谁后说不清 */
        s->power_min = 0;
        s->power_deadline = 0;
        s->saved.timer_min = 0;   /* 只活在内存里，落盘永远是 0（一次性） */
        store_state_save(P_STATE, &s->saved);
        toast(s, s->timer_min ? T(S_FMT_TIMER_SET) : T(S_T_TIMER_OFF), s->timer_min);
        break;
    }
    case MI_POWER: {
        s->power_min = timer_pick(s->power_min, dir);
        s->power_deadline = s->power_min ? now_ms() + (int64_t)s->power_min * 60000 : 0;
        s->timer_min = 0;         /* 同上：互斥 */
        s->timer_deadline = 0;
        s->saved.timer_min = 0;
        store_state_save(P_STATE, &s->saved);
        toast(s, s->power_min ? T(S_FMT_POWER_SET) : T(S_T_POWER_OFF), s->power_min);
        break;
    }
    case MI_AUTOOFF: {
        int cur = auto_off_snap(s->auto_off_sec);
        int i = 0;
        for (int k = 0; k < AUTOOFF_N; k++)
            if (AUTOOFF_STEPS[k] == cur)
                i = k;
        i += dir;
        if (i < 0) i = 0;
        if (i >= AUTOOFF_N) i = AUTOOFF_N - 1;
        s->auto_off_sec = AUTOOFF_STEPS[i];
        s->saved.auto_off_sec = s->auto_off_sec;
        store_state_save(P_STATE, &s->saved);
        if (s->auto_off_sec <= 0)
            toast(s, "%s", T(S_ALWAYS));
        else if (s->auto_off_sec % 60 == 0)
            toast(s, T(S_FMT_SCREEN_MIN), s->auto_off_sec / 60);
        else
            toast(s, T(S_FMT_SCREEN_SEC), s->auto_off_sec);
        break;
    }
    case MI_VOL:
        set_vol(s, s->vol + dir * 5);   /* 跟系统音量键同一档：5%（20 档） */
        break;
    case MI_THEME: {
        int cnt = theme_palette_count();
        /* 编号从 1 起：next = id%cnt+1，prev = (id+cnt-2)%cnt+1。
         * prev 的偏移是 -2 不是 -1：写成 -1 会算回原编号，左键看起来毫无反应。 */
        int n = theme_palette(dir > 0 ? (theme_id() % cnt) + 1 : ((theme_id() + cnt - 2) % cnt) + 1);
        theme_init(TH.w, TH.h);
        theme_save(fr_data_dir(), n);
        s->dirty_top = s->dirty_bottom = true;
        toast(s, theme_palette_name(), 1);
        break;
    }
    case MI_LANG: {
        /* 两个值来回拨：1 中文 / 2 English。立即生效并落 <data>/lang.txt，
         * 不重启 app、不进 state.txt（语言是"这台机器怎么配的"，同 theme.txt）。 */
        int n = (i18n_lang() == FR_LANG_ZH) ? FR_LANG_EN : FR_LANG_ZH;
        i18n_save(fr_data_dir(), n);
        fr_logf("lang: %d (%s)", n, i18n_name(n));
        s->dirty_top = s->dirty_bottom = true;
        toast(s, "%s", i18n_name(n));
        break;
    }
    case MI_TUNE: {
        /* 换台声只有开/关：素材固定是「咚 + 嘶」，档位只剩 0/1，落 <data>/tune.txt。 */
        int n = au_tune_sel() > 0 ? 0 : 1;
        au_tune_sel_set(n);
        s->dirty_top = s->dirty_bottom = true;
        toast(s, "%s", n ? T(S_ON) : T(S_OFF));
        break;
    }
    default:
        break;
    }
    /* 两屏都要置脏：菜单值列在下屏，但「关机/退出 04:37」、音量刻度和配色在上屏。
     * 只标下屏的话，定时拨回「关」之后上屏那行会留残影，数字冻在取消那一刻。 */
    s->dirty_bottom = s->dirty_top = true;
}

/* 档位/数值行：A 只表示「确认」，改值只认左右。
 * A 若再 +1 一档，连按几次就把定时拨到很远的档，而屏幕上看不出变化。 */
static int menu_is_value_row(int mi)
{
    return mi == MI_TIMER || mi == MI_POWER || mi == MI_AUTOOFF ||
           mi == MI_VOL || mi == MI_THEME || mi == MI_LANG || mi == MI_TUNE;
}

static void menu_confirm(fr_state *s)
{
    switch (s->mi) {
    case MI_QUIT:
        /* 退出不认单击：光标上下是环绕的，从第一行按一下「上」就落到这一行，
         * 单击即退太容易误触，所以只认长按 A（FR_LONG_MS）。
         * 按下/松手由 act_key 记，长按判定在 act_tick 里补，这里不该被走到。 */
        return;
    default:
        if (menu_is_value_row(s->mi)) {
            /* 数值行的口径：左右 = 改值（即时生效并落盘），A = 只确认、**留在菜单**
             * 并回一句「已设置」，要出去按 B。这条与提示行「左右改 · A 确认 · B 关」一致；
             * A 顺手关菜单会被读成「退回」而不是「确认」。 */
            toast(s, "%s", T(S_SET));
            s->dirty_bottom = s->dirty_top = true;
            return;
        }
        menu_adjust(s, 1);
        return;
    }
}

/* ---------- 初始化 / 存档 ---------- */

void act_init(fr_state *s)
{
    memset(s, 0, sizeof *s);
    const char *dir = fr_data_dir();
    snprintf(P_FAV, sizeof P_FAV, "%s/favorites.json", dir);
    snprintf(P_RECENT, sizeof P_RECENT, "%s/recent.json", dir);
    snprintf(P_STATE, sizeof P_STATE, "%s/state.txt", dir);

    store_state_load(P_STATE, &s->saved);
    s->vol = s->saved.vol;
    {
        /* 以系统音量为准（音量键、设置里改过的也算数），读不到才用落盘值。 */
        int sv = mx_get();
        if (sv >= 0)
            s->vol = sv;
        s->saved.vol = s->vol;
    }
    s->tab = (fr_tab)(s->saved.tab >= 0 && s->saved.tab < FR_TAB_N ? s->saved.tab : FR_TAB_LIST);
    /* 定时退出是一次性动作，不跨会话延续：它表达「这一轮听多久」，不是配置。
     * 若延续，设过一次 60 分钟就变成每次进 app 都自动退。自动息屏照旧延续。 */
    s->timer_min = 0;
    s->timer_deadline = 0;
    s->saved.timer_min = 0;
    s->power_min = 0;          /* 定时关机同理：一次性，不延续 */
    s->power_deadline = 0;
    s->power_fire_at = 0;
    /* 吸附到档位表：老库里的 30 秒等已废弃档在这里落到最近的档（30 → 60） */
    s->auto_off_sec = auto_off_snap(s->saved.auto_off_sec);
    s->saved.auto_off_sec = s->auto_off_sec;
    if (s->timer_min > 0)
        s->timer_deadline = now_ms() + (int64_t)s->timer_min * 60000;

    s->nfav = store_load(P_FAV, s->fav, FR_FAV_MAX);
    s->nrecent = store_load(P_RECENT, s->recent, FR_RECENT_MAX);

    reload_stations(s, 1);       /* 唯一的电台数据源 */

    if (s->saved.last_url[0]) {
        snprintf(s->now_name, sizeof s->now_name, "%s", s->saved.last_name);
        snprintf(s->now_url, sizeof s->now_url, "%s", s->saved.last_url);
    }
    s->last_input_ms = now_ms();
    s->dirty_top = s->dirty_bottom = true;

    /* 开发通道自测口（只在命令行里给，正常从菜单启动时全都没有）：
     *   FR_POWER_TEST_SEC=8 → 8 秒后走一次「到点 → 5 s 倒计时」整条链路
     *   FR_POWER_DRY=1      → 倒计时结束那一步只记日志、不真关，用来验状态机
     * 加这个是因为菜单里最短档 5 分钟，验一次要干等，而不是因为功能缺什么。 */
    const char *ts = getenv("FR_POWER_TEST_SEC");
    if (ts && atoi(ts) > 0) {
        char *dry = getenv("FR_POWER_DRY");
        s->power_min = 1;
        s->power_deadline = now_ms() + (int64_t)atoi(ts) * 1000;
        s->power_dry = (dry && atoi(dry) != 0);
        fr_logf("power: [自测] %s 秒后触发倒计时%s", ts, s->power_dry ? "（dry，不真关）" : "");
    }

    /* 按键测试台没有菜单入口，只留一个环境变量入口给验收用：
     *   FR_KEYTEST=1 → 启动即进测试台，长按 F 1.5 s 或 3 s 后自动回主界面。
     * 正常从菜单启动时没有这个变量，界面上看不到入口。 */
    if (getenv("FR_KEYTEST")) {
        kt_enter(s);
        s->ov = FR_OV_KEYTEST;
        fr_logf("keytest: [自测] 由 FR_KEYTEST 进入");
    }
}

void act_save(fr_state *s)
{
    s->saved.vol = s->vol;
    s->saved.tab = (int)s->tab;
    s->saved.timer_min = 0;   /* 定时不落盘：见 act_restore 里的说明 */
    s->saved.auto_off_sec = s->auto_off_sec;
    /* 息屏状态不落盘：读回来也没人照着黑屏启动，写个 1 进文件只会误导下一个改这块的人 */
    s->saved.screen_off = 0;
    store_state_save(P_STATE, &s->saved);
    store_save(P_FAV, s->fav, s->nfav);
    store_save(P_RECENT, s->recent, s->nrecent);
}

void act_shutdown(fr_state *s)
{
    act_save(s);
    au_stop();
    au_shutdown();
    uc_free(&s->uc);
}

/* ---------- 按键 ---------- */

void act_key(fr_state *s, fr_key k, int pressed)
{
    /* 关机倒计时：只认「长按 B 取消」，别的键一律不响应。
     * 这一段必须放在 `if (!pressed) return;` 之前——取消的判据要按下/松手两个事件，
     * 放在后面就永远收不到松手。按住不放没有新事件，FR_LONG_MS 的判定在 act_tick 里补。
     * 不设「任意键取消」——躺床上盲按一下音量就把关机撤掉，比关机本身更烦。 */
    if (s->ov == FR_OV_POWER) {
        s->last_input_ms = now_ms();
        if (k == LK_B) {
            if (pressed) {
                if (!s->power_b_down)
                    s->power_b_down = now_ms();
            } else {
                s->power_b_down = 0;   /* 短按不算取消：松手即清，不做任何动作 */
            }
        }
        return;
    }

    /* 菜单「退出回菜单」这行的 A：单击不算，长按 ≥ FR_LONG_MS 才退。
     * 必须放在 `if (!pressed) return;` 之前——判据要按下和松手两个事件。 */
    if (s->ov == FR_OV_MENU && s->mi == MI_QUIT && k == LK_A) {
        s->last_input_ms = now_ms();
        if (pressed) {
            if (!s->menu_a_down)
                s->menu_a_down = now_ms();
        } else {
            s->menu_a_down = 0;      /* 松手即清：短按什么都不做 */
        }
        s->dirty_bottom = true;      /* 提示行在「长按 A 退出 / 继续按住 A 退出」之间切 */
        return;
    }

    /* SELECT 长按收藏当前台：短按什么都不做——和「退出回菜单 / 取消关机」同一套，
     * 会写盘的动作用长按确认。判据要按下和松手两个事件，所以必须放在
     * `if (!pressed) return;` 之前；按住不放没有新事件，FR_LONG_MS 到点由 act_tick 补。 */
    if (k == LK_SELECT && s->ov == FR_OV_NONE && !s->screen_off) {
        s->last_input_ms = now_ms();
        if (pressed) {
            if (!s->sel_down)
                s->sel_down = now_ms();
        } else {
            s->sel_down = 0;         /* 松手即清：短按不收藏 */
        }
        return;
    }

    if (!pressed)
        return;
    s->last_input_ms = now_ms();

    /* pressed=2 是长按（只有 HOME 有）：任何界面长按 HOME 都退出回菜单。
     * 开菜单只有 START；F(MODE) 与 HOME 单击都不做事。 */
    int is_long = (pressed == 2);
    if (is_long && k == LK_HOME) {
        s->quit = true;
        return;
    }

    if (s->ov == FR_OV_KEYTEST)   /* 测试台自己吃键（app.c 里直接交给 kt_key） */
        return;

    if (s->screen_off) {          /* 任意键先唤醒，不吞掉这一下 */
        fr_logf("wake: 按键 %d", (int)k);
        set_off(s, false);
        return;
    }

    if (s->ov == FR_OV_POWER) {
        /* 关机倒计时已经接管了 B 的按下/松手，这里不重复处理（见 act_key 开头） */
        return;
    }

    if (s->ov == FR_OV_MENU) {
        switch (k) {
        case LK_UP:   s->mi = (s->mi + MI_N - 1) % MI_N; s->menu_a_down = 0;
                      s->dirty_bottom = true; return;
        case LK_DOWN: s->mi = (s->mi + 1) % MI_N; s->menu_a_down = 0;
                      s->dirty_bottom = true; return;
        case LK_LEFT: case LK_L: menu_adjust(s, -1); return;
        case LK_RIGHT: case LK_R: menu_adjust(s, 1); return;
        case LK_A:    menu_confirm(s); return;
        case LK_B: case LK_START:   /* B 关；START 再按一次也是关（开关语义） */
            s->ov = FR_OV_NONE; s->menu_a_down = 0;
            s->dirty_bottom = s->dirty_top = true; return;
        default: return;
        }
    }

    switch (k) {
    case LK_UP:     move(s, -1); break;
    case LK_DOWN:   move(s, 1); break;
    case LK_LEFT:   set_tab(s, (fr_tab)((s->tab + FR_TAB_N - 1) % FR_TAB_N)); break;
    case LK_RIGHT:  set_tab(s, (fr_tab)((s->tab + 1) % FR_TAB_N)); break;
    case LK_L:      skip_play(s, -1); break;
    case LK_R:      skip_play(s, 1); break;
    case LK_A:
        /* A 只做一件事：播放/进入当前选中的那一行。
         * 失败态不做特殊重定向——选中行正好是失败那条时，这一下本身就是重试；
         * 想重试固定按 Y（见 toggle_pause 的恢复分支），想换台就上下挪到别的台再按 A。
         * 早前这里在 au_state()==FAILED 时把 A 改成 au_retry()，而 retry 用的是音频层
         * 内部那份 URL，一旦它为空，A 就变成静默空转：列表进不去、台也换不了。 */
        enter(s);
        break;
    case LK_B:      back(s); break;
    case LK_X:      set_off(s, true); break;
    case LK_Y:      toggle_pause(s); break;
    case LK_SELECT: break;   /* 收藏只认长按：按下/松手在 act_key 开头那段接走，这里不该被走到 */
    case LK_START:  menu_open(s, MI_TIMER); break;   /* 唯一菜单入口 */
    /* F(MODE) 与 HOME 单击都不做事：F 留着以后挂快捷功能，HOME 只认长按退出。
     * 菜单入口只有一个（START），不要再接第二条。 */
    case LK_VOLUP:
    case LK_VOLDOWN:
        /* bananad 自己改系统音量：我们立刻读一次只是"先垫上"，它可能比我们晚几毫秒才落盘，
         * 所以再排两次补读（+120 ms、+400 ms），避免上屏短暂显示旧值被当成"刻度不对"。 */
        vol_refresh(s);
        vol_recheck(now_ms());
        break;
    default: break;
    }
}

/* ---------- 定时 / 自动息屏 / 秒针 ---------- */

void act_tick(fr_state *s)
{
    int64_t t = now_ms();

    /* 音量键按下后的两次补读 */
    if (vol_due1 && t >= vol_due1) {
        vol_due1 = 0;
        vol_refresh(s);
    }
    if (vol_due2 && t >= vol_due2) {
        vol_due2 = 0;
        vol_refresh(s);
    }

    /* 每 1.5 s 跟一次系统音量：音量键是 bananad 处理的，我们只负责显示同步
     * （popen 一次脚本，别做太勤；息屏时更不用刷） */
    static int64_t last_vol_ms;
    if (!s->screen_off && t - last_vol_ms > 1500) {
        last_vol_ms = t;
        vol_refresh(s);
    }

    /* 节流后补播最后一次换台 */
    if (g_pending && now_ms() - g_last_commit >= 300)
        commit_play(s);

    /* 菜单「退出回菜单」行的长按 A 判定：按住 FR_LONG_MS 就退，不等松手
     * （和关机倒计时里长按 B 取消同一套，按住时没有新事件，只能在这里补）。 */
    if (s->ov == FR_OV_MENU && s->mi == MI_QUIT && s->menu_a_down) {
        if (t - s->menu_a_down >= FR_LONG_MS) {
            fr_logf("menu: 长按 A 退出回菜单");
            s->menu_a_down = 0;
            s->quit = true;
            return;
        }
        s->dirty_bottom = true;      /* 按住期间提示行要换成「继续按住 A 退出」 */
    }

    /* 长按 SELECT 收藏当前台：按够 FR_LONG_MS 就收藏/取消，不等松手。
     * 短按不动作（按下/松手由 act_key 开头那段记）。组行由 toggle_fav 自己挡掉。 */
    if (s->sel_down && s->ov == FR_OV_NONE && !s->screen_off) {
        if (t - s->sel_down >= FR_LONG_MS) {
            s->sel_down = 0;
            fr_logf("fav: 长按 SELECT 收藏切换");
            toggle_fav(s, s->cur[rows_view(s)]);
        }
    }

    if (s->timer_min > 0 && s->timer_deadline && t >= s->timer_deadline) {
        fr_logf("timer: 到点退出回菜单（定时已清零，下次进入不再自动退出）");
        s->timer_min = 0;
        s->timer_deadline = 0;
        s->saved.timer_min = 0;
        s->quit = true;
        return;
    }

    /* 定时关机到点：先走 5 s 倒计时（B 取消），不当场掉电。
     * 倒计时期间音频继续放，能听出机器要关。 */
    if (s->power_min > 0 && s->power_deadline && s->ov != FR_OV_POWER &&
        t >= s->power_deadline) {
        fr_logf("power: 定时到点，进入 5 s 关机倒计时");
        s->power_deadline = 0;
        s->ov = FR_OV_POWER;
        s->power_fire_at = t + 5000;
        s->power_b_down = 0;
        s->dirty_bottom = true;
    }
    if (s->ov == FR_OV_POWER) {
        /* 长按 B 取消：按住 350 ms 就撤，不等松手——倒计时只有 5 s，等松手再判太迟。
         * 按下/松手本身由 act_key 记；这里只管"按够了没有"。 */
        if (s->power_b_down && t - s->power_b_down >= FR_LONG_MS) {
            fr_logf("power: 长按 B 取消关机");
            s->power_b_down = 0;
            s->power_min = 0;
            s->power_deadline = 0;
            s->power_fire_at = 0;
            s->ov = FR_OV_NONE;
            toast(s, "%s", T(S_T_CANCELED));
            dirty(s);
        } else if (t < s->power_fire_at) {
            s->dirty_bottom = true;      /* 秒数每秒跳一次 */
        } else {
            fr_logf("power: 倒计时结束，软关机");
            s->power_min = 0;
            s->power_deadline = 0;
            s->power_fire_at = 0;
            s->power_b_down = 0;
            s->ov = FR_OV_NONE;
            if (s->screen_off)
                set_off(s, false);       /* 别黑着屏关机：先亮回来 */
            /* 先落盘 + 停流再关机；**不**调 act_shutdown（那里会 uc_free，
             * 万一关不掉还得能继续用列表） */
            /* dry 自测不落盘：免得和正在跑的正式进程抢 state.txt（自测只为验链路） */
            if (!s->power_dry)
                act_save(s);
            au_stop();
            if (s->power_dry) {
                fr_logf("power: [自测] dry 模式，跳过真关机（会关到这里：sync×2 → poweroff）");
                toast(s, "%s", T(S_T_SELFTEST));
                dirty(s);
            } else if (fr_power_off() != 0) {
                toast(s, "%s", T(S_T_POWER_FAIL));
                dirty(s);
            }
        }
    }

    /* 自动息屏只看「多久没操作」，与是否在播无关：息屏后音频照旧、任意键先唤醒，
     * 没必要跟播放状态绑在一起。
     * 关机倒计时（FR_OV_POWER）必须排除：那 5 秒要让人看见「N 秒后关机 · 长按 B 取消」。 */
    if (!s->screen_off && s->auto_off_sec > 0 && s->ov != FR_OV_POWER &&
        t - s->last_input_ms > (int64_t)s->auto_off_sec * 1000) {
        fr_logf("auto: 无操作 %d 秒，自动息屏", s->auto_off_sec);
        set_off(s, true);
    }

    if (s->screen_off && act_backlight() && act_backlight()->count)
        fr_backlight_guard(act_backlight());
    /* 指示灯：判据是「息屏 + 有声」，跟背光解耦——屏黑着但流断了/暂停了要把灯亮回来，
     * 这也是 set_off 那一下看不到的状态。 */
    led_sync(s);

    if (s->toast[0] && t >= s->toast_until) {
        s->toast[0] = 0;
        s->dirty_bottom = true;
    }

    /* 秒表：上屏时间 + 两种定时（退出 / 关机）的倒计时每秒变一次。
     * 条件必须含 power_min：只认 timer_min 时，设了定时关机又没在播，那行会冻住。
     * 菜单开着时两个定时行的值列也在倒计时，同样每秒重画。 */
    static int64_t last_sec = -1;
    if (t / 1000 != last_sec) {
        last_sec = t / 1000;
        if (!s->screen_off &&
            (au_state() == FR_AU_PLAYING || s->timer_min > 0 || s->power_min > 0))
            s->dirty_top = true;
        if (!s->screen_off && s->ov == FR_OV_MENU && (s->timer_min > 0 || s->power_min > 0))
            s->dirty_bottom = true;
        if (s->toast[0])
            s->dirty_bottom = true;
    }

    /* 状态词一变就立刻重画，不等上面那一秒的节拍：
     * 「▶ 播放中 / … 缓冲中 / × 流已断开」是这块屏唯一的状态位，
     * 早 1 秒改口比多刷一帧值钱——流挂住时最忌讳屏上还写着「播放中」。
     * 两屏都标：下屏跟场台右列的 ▶ / … 是同一套词。 */
    static int last_word = -1;
    int word = (int)au_state() * 4 + (au_buffering() ? 2 : 0) + (s->paused ? 1 : 0);
    if (word != last_word) {
        last_word = word;
        s->dirty_top = true;
        s->dirty_bottom = true;
    }
}
