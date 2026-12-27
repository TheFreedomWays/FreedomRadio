/* 界面语言表：一个 id 两行字。加词只加在末尾（id 是顺序下标）。
 * 英文尽量短、全大写（复古机面板风格），并且先按 640 的提示行/列表宽验过能放下。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui/i18n.h"

typedef struct {
    const char *zh;
    const char *en;
} fr_msg;

static const fr_msg MSG[S_N] = {
    [S_PLAYING]        = { "▶ 播放中", "▶ PLAYING" },
    [S_CONNECTING]     = { "… 连接中", "… CONNECTING" },
    [S_FAILED]         = { "× 连不上", "× NO LINK" },
    [S_IDLE]           = { "· 未播放", "· IDLE" },
    [S_PAUSED]         = { "已暂停", "PAUSED" },
    [S_NOSTATION]      = { "未选择电台", "NO STATION" },
    [S_PICK_ONE]       = { "从下屏选一台开始", "PICK ONE BELOW" },
    [S_TIMER_PRE_OFF]  = { "关机", "OFF" },
    [S_TIMER_PRE_EXIT] = { "退出", "EXIT" },
    [S_FMT_CONN_SEC]   = { "… 连接中 %ds", "… CONNECTING %ds" },
    [S_BUFFERING]      = { "… 缓冲中", "… BUFFERING" },

    [S_RSN_TIMEOUT]    = { "连接超时", "TIMEOUT" },
    [S_RSN_URL]        = { "地址打不开", "BAD URL" },
    [S_RSN_DECODE]     = { "解码失败", "DECODE FAIL" },
    [S_RSN_STREAM_END] = { "流已断开", "STREAM ENDED" },
    [S_RSN_UNKNOWN]    = { "连不上", "NO LINK" },

    [S_TAB_STATIONS]   = { "电台", "STATIONS" },
    [S_TAB_FAV]        = { "收藏", "FAVORITES" },
    [S_TAB_RECENT]     = { "最近", "RECENT" },
    [S_FMT_N_STN]      = { "%d 台", "%d CH" },
    [S_FMT_N_ITEM]     = { "%d 项", "%d ITEMS" },
    [S_TAB_MENU]       = { "设置", "SETTINGS" },
    [S_FMT_SETTINGS]   = { "设置 · %d 项", "SETTINGS · %d" },
    [S_CRUMB_ROOT]     = { "电台", "STATIONS" },
    [S_FMT_CRUMB_STN]  = { " · %d 台", " · %d CH" },
    [S_CRUMB_NO_TABLE] = { "电台 · 没有电台表", "STATIONS · NO TABLE" },
    [S_FMT_CRUMB_FAV]  = { "收藏 · %d 台", "FAVORITES · %d" },
    [S_FMT_CRUMB_RECENT] = { "最近 · %d 台", "RECENT · %d" },

    [S_M_TIMER]        = { "定时退出", "EXIT TIMER" },
    [S_M_POWER]        = { "定时关机", "POWER OFF" },
    [S_M_AUTOOFF]      = { "自动息屏", "SCREEN OFF" },
    [S_M_VOL]          = { "音量", "VOLUME" },
    [S_M_THEME]        = { "主题", "THEME" },
    [S_M_LANG]         = { "语言", "LANGUAGE" },
    [S_M_TUNE]         = { "换台声", "TUNE FX" },
    [S_M_QUIT]         = { "退出回菜单", "QUIT APP" },
    [S_ON]             = { "开", "ON" },
    [S_SET]            = { "已设置", "SET" },

    [S_ALWAYS]         = { "常亮", "ALWAYS" },
    [S_FMT_MIN]        = { "%d 分钟", "%d MIN" },
    [S_FMT_MIN_SHORT]  = { "%d 分", "%d MIN" },
    [S_FMT_SEC]        = { "%d 秒", "%d S" },
    [S_OFF]            = { "关", "OFF" },
    [S_FMT_LEFT]       = { "%d:%02d 后", "%d:%02d LEFT" },

    [S_H_PLAY]         = { "A 播放", "A PLAY" },
    [S_H_PAUSE]        = { "Y 暂停", "Y PAUSE" },
    [S_H_FAV]          = { "长按 SELECT 收藏", "HOLD SELECT FAV" },
    [S_H_BACK]         = { "B 返回", "B BACK" },
    [S_H_ENTER]        = { "A 进入", "A OPEN" },
    [S_H_NOLINK]       = { "连不上", "NO LINK" },
    [S_H_RETRY]        = { "Y 重试", "Y RETRY" },
    [S_H_OTHER]        = { "或换一台", "OR PICK ANOTHER" },
    [S_H_HOLD_A_QUIT]  = { "长按 A 退出回菜单 · B 关", "HOLD A TO QUIT · B CLOSE" },
    [S_H_KEEP_A]       = { "继续按住 A 退出", "KEEP HOLDING A" },
    [S_H_LR]           = { "左右改", "LEFT/RIGHT" },
    [S_H_OK]           = { "A 确认", "A OK" },
    [S_H_CLOSE]        = { "B 关", "B CLOSE" },
    [S_FMT_POWER_SEC]  = { "%d 秒后关机", "%d S TO POWER OFF" },
    [S_H_HOLD_B]       = { "长按 B 取消", "HOLD B TO CANCEL" },
    [S_H_KEEP_B]       = { "继续按住 B 取消", "KEEP HOLDING B" },

    [S_E_FAV]          = { "还没有收藏 · 长按 SELECT 加入", "NO FAVORITES · HOLD SELECT" },
    [S_E_RECENT]       = { "还没有播放记录", "NO HISTORY YET" },
    [S_E_NO_TABLE]     = { "把电台表放进 stations/ 目录", "PUT JSON IN stations/" },
    [S_E_EMPTY_GROUP]  = { "这个组里没有台", "NO STATIONS HERE" },

    [S_T_LIST]         = { "电台表 %d 台 · %d 组", "%d STN · %d GROUPS" },
    [S_T_NO_JSON]      = { "没读到 stations 下的 json", "NO JSON IN stations/" },
    [S_T_URL_LONG]     = { "链接太长，不记入最近", "URL TOO LONG FOR RECENTS" },
    [S_T_PAUSED]       = { "已暂停 · 流量已停", "PAUSED · STREAM STOPPED" },
    [S_T_RESUMED]      = { "继续播放", "RESUMED" },
    [S_T_UNFAV]        = { "已取消收藏", "UNFAVORITED" },
    [S_T_FAV_LONG]     = { "链接太长，收藏不了", "URL TOO LONG TO SAVE" },
    [S_FMT_FAV_FULL]   = { "收藏满了（%d）", "FAVORITES FULL (%d)" },
    [S_FMT_FAVED]      = { "已收藏 · %d 台", "SAVED · %d" },
    [S_FMT_TIMER_SET]  = { "定时 %d 分钟后退出", "EXIT IN %d MIN" },
    [S_T_TIMER_OFF]    = { "定时已关", "TIMER OFF" },
    [S_FMT_POWER_SET]  = { "定时关机：%d 分钟后关机", "POWER OFF IN %d MIN" },
    [S_T_POWER_OFF]    = { "定时关机已关", "TIMER OFF" },
    [S_FMT_SCREEN_MIN] = { "无操作 %d 分钟后息屏", "SCREEN OFF AFTER %d MIN" },
    [S_FMT_SCREEN_SEC] = { "无操作 %d 秒后息屏", "SCREEN OFF AFTER %d S" },
    [S_T_AT_TOP]       = { "已到顶 · 长按 HOME 退出", "TOP LEVEL · HOLD HOME TO QUIT" },
    [S_T_CANCELED]     = { "已取消关机", "CANCELED" },
    [S_T_SELFTEST]     = { "自测通过 · 未真关", "SELFTEST OK" },
    [S_T_POWER_FAIL]   = { "关机失败 · 看日志", "POWER OFF FAILED" },

    [S_BOOT_LOADING]   = { "载入电台", "LOADING" },
    [S_LANG_ZH]        = { "中文", "中文" },
    [S_LANG_EN]        = { "English", "English" },
};

static int g_lang = FR_LANG_ZH;

void i18n_set(int lang)
{
    g_lang = (lang == FR_LANG_EN) ? FR_LANG_EN : FR_LANG_ZH;
}

int i18n_lang(void)
{
    return g_lang;
}

const char *i18n_name(int lang)
{
    return (lang == FR_LANG_EN) ? MSG[S_LANG_EN].zh : MSG[S_LANG_ZH].zh;
}

const char *T(int id)
{
    if (id < 0 || id >= S_N)
        return "";
    return (g_lang == FR_LANG_EN) ? MSG[id].en : MSG[id].zh;
}

int i18n_save(const char *data_dir, int lang)
{
    i18n_set(lang);
    char p[512];
    snprintf(p, sizeof p, "%s/lang.txt", data_dir);
    FILE *f = fopen(p, "w");
    if (f) {
        fprintf(f, "%d\n", g_lang);
        fclose(f);
    }
    return g_lang;
}

int i18n_load(const char *data_dir)
{
    /* 环境变量优先：截图/开机帧验收要在一台机器上出两套图，不能改设备配置 */
    const char *e = getenv("FR_LANG");
    if (e && *e) {
        if (*e == '2' || *e == 'e' || *e == 'E')
            g_lang = FR_LANG_EN;
        else
            g_lang = FR_LANG_ZH;
        return g_lang;
    }
    char p[512];
    snprintf(p, sizeof p, "%s/lang.txt", data_dir);
    FILE *f = fopen(p, "r");
    if (!f)
        return g_lang;
    int v = 0;
    if (fscanf(f, "%d", &v) == 1)
        i18n_set(v);
    fclose(f);
    return g_lang;
}
