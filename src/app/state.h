#ifndef FR_STATE_H
#define FR_STATE_H

#include <stdbool.h>
#include <stdint.h>

/* 音量显示用：把系统读回的 0..100 吸附到最近的 5%（= 20 档的整数倍）。
 * 系统 amixer -M 在 256 个 raw 级上取整，set 75% 会读回 74、set 95% 读回 96；
 * 那是 ≤0.375 dB 的量化零头，界面按档位显示，不复述它。 */
static inline int fr_vol_shown(int v)
{
    int d = (v + 2) / 5;
    if (d < 0) d = 0;
    if (d > 20) d = 20;
    return d * 5;
}

#include "data/audio.h"
#include "data/store.h"
#include "data/usercat.h"

/* 全局状态的唯一真源（不散装 static）。
 *
 * 双屏分工：
 *   上屏 = 只回答「我在听什么」；
 *   下屏 = 只负责「我想听什么」，三个 tab 的列表。
 * 输入只走按键（平台不提供触摸）。
 *
 * 数据只有一套：<data>/stations 下的 *.json（格式见 README「Stations」一节）。
 * 没有「内置库 / 用户库」两套，uc_ok = 0 就是「没有电台表」，
 * 此时「电台」tab 显示空态提示，不退化到别的东西上。 */

typedef enum {
    FR_TAB_LIST = 0,     /* 电台：唯一数据源 */
    FR_TAB_FAV,
    FR_TAB_RECENT,
    FR_TAB_N
} fr_tab;

/* 视图键：每个「能上下滚的列表」各有独立光标/滚动位置，切来切去不丢。
 * 电台 tab 的每一层各自一套（my_cur / my_scr 按下标存）。 */
enum {
    V_LIST = 0,
    V_FAV,
    V_RECENT,
    V_N
};

typedef enum {
    FR_OV_NONE = 0,
    FR_OV_MENU,
    FR_OV_KEYTEST,     /* 按键测试台（app/keytest.c），占满两屏 */
    FR_OV_POWER        /* 关机倒计时（5 s，长按 B 取消） */
} fr_overlay;

/* 按键测试台的格子数（每项要按 3 次） */
#define FR_KT_N 28

typedef struct {
    unsigned char cnt[FR_KT_N];
    int   last;             /* 最近命中的格子，-1 = 还没按过 */
    int   last_kind;        /* FR_RAW_KEY / FR_RAW_AXIS_X / FR_RAW_AXIS_Y / FR_RAW_SW */
    int   last_code;        /* 原始 code */
    int   last_mapped;      /* 程序把它当成哪个 fr_key */
    int   last_unknown;     /* 1 = 这一下没对上任何格子 */
    char  last_dev[32];
    int   done;
    int64_t done_at;
    int64_t f_down;         /* F 按下的时刻（长按退出） */
} fr_kt;

/* 菜单项 = 显示顺序。
 * 不放「重载电台表」（退出再进就重载）和「立即息屏」（与 X 键重复）。
 * 按键测试没有菜单入口，验收时用 `FR_KEYTEST=1` 起一次（见 act_init）。 */
enum {
    MI_TIMER = 0,        /* 到点退出回菜单，不关机 */
    MI_POWER,            /* 到点关机（5 s 倒计时，B 取消） */
    MI_AUTOOFF,          /* 无操作息屏（配置，落盘延续） */
    MI_VOL,
    MI_THEME,
    MI_LANG,             /* 界面语言 中文 / English（落 <data>/lang.txt） */
    MI_TUNE,             /* 换台声 开/关（落 <data>/tune.txt，改完立即生效） */
    MI_QUIT,
    MI_N
};

/* 上屏台名/链接按最长的实际数据留量：实测台名最长 142 字节、链接最长 7833 字节。
 * 链接必须完整保留 —— 截断就是一条播不出来的地址。 */
#define FR_NOW_NAME 192
#define FR_NOW_URL  8192

typedef struct {
    /* 导航 */
    fr_tab   tab;
    int      cur[V_N];       /* 各视图光标 */
    int      scr[V_N];       /* 各视图首行 */

    /* 播放 */
    char     now_name[FR_NOW_NAME];
    char     now_url[FR_NOW_URL];
    char     now_sub[64];    /* 分组路径「中国 · 国家台」，没进组就是空 */
    int      now_pos;        /* 本组第几台（1 起），0 = 不知道 */
    int      now_cnt;        /* 本组共几台 */

    /* 屏幕 */
    bool     screen_off;
    bool     paused;         /* 暂停即断流：暂停时流已停，恢复靠 URL 重连 */

    /* 定时 / 息屏 */
    int      timer_min;      /* 0 = 关 */
    int64_t  timer_deadline; /* 单调时钟 ms */
    int      power_min;      /* 定时关机 0 = 关；与 timer_min 互斥，也是一次性 */
    int64_t  power_deadline;
    int64_t  power_fire_at;  /* 倒计时终点（ov == FR_OV_POWER 时有效） */
    int64_t  power_b_down;   /* 倒计时里 B 被按下的时刻（0 = 没按），长按 FR_LONG_MS 取消 */
    int64_t  menu_a_down;    /* 菜单「退出回菜单」行 A 被按下的时刻（0 = 没按），长按才退 */
    int64_t  sel_down;       /* SELECT 被按下的时刻（0 = 没按），长按才收藏；短按不动作 */
    bool     power_dry;      /* FR_POWER_DRY=1：走到关机那一步只记日志，不真关（自测用） */
    int      auto_off_sec;   /* 0 = 常亮 */
    int64_t  last_input_ms;

    /* 覆盖层 */
    fr_overlay ov;
    int        mi;

    /* 提示条 */
    char       toast[64];
    int64_t    toast_until;

    fr_kt    kt;             /* 按键测试台状态 */

    bool     demo;           /* --shot / --film 预览：按正在播渲染，图上才看得见 ON AIR */
    char     demo_title[96]; /* 预览用的流内标题；空串时上屏照「拿不到标题」画 — */
    bool     dirty_top, dirty_bottom;
    bool     quit;

    /* 数据 */
    fr_item    fav[FR_FAV_MAX];
    int        nfav;
    fr_item    recent[FR_RECENT_MAX];
    int        nrecent;
    fr_saved   saved;
    int        vol;          /* 系统音量 0..100（感知曲线；读不到时才是 mpv 音量） */

    /* 电台表（唯一数据源） */
    fr_usercat uc;
    bool       uc_ok;
    int        my_node;                    /* 当前所在组节点，UC_ROOT = 根层 */
    int        my_depth;                   /* 进了几层 */
    int        my_cur[FR_UC_LV + 1];       /* 每层的光标，进出组时压/弹 */
    int        my_scr[FR_UC_LV + 1];
} fr_state;

#endif
