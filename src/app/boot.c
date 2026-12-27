#define _GNU_SOURCE
#include "boot.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "boot_art.h"
#include "ui/i18n.h"
#include "platform/paths.h"
#include "ui/canvas.h"
#include "ui/text.h"
#include "ui/theme.h"

/* 开机动画：纯黑起步，双屏分工——上屏说「我是谁」，下屏说「在干什么」。
 *
 * 通电只有一种做法是对的：从纯黑一点点亮起来。亮底配细横纹像显示器测试画面，
 * 带边框的进度条像现代安装程序，两者都不像 CRT 开机。
 *
 *   0–180ms    纯黑（C_OFF，物理黑，与主题无关），什么都不亮
 *   180–460    一条细亮线从正中长到满宽
 *   460–1160   亮线纵向张开 700 ms，长满整屏
 *   1220–1580  收音机从屏幕上方掉下来（加速下落，不画残影）
 *   1580–1700  触底沉 6 px 再弹回站定，落点下一道影线
 *   1700–2300  字标 FREEDOMRADIO 逐字打出（约 50 ms/字）
 *   2300–2520  FOR BANANAOS + 右下角版本号
 *   1400–3400  一条实心长条从左长满（载入电台表），只在下屏
 *   3400–3600  收尾
 *
 * 收音机是 boot_art.h 里的格子表（与 assets/icon-256.png 同一套像素），
 * 表里存色号不存颜色，所以四套主题自动跟着走。
 * 底色够亮的主题（苔原）张开完成那一刻正好是 C_BG，进界面无痕。
 * 下屏整体晚 BOOT_LAG_MS 上电，两块面板先后通电；两屏各画同一段会一字不差重复两遍。
 * 全程序列只有矩形 + 文字，没有 alpha / 模糊 / 随机数 / 离屏缓冲。
 * 载入台单在动画循环之前跑完（设备上 390 ms 量级），不能夹在动画中间（见 boot_play）。 */

#define T_DARK      180     /* 上电黑场：什么都不亮 */
#define T_LINE      460     /* 拉成横线 */
#define T_FULL      1160    /* 纵向张开完成 = 满屏底色（张开 700 ms，慢慢撑开） */
#define T_DROP_A    1220    /* 收音机开始掉 */
#define T_DROP_B    1580    /* 触底（沉到底那一下） */
#define T_LAND      1700    /* 弹回来站定 */
#define T_TYPE      2300    /* 字标打完 */
#define T_SUB       2520    /* 副标 + 版本号出场 */
#define T_LIT_HOLD  1400    /* 下屏「铺满」这一拍结束：张开到 1160 才刚满屏，同一帧切进载入画面
                             * 的话满屏只存在约 23 ms（1 帧），看着像没铺到边就跳走了。
                             * 这里让满屏亮色保持 240 ms，再用 mix_rgb 淡到 C_BG。 */
#define T_LED       1400    /* 载入长条开始长：铺满的亮色淡到底色之后才出（与 T_LIT_HOLD 同一刻） */
#define T_LED_FULL  3400    /* 长条长满（1.40–3.40 = 2.00 s） */
#define BOOT_END_MS 3600    /* 结束 */
#define BOOT_LAG_MS 120     /* 下屏整体晚 120 ms 上电（两块面板先后通电） */

/* 版本号（大写 V）。 */
#define BOOT_VER    "V1.0"
#define BOOT_MARK   "FREEDOMRADIO"
#define BOOT_SUB    "FOR BANANAOS"

/* 图标尺寸按 640×480 写的，其余分辨率全部走 theme_px 等比。
 * 168 = 原图 192×200 的 7/8：逐格整数映射时每 8 列/行各丢 1 列/行，线条仍是整格、
 * 肉眼与原图一致；改小后字标与副标整体上提，「图标 + 字标 + 副标」上下留白仍相等。
 * 不要再改回 1:1 的 192（那块太满，字标被挤到屏底）。 */
#define MARK_TOP_PX     168     /* 收音机宽度：640 上 168 px（原图 192×200 的 7/8）*/
#define MARK_CY_PX      190     /* 站定中线（168 宽时占 103..278，下面给 48px 字标留位置）*/
#define MARK_WORD_PX    48      /* 字标字号（会被 snap_font 吸到 12 的倍数） */
#define MARK_WORD_Y     296     /* 图标底 278 → 字标墨迹 304 起：间距与原来一样，整块仍居中 */
#define MARK_SUB_Y      350
#define MARK_TRACK      5       /* 字标字距 */

