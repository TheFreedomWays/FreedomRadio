/*
 * canvas —— 一块 32 位像素缓冲（XRGB8888），页面先画在这里再整块推给 DRM。
 *
 * 之所以自己管内存、不直接画进 DRM 的 mmap：一屏要双缓冲，
 * 「先清底再排字再覆状态」这种中间态落在自己内存里才不会撕屏；
 * 翻页失败时还能拿干净的目标缓冲整块重画一遍。
 *
 * 寻址一律 `px + y * stride`，不要写成 `y * w`：stride 来自 DRM dumb buffer
 * 的 pitch（驱动给的值，通常等于宽，但不保证），cv_attach 就是给这种外部缓冲用的。
 */
#define _GNU_SOURCE
#include "canvas.h"

#include <stdlib.h>
#include <string.h>

/* 自持内存的缓冲；失败返回 -1（调用方当致命错误处理，没有画不出屏还能跑的情况）。 */
int cv_init(fr_canvas *c, int w, int h)
{
    c->w = w;
    c->h = h;
    c->stride = w;
    c->own = 1;
    c->px = calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    return c->px ? 0 : -1;
}

/* 接管一块外来内存（DRM 的两张 dumb buffer）：own=0，cv_free 不会去 free 它。 */
void cv_attach(fr_canvas *c, int w, int h, int stride, uint32_t *px)
{
    c->w = w;
    c->h = h;
    c->stride = stride > 0 ? stride : w;
    c->own = 0;
    c->px = px;
}

void cv_free(fr_canvas *c)
{
    if (c->own)
        free(c->px);
    c->px = NULL;
    c->w = c->h = c->stride = 0;
    c->own = 0;
}

void cv_clear(fr_canvas *c, uint32_t color)
{
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * c->stride;
        for (int x = 0; x < c->w; x++)
            row[x] = color;
    }
}

void cv_fill(fr_canvas *c, int x, int y, int w, int h, uint32_t color)
{
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = x + w > c->w ? c->w : x + w;
    int y1 = y + h > c->h ? c->h : y + h;
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int yy = y0; yy < y1; yy++) {
        uint32_t *row = c->px + (size_t)yy * c->stride;
        for (int xx = x0; xx < x1; xx++)
            row[xx] = color;
    }
}

void cv_hline(fr_canvas *c, int x, int y, int w, uint32_t color)
{
    cv_fill(c, x, y, w, 1, color);
}

void cv_vline(fr_canvas *c, int x, int y, int h, uint32_t color)
{
    cv_fill(c, x, y, 1, h, color);
}
