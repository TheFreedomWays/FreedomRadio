#define _GNU_SOURCE
#include "text.h"
#include "ft_dyn.h"
#include "../platform/paths.h"

#include <stdlib.h>
#include <string.h>

#define CACHE_MAX 2048   /* 768 时滚几十屏台名就撑满（实测），翻三倍够用 */

typedef struct {
    uint32_t cp;
    int px;
    int w, h;        /* 位图尺寸 */
    int left, top;   /* 相对基线的偏移 */
    int adv;         /* 前进量（像素） */
    unsigned char *bits;  /* 8bpp alpha，w*h */
    int used;
} glyph;

static glyph g_cache[CACHE_MAX];
static int g_ready;
static int g_warned;

/* ---------- UTF-8 ---------- */

static const char *utf8_next(const char *s, uint32_t *out)
{
    const unsigned char *p = (const unsigned char *)s;
    uint32_t cp;
    int n;

    if (p[0] < 0x80) { *out = p[0]; return s + 1; }
    if ((p[0] & 0xE0) == 0xC0) { cp = p[0] & 0x1F; n = 1; }
    else if ((p[0] & 0xF0) == 0xE0) { cp = p[0] & 0x0F; n = 2; }
    else if ((p[0] & 0xF8) == 0xF0) { cp = p[0] & 0x07; n = 3; }
    else { *out = 0xFFFD; return s + 1; }   /* 半个字符：给一个替换符，不吞后续 */

    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *out = 0xFFFD; return s + i; }
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    *out = cp;
    return s + n + 1;
}

/* ---------- 字形缓存 ---------- */

static void glyph_release(glyph *g)
{
    free(g->bits);
    memset(g, 0, sizeof *g);
}

static glyph *glyph_get(uint32_t cp, int px)
{
    if (!g_ready)
        return NULL;

    for (int i = 0; i < CACHE_MAX; i++)
        if (g_cache[i].used && g_cache[i].cp == cp && g_cache[i].px == px)
            return &g_cache[i];

    ft_gmetrics m;
    if (ft_dyn_glyph(cp, px, &m) != 0)
        return NULL;

    int slot = -1;
    for (int i = 0; i < CACHE_MAX; i++)
        if (!g_cache[i].used) { slot = i; break; }
    if (slot < 0) {
        /* 缓存满了：整表释放重来。成千上万个台名滚下来必然撑满。
         * 不能直接 return NULL——新字既不画、adv 又退化成 px*3/5，
         * 结果是列表滚到后面开始缺字，折行/截断位置全算错。 */
        for (int i = 0; i < CACHE_MAX; i++)
            if (g_cache[i].used)
                glyph_release(&g_cache[i]);
        slot = 0;
    }
    glyph *g = &g_cache[slot];
    g->cp = cp;
    g->px = px;
    g->w = m.w;
    g->h = m.h;
    g->left = m.left;
    g->top = m.top;
    g->adv = m.adv;
    if (g->w > 0 && g->h > 0 && m.bits) {
        g->bits = malloc((size_t)g->w * g->h);
        if (!g->bits) { memset(g, 0, sizeof *g); return NULL; }
        int pitch = m.pitch;
        /* freetype 的 gray bitmap：pitch 可能为负（自下而上） */
        for (int r = 0; r < g->h; r++) {
            const unsigned char *src = m.bits + (pitch >= 0 ? r * pitch : (g->h - 1 - r) * (-pitch));
            memcpy(g->bits + (size_t)r * g->w, src, (size_t)g->w);
        }
    }
    g->used = 1;
    return g;
}

/* ---------- 公共接口 ---------- */

int tx_init_paths(const char *const *paths, int n)
{
    if (ft_dyn_open() != 0) {
        fr_logf("text: freetype 加载失败（无 libfreetype.so.6）");
        return -1;
    }
    for (int i = 0; i < n; i++) {
        if (!paths[i] || !paths[i][0])
            continue;
        long ng = 0;
        if (ft_dyn_open_face(paths[i], &ng) == 0) {
            g_ready = 1;
            fr_logf("text: font %s glyphs=%ld", paths[i], ng);
            return 0;
        }
    }
    fr_logf("text: 没有可用字体（试了 %d 个路径）— 进入占位模式", n);
    g_ready = 0;
    return -1;
}