/* 未通电的屏：物理黑，不属于任何主题。
 * 暗底不能跟着主题走：石墨主题里 C_FG 是近白，开屏第一下会整屏白。 */
#define C_OFF       0x000000u

/* 通电亮起来的颜色：
 *  - 底色够亮（苔原 0x91A944）→ 就用底色 C_BG，张开完成 = 主界面底色，进界面**无痕**（本方案的关键取巧）；
 *  - 底色太暗（石墨 0x080808、夜视、深海）→ 纯黑底上张开看不见，改用 C_FG_DIM（次级亮度），
 *    不用 C_FG：那会把整屏拉成纯白，一瞬白闪比现在更刺眼。
 * 判据用亮度，不写主题编号。 */
static uint32_t lit_color(void)
{
    uint32_t bg = C_BG;
    int r = (int)((bg >> 16) & 0xFF), g = (int)((bg >> 8) & 0xFF), b = (int)(bg & 0xFF);
    int lum = (r * 30 + g * 59 + b * 11) / 100;      /* 0..255 */
    return (lum < 0x48) ? C_FG_DIM : C_BG;
}

/* 两色按 k/255 线性插值：k=255 全是 b，k=0 全是 a。
 * 只给"铺满那一拍"用——把满屏亮色淡到 C_BG，避免"灰满屏 → 近黑底"的硬切（无 alpha 也能淡）。 */
