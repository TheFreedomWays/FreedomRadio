#ifndef FR_PAGES_H
#define FR_PAGES_H

#include "state.h"
#include "ui/canvas.h"

/* 画两块屏。上屏只读状态，下屏是全部交互。
 * 版式常数按 640×480 写基准值，全部经 theme_px() 缩放（预留 RG DS Plus）。 */

#define FR_ROLE_TOP 0      /* DSI-2：正在听什么 */
#define FR_ROLE_BOTTOM 1   /* DSI-1：想听什么 */

void pages_render(fr_state *s, int role, fr_canvas *c);

/* 上一帧这块屏是不是有长文字在滚（跑马灯）。app.c 用它把该屏一直标脏，
 * 因为渲染是「谁脏画谁」，不标脏滚动只走第一帧。 */
int pages_need_anim(int role);

/* 版式查询 */
int pages_rows_per_page(void);

#endif
