#ifndef FR_ACTIONS_H
#define FR_ACTIONS_H

#include "state.h"
#include "platform/input.h"

/* 按键、定时、息屏这些交互动作都收在这里。
 * pages.c 只画，actions.c 只改状态，app.c 只管循环和上屏。 */

void act_init(fr_state *s);
void act_save(fr_state *s);
void act_shutdown(fr_state *s);

void act_key(fr_state *s, fr_key k, int pressed);
/* 每帧调一次：判断长按、定时到点、息屏计时（没有新事件时也要走） */
void act_tick(fr_state *s);

#endif