static uint32_t mix_rgb(uint32_t a, uint32_t b, int k)
{
    if (k <= 0)
        return a;
    if (k >= 255)
        return b;
    int ar = (int)((a >> 16) & 0xFF), ag = (int)((a >> 8) & 0xFF), ab = (int)(a & 0xFF);
    int br = (int)((b >> 16) & 0xFF), bg = (int)((b >> 8) & 0xFF), bb = (int)(b & 0xFF);
    int r = (ar * (255 - k) + br * k) / 255;
    int g = (ag * (255 - k) + bg * k) / 255;
    int bl = (ab * (255 - k) + bb * k) / 255;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void sleep_ms(int ms)
{
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

/* 载入条：一条实心长条从左长到满，右端外侧一个百分比。
 * 边框 / 底槽 / 条内百分比文字 / 圆角都不要——加了就又变成现代进度条。
 * 条宽先预留 "100%" 的三位数字宽，进度变化时条不会因为数字变宽而左右跳。
 * 粗细 theme_px(10)，左留 theme_px(24)，右侧留出字宽。 */
static void draw_bar(fr_canvas *c, int y, int permille)
{
    if (permille <= 0)
        return;
    if (permille > 1000)
        permille = 1000;

    int pw = tx_width("100%", TH.f_small);
    int bh = theme_px(10);
    int x0 = theme_px(24);
    /* 右边界对齐左边的留白：左右各留 theme_px(24)，条与数字之间 theme_px(10)，
     * 100% 那一下数字右缘才不会贴边出界。 */
    int bw = c->w - x0 * 2 - pw - theme_px(12);

    cv_fill(c, x0, y, bw * permille / 1000, bh, C_FG);

    char buf[8];
    snprintf(buf, sizeof buf, "%d%%", permille / 10);
    tx_draw(c, x0 + bw + theme_px(10), y - (TH.f_small - bh) / 2,
            pw + theme_px(4), buf, TH.f_small, C_FG);   /* 字格在条上垂直居中 */
}

/* 格子表的色号 -> 当前主题的实色。0 是透明（跳过）。
 * **映射按原图的明暗关系走**，不按色号一一对应：图标里屏玻璃是最暗的一档、
 * 屏内亮条是最亮的一档，把两者映到同一头，屏里的细节就糊成一片。
 * 所以：屏玻璃 = 正文色（最暗/最亮的那一端）、屏内亮条 = 底色（另一端）、
 * 机身压到能跟底色分开为止。换主题只换这六个数，图形本身不动。 */
static uint32_t art_color(int v)
{
    switch (v) {
    case 1:
        return C_FG;                          /* 墨：屏框、格栅、字标 */
    case 2:
        return mix_rgb(C_BG, C_FG, 110);      /* 机身：压到能从底色里分出来 */
    case 3:
        return mix_rgb(C_BG, C_FG, 80);       /* 机身亮边：比机身更靠前景 */
    case 4:
        return C_BG;                          /* 屏内亮条：原图最亮 → 用底色当"亮" */
    case 5:
        return C_FG;                          /* 屏玻璃：原图最暗 → 用正文色 */
    case 6:
        return mix_rgb(C_BG, C_FG, 170);      /* 机身暗部 */
    default:
        return 0;                             /* 0 = 不画 */
    }
}

/* 画那台收音机：**逐格**铺格子表（640 上是原图 192×200 的 7/8，格子仍是整 px，
 * 和图标原图同一个形状，只是缩小一档），1024 上每格再按比例取整。
 * 表是按行游程编的，这里顺着游程走，同一段连续同色只发一次 cv_fill。 */
static void draw_radio(fr_canvas *c, int cx, int cy)
{
    int unit = theme_px(MARK_TOP_PX);
    int uh = unit * BOOT_ART_H / BOOT_ART_W;
    int x0 = cx - unit / 2, y0 = cy - uh / 2;
    int k = 0;

    for (int r = 0; r < BOOT_ART_H; r++) {
        int ya = y0 + r * uh / BOOT_ART_H;
        int yb = y0 + (r + 1) * uh / BOOT_ART_H;
        for (int i = 0; i < BOOT_ART_W;) {
            int n = BOOT_RUN_LEN[k];
            int v = BOOT_RUN_COL[k];
            k++;
            if (v) {
                int xa = x0 + i * unit / BOOT_ART_W;
                int xb = x0 + (i + n) * unit / BOOT_ART_W;
                cv_fill(c, xa, ya, xb - xa, yb - ya, art_color(v));
            }
            i += n;
        }
    }
}

/* 带字距的一行字（tx_draw 没有字距参数，字标要 5 px 才透气）。
 * n 只有前几个字被画出来——打字机就靠它。 */
static void draw_tracked(fr_canvas *c, int x, int y, const char *s, int n,
                         int px, int gap, uint32_t col)
{
    char one[2] = {0, 0};
    for (int i = 0; i < n && s[i]; i++) {
        one[0] = s[i];
        tx_draw(c, x, y, tx_width(one, px) + gap, one, px, col);
        x += tx_width(one, px) + gap;
    }
}

static int tracked_width(const char *s, int px, int gap)
{
    char one[2] = {0, 0};
    int wsum = 0;
    for (int i = 0; s[i]; i++) {
        one[0] = s[i];
        wsum += tx_width(one, px) + gap;
    }
    return wsum - gap;
}

/* 落点：0 = 屏外高处，1 = 站定中线。先加速下落，再沉 6 px 弹回。
 * 屏外位置按图标自身高度算：机身下沿要留在屏顶之上 P(16)，否则在「张开完成 → 开始下落」
 * 之间那几帧会在屏幕顶端露出机身底边一条横线（640 上 17 px、1024 上 28 px）。 */
static int mark_center_y(int t)
{
    int cy = theme_px(MARK_CY_PX);
    int uh = theme_px(MARK_TOP_PX) * BOOT_ART_H / BOOT_ART_W;
    int top = -(uh / 2 + theme_px(16));
    if (t <= T_DROP_A)
        return top;
    if (t >= T_LAND)
        return cy;
    if (t < T_DROP_B) {                       /* 加速下落：y ~ p^2 */
        long p = t - T_DROP_A, span = T_DROP_B - T_DROP_A;
        long q = p * p / span;
        return top + (int)((long)(cy + theme_px(6) - top) * q / span);
    }
    {                                          /* 触底后弹回：从沉到底升到站定 */
        long p = t - T_DROP_B, span = T_LAND - T_DROP_B;
        int low = cy + theme_px(6);
        return low - (int)((long)(low - cy) * p / span);
    }
}

/* top：1 = 上屏（CRT + 收音机 + 字标），0 = 下屏（长条） */
static void frame(fr_canvas *c, int t, int top)
{
    const int w = c->w, h = c->h;
    const int cx = w / 2, cy = h / 2;

    /* ①–③ 通电：从**纯黑**一点点亮起来（黑 → 细亮线 → 光栅张开）
     * **开头不画中心亮点**：亮点是**关机**那一下的图像（偏转塌缩 → 光栅收成线 → 收成点），
     * 开机是反过来的——横向扫描先建立、先有一条满宽亮线，再纵向张开。
     * 把点放到开机前面等于把关机倒放过一遍。 */
    if (t < T_FULL) {
        uint32_t lit = lit_color();
        cv_clear(c, C_OFF);
        if (t < T_DARK) {
            /* 真空管刚上电，还没有光栅：整屏物理黑 */
        } else if (t < T_LINE) {
            /* 亮线从正中往两边长到满宽（留 8 px 起点，否则前几帧只有一两个像素，像脏点） */
            int lw = w * (t - T_DARK) / (T_LINE - T_DARK);
            if (lw < theme_px(8))
                lw = theme_px(8);
            cv_fill(c, cx - lw / 2, cy - theme_px(1), lw, theme_px(3), lit);
        } else {
            int hh = (h + theme_px(16)) * (t - T_LINE) / (T_FULL - T_LINE);
            cv_fill(c, 0, cy - hh / 2, w, hh, lit);
        }
        return;
    }

    /* ④ 张开完成。上屏：底就是主界面底色，立刻开始打字标。
     * 下屏：**先让"铺满"这一拍被看见**——满屏亮色保持 + 240 ms 淡到 C_BG，之后才出载入条。
     * （张开到 1160 才满屏，同一帧切画面则满屏只有约 23 ms。） */
    if (top) {
        cv_clear(c, C_BG);
    } else {
        if (t < T_LIT_HOLD) {
            int k = 255 - 255 * (t - T_FULL) / (T_LIT_HOLD - T_FULL);
            cv_clear(c, mix_rgb(C_BG, lit_color(), k));
            return;
        }
        cv_clear(c, C_BG);
    }

    if (top) {
        const int my = mark_center_y(t);
        const int by = theme_px(MARK_CY_PX);

        /* ④ 下落：只画收音机本身。**身后不加横杠/残影**：纯色底上两道横条读起来是
         * 悬空的两根柱子，不像速度线；「砸」的观感交给加速曲线 + 触底沉 6 px + 落点影线。 */
        /* ⑤ 地面影线：下落途中就在落点位置**由窄变宽**地长出来（越接近越宽），触底满宽、
         * 站定后消失。这是「快」和「砸」的唯一提示——影子先到、物件后到，眼睛就认得出是下落。
         * **必须先于收音机画**（物理顺序）：机身砸下去那 120 ms 会盖住自己的影子，抬起来才露出来；
         * 画在机身之后就会在机身下沿横一道黑线。 */
        if (t >= T_DROP_A && t < T_LAND) {
            int unit = theme_px(MARK_TOP_PX);
            int uh = unit * BOOT_ART_H / BOOT_ART_W;
            int halfmax = unit / 2 - theme_px(18);
            int prog = (t < T_DROP_B)
                       ? 256 * (t - T_DROP_A) / (T_DROP_B - T_DROP_A) : 256;
            int half = halfmax * prog / 256;
            if (half > 0)
                cv_fill(c, cx - half, by + uh / 2 + theme_px(3), half * 2,
                        theme_px(3), C_FG_DIM);
        }

        draw_radio(c, cx, my);

        /* ⑥ 字标：站定后逐字打出（T_LAND–T_TYPE，12 字约 50 ms/字），5 px 字距才透气 */
        {
            int px = theme_font(MARK_WORD_PX);
            int gap = theme_px(MARK_TRACK);
            int len = (int)strlen(BOOT_MARK);
            int k = (t - T_LAND) * len / (T_TYPE - T_LAND);
            if (k < 0)
                k = 0;
            if (k > len)
                k = len;
            int full = tracked_width(BOOT_MARK, px, gap);
            int wy = theme_px(MARK_WORD_Y);
            if (k > 0)
                draw_tracked(c, cx - full / 2, wy, BOOT_MARK, k, px, gap, C_FG);
        }

        /* ⑦ 副标 + 版本号：字标打完再出，都用次要色，不抢主字标 */
        if (t >= T_SUB) {
            int sx = theme_font(24);
            int sg = theme_px(MARK_TRACK);
            int sw = tracked_width(BOOT_SUB, sx, sg);
            draw_tracked(c, cx - sw / 2, theme_px(MARK_SUB_Y), BOOT_SUB,
                         (int)strlen(BOOT_SUB), sx, sg, C_FG_DIM);
            tx_draw(c, w - theme_px(24) - tx_width(BOOT_VER, TH.f_small),
                    h - theme_px(44), theme_px(160), BOOT_VER, TH.f_small, C_FG_DIM);
        }
    } else {
        /* ⑤ 长条从左长满 = 载入：只在下屏（下屏本来就是列表页，加载完直接接列表）。
         * 条与一行小字成组，整体压在垂直中线附近：只画一条细线时上下全是底色，
         * 暗主题下看着像「上下各一条黑边」，加一行「载入电台」说明它在干什么。
         * 小字与条用同一组常数定位，改一处两处一起动。 */
        {   /* t >= T_LED 才到这里（更早的时刻在上面 ④ 段就 return 了） */
            const char *hint = T(S_BOOT_LOADING);   /* 载入电台 / LOADING，跟界面语言走 */
            int hw = tx_width(hint, TH.f_small);
            tx_draw(c, (w - hw) / 2, cy - theme_px(30), hw + theme_px(8), hint,
                    TH.f_small, C_FG_DIM);
            draw_bar(c, cy + theme_px(14), 1000 * (t - T_LED) / (T_LED_FULL - T_LED));
        }
    }
}

/* 给 --bootshot 用：按指定时刻渲染一帧，走的就是上面那个真 frame()。
 * 开机动画本身只在真机上跑（要 DRM），所以要在设备上核对它，只能这样离屏渲一份。 */
void boot_render(fr_canvas *c, int t, int top)
{
    frame(c, t, top);
}

void boot_play(fr_drm *drm, void (*load)(void *ctx), void *ctx)
{
    /* 载入台单必须在出第一帧之前做完。
     * 若挂在 t>=T_FULL（张开完成那一下）执行，实测从 1160 ms 起整整 390 ms 一帧都不 present：
     * 下屏晚 BOOT_LAG_MS 上电，会冻结在张开一半的那一帧，恢复时已经跳到后面，
     * 观感就是「张开到一半跳走 / 打不开」。
     * 放这里：DRM 还没 present 过任何东西，屏本来就是黑的，解析耗时完全不可见。 */
    int64_t tl = now_ms();
    fr_logf("boot: 载入开始");

    /* 解析之前先在两屏各出一帧纯黑：不清的话这 ~390 ms 里屏上留着菜单最后一帧的残影
     * （DRM master 刚拿到，back buffer 里还是启动器画的东西）。 */
    for (int i = 0; i < drm->n; i++) {
        int sw = 0, sh = 0, stride = 0;
        uint32_t *back = fr_drm_back(drm, i, &sw, &sh, &stride);
        if (!back)
            continue;
        fr_canvas c;
        cv_attach(&c, sw, sh, stride, back);
        cv_clear(&c, C_OFF);
        fr_drm_present(drm, i);
    }

    if (load)
        load(ctx);
    fr_logf("boot: 载入完成 %lld ms", (long long)(now_ms() - tl));

    int64_t t0 = now_ms();

    for (;;) {
        int64_t t = now_ms() - t0;
        if (t > BOOT_END_MS)
            break;

        for (int i = 0; i < drm->n; i++) {
            int sw = 0, sh = 0, stride = 0;
            uint32_t *back = fr_drm_back(drm, i, &sw, &sh, &stride);
            if (!back)
                continue;
            /* 上屏 = DSI-2（顶部）；判法同 app.c 的 g_top_idx，不写死下标 */
            int top = strstr(drm->s[i].conn_name, "DSI-2") != NULL;
            int tt = top ? (int)t : (int)t - BOOT_LAG_MS;
            if (tt < 0)
                tt = 0;
            theme_init(sw, sh);      /* 两屏可能不同分辨率，逐屏算版式 */
            fr_canvas c;
            cv_attach(&c, sw, sh, stride, back);
            frame(&c, tt, top);
            fr_drm_present(drm, i);
        }

        sleep_ms(16);
    }
    fr_logf("boot: 动画结束 %lld ms", (long long)(now_ms() - t0));
}