int tx_line_height(int px) { return px + px / 3; }

int tx_width(const char *utf8, int px)
{
    int w = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp;
        p = utf8_next(p, &cp);
        glyph *g = glyph_get(cp, px);
        w += g ? g->adv : (px * 3) / 5;
    }
    return w;
}

static void blend_glyph(fr_canvas *c, glyph *g, int x, int y, uint32_t color)
{
    if (!g->bits || g->w <= 0 || g->h <= 0)
        return;
    uint32_t cr = (color >> 16) & 0xFF, cg = (color >> 8) & 0xFF, cb = color & 0xFF;

    for (int r = 0; r < g->h; r++) {
        int ty = y + r;
        if ((unsigned)ty >= (unsigned)c->h)
            continue;
        for (int col = 0; col < g->w; col++) {
            int tx = x + col;
            if ((unsigned)tx >= (unsigned)c->w)
                continue;
            unsigned a = g->bits[(size_t)r * g->w + col];
            if (!a)
                continue;
            uint32_t *d = &c->px[(size_t)ty * c->w + tx];
            uint32_t dr = (*d >> 16) & 0xFF, dg = (*d >> 8) & 0xFF, db = *d & 0xFF;
            dr = (cr * a + dr * (255 - a)) / 255;
            dg = (cg * a + dg * (255 - a)) / 255;
            db = (cb * a + db * (255 - a)) / 255;
            *d = (dr << 16) | (dg << 8) | db;
        }
    }
}

/* 同 blend_glyph，但落笔横向限制在 [x0,x1) 内。滚动时一头是左边界、
 * 一头是右边界，两头都得裁，不然字会画到面板外或者压到右边的序号/码率上。 */
static void blend_x(fr_canvas *c, glyph *g, int x, int y, uint32_t color, int x0, int x1)
{
    if (!g->bits || g->w <= 0 || g->h <= 0)
        return;
    uint32_t cr = (color >> 16) & 0xFF, cg = (color >> 8) & 0xFF, cb = color & 0xFF;

    for (int r = 0; r < g->h; r++) {
        int ty = y + r;
        if ((unsigned)ty >= (unsigned)c->h)
            continue;
        for (int col = 0; col < g->w; col++) {
            int tx = x + col;
            if (tx < x0 || tx >= x1 || (unsigned)tx >= (unsigned)c->w)
                continue;
            unsigned a = g->bits[(size_t)r * g->w + col];
            if (!a)
                continue;
            uint32_t *d = &c->px[(size_t)ty * c->w + tx];
            uint32_t dr = (*d >> 16) & 0xFF, dg = (*d >> 8) & 0xFF, db = *d & 0xFF;
            dr = (cr * a + dr * (255 - a)) / 255;
            dg = (cg * a + dg * (255 - a)) / 255;
            db = (cb * a + db * (255 - a)) / 255;
            *d = (dr << 16) | (dg << 8) | db;
        }
    }
}

int tx_draw(fr_canvas *c, int x, int y, int maxw, const char *utf8, int px, uint32_t color)
{
    int cx = x;
    int limit = x + maxw;
    int base = y + px;   /* y 是行顶，转成基线 */

    if (!g_ready) {
        if (!g_warned) { fr_logf("text: 占位模式（无字体文件）"); g_warned = 1; }
        const char *p = utf8;
        while (*p) {
            uint32_t cp;
            p = utf8_next(p, &cp);
            int adv = (px * 3) / 5;
            if (cx + adv > limit)
                break;
            cv_fill(c, cx + 1, y + px / 6, adv - 2, px - px / 3, (color & 0xFFFFFF) | 0);
            cx += adv;
        }
        return cx;
    }

    /* 先量一遍判断是否需要省略号 */
    const char *p = utf8;
    int need = tx_width(utf8, px);
    int ell = tx_width("…", px);
    int budget = need > maxw ? maxw - ell : maxw;
    int right = x + budget;            /* 这一行的硬右边界，整个循环里不变 */

    while (*p) {
        uint32_t cp;
        const char *next = utf8_next(p, &cp);
        glyph *g = glyph_get(cp, px);
        int adv = g ? g->adv : (px * 3) / 5;
        if (cx + adv > right)
            break;
        if (g)
            blend_glyph(c, g, cx + g->left, base - g->top, color);
        cx += adv;
        p = next;
    }
    if (need > maxw) {
        glyph *g = glyph_get(0x2026, px);
        if (g) blend_glyph(c, g, cx + g->left, base - g->top, color);
        else cv_fill(c, cx + 2, y + px / 2, px / 3, 2, color);
    }
    return cx;
}

