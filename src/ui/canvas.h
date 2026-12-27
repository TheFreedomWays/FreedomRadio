#ifndef FR_CANVAS_H
#define FR_CANVAS_H

#include <stdint.h>
#include "theme.h"

/* 一块 XRGB8888 位图。所有绘制都落在这里，最后由 platform 层整块送上屏。
 * 只有这一层知道"像素怎么摆"；页面不碰指针。
 *
 * stride：一行的像素数（可能是屏幕缓冲的 pitch/4，大于等于 w）。
 * 两种来源：自己 malloc（cv_init）或直接绑到 DRM 后备缓冲（cv_attach，不释放）。 */

typedef struct {
    int w, h;
    int stride;     /* 每行像素数 */
    int own;        /* 1 = px 由自己 malloc，需要释放 */
    uint32_t *px;   /* stride*h，0x00RRGGBB */
} fr_canvas;

int  cv_init(fr_canvas *c, int w, int h);
/* 绑定外部内存（DRM 后备缓冲）：不拷贝、不释放 */
void cv_attach(fr_canvas *c, int w, int h, int stride, uint32_t *px);
void cv_free(fr_canvas *c);

void cv_clear(fr_canvas *c, uint32_t color);
void cv_fill(fr_canvas *c, int x, int y, int w, int h, uint32_t color);
void cv_hline(fr_canvas *c, int x, int y, int w, uint32_t color);
void cv_vline(fr_canvas *c, int x, int y, int h, uint32_t color);

#endif
