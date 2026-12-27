#define _GNU_SOURCE
#include "app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "actions.h"
#include "boot.h"
#include "keytest.h"
#include "pages.h"
#include "ui/i18n.h"
#include "platform/backlight.h"
#include "platform/drm.h"
#include "platform/input.h"
#include "platform/led.h"
#include "platform/paths.h"
#include "ui/canvas.h"
#include "ui/text.h"
#include "ui/theme.h"

/* app.c 持有硬件句柄；actions.c 通过 act_backlight() / act_leds() 拿（息屏用） */
static fr_drm       g_drm;
static fr_backlight g_bl;
static fr_leds      g_led;           /* 机身指示灯：跟背光一起灭/亮 */
static int          g_top_idx = 1;   /* 上屏（DSI-2）在 g_drm.s[] 里的下标 */
static int          g_headless;      /* FR_HEADLESS=1：不碰 DRM、不出画面，只跑状态机 */

fr_backlight *act_backlight(void) { return &g_bl; }
fr_leds      *act_leds(void)      { return &g_led; }

static int64_t mono_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int role_of_screen(int idx) { return idx == g_top_idx ? FR_ROLE_TOP : FR_ROLE_BOTTOM; }

/* 开机动画在雪花段回调这里：台单解析 + 音频起（都慢，正好藏在"没信号的雪花"里） */
static void boot_load(void *p)
{
    fr_state *s = (fr_state *)p;
    act_init(s);
    au_init(100);
}

/* 谁脏了画谁；息屏期间不画（背光已关，画了也看不见） */
static void render(fr_state *s)
{
    if (g_headless) {          /* 开发通道自测：不抢 DRM，也不画 */
        s->dirty_top = s->dirty_bottom = false;
        return;
    }
    if (s->screen_off)
        return;
    for (int i = 0; i < g_drm.n && i < FR_MAX_SCREENS; i++) {
        int role = role_of_screen(i);
        int need = (role == FR_ROLE_TOP) ? s->dirty_top : s->dirty_bottom;
        if (!need)
            continue;
        int w = 0, h = 0, stride = 0;
        uint32_t *back = fr_drm_back(&g_drm, i, &w, &h, &stride);
        if (!back)
            continue;
        theme_init(w, h);
        fr_canvas c;
        cv_attach(&c, w, h, stride, back);
        pages_render(s, role, &c);
        fr_drm_present(&g_drm, i);
    }
    s->dirty_top = s->dirty_bottom = false;
}

/* 长按 ↑↓←→ 连发：按住 450 ms 后每 90 ms 一次（6 行列表靠它快速跳） */
static void key_repeat(fr_state *s, fr_input *in)
{
    static const fr_key keys[4] = { LK_UP, LK_DOWN, LK_LEFT, LK_RIGHT };
    static int64_t t0[4], next[4];
    int64_t t = mono_ms();
    for (int i = 0; i < 4; i++) {
        if (fr_input_held(in, keys[i])) {
            if (!t0[i]) {
                t0[i] = t;
                next[i] = t + 450;
            } else if (t >= next[i]) {
                act_key(s, keys[i], 1);
                next[i] = t + 90;
            }
        } else {
            t0[i] = 0;
        }
    }
}

int fr_app_run(void)
{
    fr_log_open();
    fr_logf("=== freedom-radio 启动 ===");
    fr_logf("theme: %d (%s)", theme_palette_auto(fr_data_dir()), theme_palette_name());
    fr_logf("lang: %d (%s)", i18n_load(fr_data_dir()), i18n_name(i18n_lang()));

    /* fr_state 里有 200 条收藏 + 20 条最近（每条 1.2 KB），放 BSS 不放栈 */
    static fr_state st;
    memset(&st, 0, sizeof st);

    /* FR_HEADLESS=1：开发通道里跑状态机用（不抢 DRM master，不碰背光）。
     * 为什么要有：菜单占着 DRM 时直接跑二进制抢不到显示，而验定时/关机这类逻辑
     * 根本不需要画面；靠它才能从命令通道无人值守跑一遍。 */
    g_headless = getenv("FR_HEADLESS") != NULL;
    if (g_headless) {
        fr_logf("app: FR_HEADLESS=1（不碰 DRM，只跑状态机）");
    } else {
        /* fr_drm_open 成功时返回可用屏数（2），失败才返回 -1 —— 别写成 != 0 */
        if (fr_drm_open(&g_drm) < 0) {
            fr_logf("app: DRM 打不开，退出");
            return 1;
        }
        for (int i = 0; i < g_drm.n; i++)
            if (strstr(g_drm.s[i].conn_name, "DSI-2"))
                g_top_idx = i;
    }

    fr_backlight_init(&g_bl);
    fr_leds_init(&g_led);       /* 记下每个灯的原始亮度，息屏/退出时按它还原 */

    fr_input in;
    int ndev = fr_input_open(&in);
    fr_logf("app: 输入设备 %d", ndev);

    char font_rel[512];
    snprintf(font_rel, sizeof font_rel, "%s/assets/fonts/main.ttf", fr_app_dir());
    const char *fonts[3] = { FONT_PATH_SYS, FONT_PATH_SYS2, font_rel };
    tx_init_paths(fonts, 3);

    /* 开机动画：CRT 通电 → 雪花里同步解析台单 → 字标（见 boot.c 时间轴）。
     * headless 不画屏，直接按老办法初始化。 */
    if (g_headless) {
        act_init(&st);
        au_init(100);   /* 衰减交给系统混音，mpv 保持 100 */
    } else {
        boot_play(&g_drm, boot_load, &st);
    }
    st.dirty_top = st.dirty_bottom = true;
    render(&st);

    int kt_prev = 0;
    while (!st.quit) {
        int kt_on = st.ov == FR_OV_KEYTEST;
        if (kt_on != kt_prev) {         /* 进出测试台时开关软连发 */
            fr_input_repeat(&in, !kt_on);
            kt_prev = kt_on;
        }

        fr_key k;
        int pressed = 0;
        if (fr_input_poll(&in, &k, &pressed, 20) == 1) {
            if (kt_on) {
                int rk = 0, rc = 0;
                const char *rdev = "?";
                fr_input_last(&in, &rk, &rc, &rdev);
                kt_key(&st, k, pressed, rk, rc, rdev);
            } else {
                act_key(&st, k, pressed);
            }
        }
        if (!kt_on)
            key_repeat(&st, &in);
        au_tick();

        if (st.ov == FR_OV_KEYTEST)
            kt_tick(&st);
        act_tick(&st);
        render(&st);
        /* 跑马灯：这一帧真有长字在滚，就把那块屏继续标脏，下一轮接着画。
         * 渲染是「谁脏画谁」，少了这步滚动只会走第一帧就停住。 */
        if (!g_headless && !st.screen_off) {
            if (pages_need_anim(FR_ROLE_TOP))
                st.dirty_top = true;
            if (pages_need_anim(FR_ROLE_BOTTOM))
                st.dirty_bottom = true;
        }
    }

    fr_logf("app: 退出（quit）");
    if (st.screen_off)
        fr_backlight_unblank(&g_bl);
    fr_leds_on(&g_led);         /* 退出时无条件把灯点回来：系统状态指示，不能被 app 带走 */
    act_shutdown(&st);
    if (ndev)
        fr_input_close(&in);
    fr_drm_close(&g_drm);
    return 0;
}