/* 折行：先按宽度把能放下的字切出来画一行，剩下的交给末行（由 tx_draw 截断补省略号）。
 * 只有 maxlines 行，多出来的字宁可省掉也不压到下一行去。 */
int tx_draw_wrap(fr_canvas *c, int x, int y, int maxw, const char *s,
                 int px, int lh, int maxlines, uint32_t color)
{
    if (!s || !s[0] || maxw <= 0 || maxlines < 1)
        return 0;

    const char *p = s;
    int line = 0;
    char buf[768];

    while (*p && line < maxlines) {
        if (line == maxlines - 1) {      /* 末行：整串交出去，装不下它会补省略号 */
            tx_draw(c, x, y + line * lh, maxw, p, px, color);
            return line + 1;
        }
        int w = 0;
        const char *q = p;
        const char *brk = NULL;          /* 最近一个空格后的位置，用来别把英文单词劈开 */
        while (*q) {
            uint32_t cp;
            const char *n = utf8_next(q, &cp);
            glyph *g = glyph_get(cp, px);
            int adv = g ? g->adv : (px * 3) / 5;
            if (w + adv > maxw)
                break;
            w += adv;
            q = n;
            if (cp == ' ')
                brk = n;
        }
        if (*q && brk && brk - p > (q - p) / 2)
            q = brk;                     /* 断在空格处，别出现 "Gr / assland" 这种劈词 */
        if (q == p)                      /* 一个字都放不下：别死循环 */
            break;
        int n = (int)(q - p);
        if (n > (int)sizeof buf - 1)
            n = (int)sizeof buf - 1;
        memcpy(buf, p, (size_t)n);
        buf[n] = 0;
        tx_draw(c, x, y + line * lh, maxw, buf, px, color);
        p = q;
        while (*p == ' ')
            p++;
        line++;
    }
    return line;
}

/* 墨迹横向范围（相对笔位）：[l, r)。字格宽是全字的前进量、含左右 bearing，
 * 所以「按字格居中」时墨迹会偏左 1–2 px（「菜单」两字：字格 48、墨迹 46，
 * 墨迹心 318.5 而条带心 320）。横向居中也必须按墨迹来，同纵向那条口径。 */
static void ink_span(const char *utf8, int px, int *l, int *r)
{
    int pen = 0, mn = 0, mx = 0, any = 0;
    const char *p = utf8;
    while (*p) {
        uint32_t cp;
        p = utf8_next(p, &cp);
        glyph *g = glyph_get(cp, px);
        int adv = g ? g->adv : (px * 3) / 5;
        if (g && g->bits && g->w > 0) {
            int gl = pen + g->left, gr = gl + g->w;
            if (!any || gl < mn) mn = gl;
            if (!any || gr > mx) mx = gr;
            any = 1;
        }
        pen += adv;
    }
    if (!any) { mn = 0; mx = pen; }
    *l = mn;
    *r = mx;
}

int tx_width_ink(const char *utf8, int px)
{
    int l, r;
    ink_span(utf8, px, &l, &r);
    return r - l;
}

/* 按墨迹左对齐：墨迹左边界正好落在 x（字格起点 = x - 左 bearing）。
 * 提示行要「段与段之间的间距一致」就得用它——
 * 直接 tx_draw 排在上一段的字格末尾时，每段首字的 left bearing 各不相同，
 * 累积下来间距看着一顿一顿的。 */
void tx_draw_ink_left(fr_canvas *c, int x, int y, const char *utf8, int px, uint32_t color)
{
    int l, r;
    ink_span(utf8, px, &l, &r);
    /* 传满宽：传墨迹宽会让 tx_draw 以为放不下、补个省略号上去 */
    tx_draw(c, x - l, y, tx_width(utf8, px), utf8, px, color);
}

