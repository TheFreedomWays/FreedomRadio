#ifndef FR_I18N_H
#define FR_I18N_H

/* 界面语言：唯一真源（和 theme.c 管配色一样，这里只管字）。
 *
 * 约定：
 *   - 两套：简体中文（默认，1）/ English（2），菜单里「语言」一行左右拨切换，立即生效；
 *   - 落盘 `<data>/lang.txt`（一个数字），下次启动继续用；不写进 state.txt（那是播放状态，
 *     语言属于「这台机器怎么配的」，跟 theme.txt 一个性质）；
 *   - 想临时看另一套：`FR_LANG=2` 环境变量（截图/开机帧验收用，不落盘）；
 *   - 页面里不出现中文字面量，全部走 `T(S_xxx)`；只有日志（fr_logf）保持中文。
 *
 * 英文一律大写短句（复古机面板风格），并且要能塞进 640 的列表/提示行：
 * 提示行四段合起来是整行居中，太长就会挤（`hint_segs` 放不下会退回单串）。
 * 数据（台名、组名、流内标题）不翻译。 */

#define FR_LANG_ZH 1
#define FR_LANG_EN 2

enum {
    /* 上屏状态 */
    S_PLAYING = 0,      /* ▶ 播放中 */
    S_CONNECTING,       /* … 连接中 */
    S_FAILED,           /* × 连不上 */
    S_IDLE,             /* · 未播放 */
    S_PAUSED,           /* 已暂停 */
    S_NOSTATION,        /* 未选择电台 */
    S_PICK_ONE,         /* 从下屏选一台开始 */
    S_TIMER_PRE_OFF,    /* 底行定时前缀「关机」 */
    S_TIMER_PRE_EXIT,   /* 底行定时前缀「退出」 */
    S_FMT_CONN_SEC,     /* … 连接中 %ds */
    S_BUFFERING,        /* … 缓冲中（播放中但 mpv 在等缓存） */
    /* 失败原因（与 data/audio.c 的 fr_rsn 一一对应） */
    S_RSN_TIMEOUT,      /* 连接超时 */
    S_RSN_URL,          /* 地址打不开 */
    S_RSN_DECODE,       /* 解码失败 */
    S_RSN_STREAM_END,   /* 流已断开 */
    S_RSN_UNKNOWN,      /* 连不上 */
    /* 下屏 */
    S_TAB_STATIONS,     /* 电台 */
    S_TAB_FAV,          /* 收藏 */
    S_TAB_RECENT,       /* 最近 */
    S_FMT_N_STN,        /* %d 台 */
    S_FMT_N_ITEM,       /* %d 项 */
    S_TAB_MENU,         /* 菜单 */
    S_FMT_SETTINGS,     /* 设置 · %d 项 */
    S_CRUMB_ROOT,       /* 面包屑第一段：电台 */
    S_FMT_CRUMB_STN,    /*  · %d 台（尾巴那个台数） */
    S_CRUMB_NO_TABLE,   /* 电台 · 没有电台表 */
    S_FMT_CRUMB_FAV,    /* 收藏 · %d 台 */
    S_FMT_CRUMB_RECENT, /* 最近 · %d 台 */
    /* 菜单行 */
    S_M_TIMER,          /* 定时退出 */
    S_M_POWER,          /* 定时关机 */
    S_M_AUTOOFF,        /* 自动息屏 */
    S_M_VOL,            /* 音量 */
    S_M_THEME,          /* 主题 */
    S_M_LANG,           /* 语言 */
    S_M_TUNE,           /* 换台声 */
    S_M_QUIT,           /* 退出回菜单 */
    S_ON,               /* 开（换台声等开关行只给这一个正词） */
    S_SET,              /* 已设置（A 确认时的一句话） */
    /* 菜单/提示里的值 */
    S_ALWAYS,           /* 常亮 */
    S_FMT_MIN,          /* %d 分钟 */
    S_FMT_MIN_SHORT,    /* %d 分 */
    S_FMT_SEC,          /* %d 秒 */
    S_OFF,              /* 关 */
    S_FMT_LEFT,         /* %d:%02d 后 */
    /* 提示行（分段的键名） */
    S_H_PLAY,           /* A 播放 */
    S_H_PAUSE,          /* Y 暂停 */
    S_H_FAV,            /* 长按 SELECT 收藏 */
    S_H_BACK,           /* B 返回 */
    S_H_ENTER,          /* A 进入 */
    S_H_NOLINK,         /* 连不上 */
    S_H_RETRY,          /* A 重试 */
    S_H_OTHER,          /* 或换一台 */
    S_H_HOLD_A_QUIT,    /* 长按 A 退出回菜单 · B 关 */
    S_H_KEEP_A,         /* 继续按住 A 退出 */
    S_H_LR,             /* 左右改 */
    S_H_OK,             /* A 确认 */
    S_H_CLOSE,          /* B 关 */
    S_FMT_POWER_SEC,    /* %d 秒后关机 */
    S_H_HOLD_B,         /* 长按 B 取消 */
    S_H_KEEP_B,         /* 继续按住 B 取消 */
    /* 空态 */
    S_E_FAV,            /* 还没有收藏 · 长按 SELECT 加入 */
    S_E_RECENT,         /* 还没有播放记录 */
    S_E_NO_TABLE,       /* 把电台表放进 stations/ 目录 */
    S_E_EMPTY_GROUP,    /* 这个组里没有台 */
    /* toast */
    S_T_LIST,           /* 电台表 %d 台 · %d 组 */
    S_T_NO_JSON,        /* 没读到 stations 下的 json */
    S_T_URL_LONG,       /* 链接太长，不记入最近 */
    S_T_PAUSED,         /* 已暂停 · 流量已停 */
    S_T_RESUMED,        /* 继续播放 */
    S_T_UNFAV,          /* 已取消收藏 */
    S_T_FAV_LONG,       /* 链接太长，收藏不了 */
    S_FMT_FAV_FULL,     /* 收藏满了（%d） */
    S_FMT_FAVED,        /* 已收藏 · %d 台 */
    S_FMT_TIMER_SET,    /* 定时 %d 分钟后退出 */
    S_T_TIMER_OFF,      /* 定时已关 */
    S_FMT_POWER_SET,    /* 定时关机：%d 分钟后关机 */
    S_T_POWER_OFF,      /* 定时关机已关 */
    S_FMT_SCREEN_MIN,   /* 无操作 %d 分钟后息屏 */
    S_FMT_SCREEN_SEC,   /* 无操作 %d 秒后息屏 */
    S_T_AT_TOP,         /* 已到顶 · 长按 HOME 退出 */
    S_T_CANCELED,       /* 已取消关机 */
    S_T_SELFTEST,       /* 自测通过 · 未真关 */
    S_T_POWER_FAIL,     /* 关机失败 · 看日志 */
    /* 开机动画 / 其它 */
    S_BOOT_LOADING,     /* 载入电台 */
    S_LANG_ZH,          /* 中文（两种语言下都这样写，自己认自己） */
    S_LANG_EN,          /* English */
    S_N
};

/* 1 = 中文（默认） 2 = English；越界一律夹回中文 */
void        i18n_set(int lang);
int         i18n_lang(void);
const char *i18n_name(int lang);          /* 「中文」/「English」 */
/* 读 FR_LANG 环境变量 → <data>/lang.txt → 默认中文；返回生效值 */
int         i18n_load(const char *data_dir);
/* 写 <data>/lang.txt；返回写入值 */
int         i18n_save(const char *data_dir, int lang);
const char *T(int id);

#endif
