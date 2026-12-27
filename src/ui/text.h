#ifndef FR_TEXT_H
#define FR_TEXT_H

#include <stdint.h>
#include "canvas.h"

/* 字体渲染：freetype + 字体文件。系统自带那份像素字体有 CJK，优先用它，
 * 取不到才退回随包字体；路径来自 theme.h 的 FONT_PATH_REL。
 * 字体缺失时不崩：按方块占位画出正确宽度，日志里写一次原因。 */

/* 依次尝试多个路径，第一个能打开的胜出；0 成功，-1 = 字体缺失（进占位模式） */
int  tx_init_paths(const char *const *paths, int n);

int  tx_line_height(int px);
int  tx_width(const char *utf8, int px);
/* 墨迹宽（首字左 bearing 到末字右边界）。字格宽含左右 bearing、比墨迹宽 2–4 px，
 * 要「看着居中」「下划线正好框住字」都按墨迹算，别用 tx_width。 */
int  tx_width_ink(const char *utf8, int px);
/* 从 (x,y) 画一行（y 为行顶）；超出 maxw 就截断并补省略号；返回实际结束 x */
int  tx_draw(fr_canvas *c, int x, int y, int maxw, const char *utf8, int px, uint32_t color);
/* 居中画在 [x, x+w) 区间内：按**墨迹**居中，不按字格（按字格会偏左 1–2 px） */
void tx_draw_center(fr_canvas *c, int x, int y, int w, const char *utf8, int px, uint32_t color);
/* 按墨迹左对齐：墨迹左边界落在 x（提示行分段排版用它，间距才均匀） */
void tx_draw_ink_left(fr_canvas *c, int x, int y, const char *utf8, int px, uint32_t color);
/* 墨迹左右界（相对笔位）：要跟别的行「看起来同一个左边界」时，
 * 别把 P(16) 当墨迹左界，得先取左 bearing（别的行是 tx_draw 按笔位对齐的） */
void tx_ink_bounds(const char *utf8, int px, int *l, int *r);
/* 折行画：按 maxw 断行、最多 maxlines 行、每行间隔 lh；末行装不下就截断补省略号。
 * 站点表的名字中位数 18 个汉字，24px 一行只放得下 11 个，所以列表必须能折两行。 */
int  tx_draw_wrap(fr_canvas *c, int x, int y, int maxw, const char *utf8,
                  int px, int lh, int maxlines, uint32_t color);
/* 只量不画：这段字在 maxw × maxlines 里放不下就返回 1（页面改用滚动兜底）。
 * 断行规则与 tx_draw_wrap 完全一致。 */
int  tx_need_scroll(const char *utf8, int px, int maxw, int maxlines);
/* 横向滚动（跑马灯）：宽 ≤ maxw 就是普通一行；超了按 off 像素左移、首尾循环。
 * off 由调用方按时间算（text 层不碰时间）。 */
void tx_draw_scroll(fr_canvas *c, int x, int y, int maxw, const char *utf8, int px, int off,
                    uint32_t color);

#endif
