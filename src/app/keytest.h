#ifndef FR_KEYTEST_H
#define FR_KEYTEST_H

#include "state.h"
#include "platform/input.h"
#include "ui/canvas.h"

/* 按键测试台（真机验收用）。
 *
 * 每个键一个格子，要求每项按 3 次，格子上显示原始 code + 映射结果，
 * 一眼能看出「按的是 A、程序认为是 B」这种错。
 *
 * 交互：菜单 →「按键测试」进入；每项按 3 次；长按 F 1.5 秒退出；全部过完 3 秒自动返回。
 * 上屏只显示状态，下屏是格子。 */

void kt_enter(fr_state *s);
/* 返回 1 表示这次事件被测试台吃掉（调用方不再交给 act_key） */
int  kt_key(fr_state *s, fr_key k, int pressed, int raw_kind, int raw_code, const char *dev);
void kt_tick(fr_state *s);
void kt_render(fr_state *s, int role, fr_canvas *c);

#endif