/* 对外暴露墨迹左右界（相对笔位）：分段排版要靠它把「第一段的墨迹左边界」
 * 对到其它行同一个左边界上（别的行是 tx_draw 按笔位对齐的，
 * 墨迹左边界 = 笔位 + 左 bearing，直接用 P(16) 当墨迹左界会整体偏左 2–4 px）。 */
void tx_ink_bounds(const char *utf8, int px, int *l, int *r)
{
    if (!utf8 || !utf8[0]) {
        if (l) *l = 0;
        if (r) *r = 0;
        return;
    }
    int a = 0, b = 0;
    ink_span(utf8, px, &a, &b);
    if (l) *l = a;
    if (r) *r = b;
}

void tx_draw_center(fr_canvas *c, int x, int y, int w, const char *utf8, int px, uint32_t color){
    int tw = tx_width(utf8, px);
    int l, r;
    ink_span(utf8, px, &l, &r);
    /* 让墨迹中点落在条带中点：三步合成一步算，只取整一次。
     * 拆成 `(w - tw)/2 + ((tw - iw)/2 - l)` 会把两个半像素各截断一次，
     * 三格 tab 每格都往左偏 1–1.8 px；合成后带 +1 四舍五入，正好落在格心。 */
    int iw = r - l;
    int tx = x + (w - iw + 1) / 2 - l;
    if (tx < x) tx = x;
    tx_draw(c, tx, y, tw, utf8, px, color);
}

/* 只量不画：这段字在 maxw × maxlines 里放不放得下。
 * 折行判断必须和 tx_draw_wrap 一字一致（同一处断行规则），否则会出现
 * 「以为放得下、画的时候被截」——底部省略号就是这么来的。 */
int tx_need_scroll(const char *s, int px, int maxw, int maxlines)
{
    if (!s || !s[0] || maxw <= 0 || maxlines < 1)
        return 0;

    const char *p = s;
    int line = 0;
    while (*p && line < maxlines) {
        if (line == maxlines - 1)        /* 末行整串交出去：还超宽就是要滚 */
            return tx_width(p, px) > maxw;
        int w = 0;
        const char *q = p;
        const char *brk = NULL;
        while (*q) {
            uint32_t cp;
            const char *n = utf8_next(q, &cp);
            glyph *g = glyph_get(cp, px);
            int adv = g ? g->adv : (px * 3) / 5;
            if (w + adv > maxw)
                break;
            w += adv;
            q = n;
            if (cp == ' ')
                brk = n;
        }
        if (*q && brk && brk - p > (q - p) / 2)
            q = brk;
        if (q == p)
            return 1;
        p = q;
        while (*p == ' ')
            p++;
        line++;
    }
    return 0;
}

/* 横向滚动（跑马灯）：宽 ≤ maxw 就当作普通一行画；超了按 off 像素左移，
 * 画到右边界再从头接上（首尾留两个字的空隙，免得尾巴粘着开头）。
 * off 由页面层按时间算并取模，text 层不知道时间。
 * 只在 text 层实现一次，页面层不要自己算逐字位置（同 tx_draw_wrap 的规矩）。 */
void tx_draw_scroll(fr_canvas *c, int x, int y, int maxw, const char *s, int px, int off,
                    uint32_t color)
{
    if (!s || !s[0] || maxw <= 0)
        return;
    int tw = tx_width(s, px);
    if (tw <= maxw || !g_ready) {
        tx_draw(c, x, y, maxw, s, px, color);
        return;
    }

    int gap = px * 2;
    int cycle = tw + gap;
    off %= cycle;
    if (off < 0)
        off += cycle;

    int base = y + px;
    int right = x + maxw;
    for (int pass = 0; pass < 2; pass++) {
        int cx = x - off + (pass ? cycle : 0);
        const char *p = s;
        while (*p) {
            uint32_t cp;
            const char *n = utf8_next(p, &cp);
            glyph *g = glyph_get(cp, px);
            int adv = g ? g->adv : (px * 3) / 5;
            if (cx >= right)
                break;
            if (g && cx + adv > x)
                blend_x(c, g, cx + g->left, base - g->top, color, x, right);
            cx += adv;
            p = n;
        }
    }
}
