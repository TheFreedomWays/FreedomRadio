#ifndef FR_INPUT_H
#define FR_INPUT_H

#include <stdint.h>

/* 按键：直接读 /dev/input/event*，按"能力"挑设备而不是写死路径/名字
 * （资料说 rocknix-singleadc-joypad，这台机器实测是 retrogame_joypad）。
 * 手柄、音量键、HOME 键、合盖开关可以分布在不同设备上，这里一起收。 */

typedef enum {
    LK_NONE = 0,
    LK_UP, LK_DOWN, LK_LEFT, LK_RIGHT,
    LK_A, LK_B, LK_X, LK_Y, LK_L, LK_R,
    LK_START, LK_SELECT,
    LK_MENU,        /* F / 菜单键 */
    LK_HOME,
    LK_VOLUP, LK_VOLDOWN,
    LK_L3, LK_R3,   /* 左/右摇杆按下（BTN_THUMBL/THUMBR，实测 317/318） */
    LK_LID,         /* 合盖开合，pressed=1 为合上 */
    LK_COUNT
} fr_key;

/* 原始事件种类：测试台要区分"十字键"和"摇杆"（两者最终都折成方向键），
 * 也要区分"哪个设备"（HOME 来自 adc-keys-home，音量来自 gpio-keys-volume）。 */
typedef enum {
    FR_RAW_KEY = 0,     /* EV_KEY */
    FR_RAW_AXIS_X,      /* EV_ABS / ABS_X */
    FR_RAW_AXIS_Y,      /* EV_ABS / ABS_Y */
    FR_RAW_AXIS_RX,     /* EV_ABS / ABS_RX（右摇杆） */
    FR_RAW_AXIS_RY,     /* EV_ABS / ABS_RY */
    FR_RAW_SW           /* EV_SW */
} fr_raw_kind;

#define FR_MAX_DEV 24

typedef struct {
    int  fd[FR_MAX_DEV];
    char name[FR_MAX_DEV][32];
    int  n;
    unsigned char held[(LK_COUNT + 7) / 8];

    /* 这台机器的十字键不是按键，是两根模拟轴（实测 event7 只有 ABS_X/Y）。
     * 所以要自己带死区把轴值折成方向，并记住当前方向好发"松开"。 */
    int  ax, ay;                /* 左摇杆当前方向 LK_LEFT/RIGHT、LK_UP/DOWN 或 LK_NONE */
    int  rax, ray;              /* 右摇杆当前方向 */
    int  thr_x, thr_y;          /* 死区阈值（轴值绝对值超过它才算按下） */
    int  min_x, max_x, min_y, max_y;
    int  thr_rx, thr_ry, min_rx, max_rx, min_ry, max_ry;

    /* 方向键长按连发：驱动不发 val=2（实测十字键只报按下/松开），
     * 所以自己按时间补重复事件，否则按住不动。 */
    int  rep_key;
    int  rep_code;
    int64_t rep_next_ms;
    int  rep_off;               /* 1 = 关闭软连发（按键测试台要求"每按一次算一次"） */

    /* HOME 的长按判定：单击不做事、长按退出回菜单（开菜单只有 START）。
     * 它是全表唯一的长按键，
     * 所以只压这一个键，其余键仍然按下即响应（零延迟）。
     * 按下先压着，FR_LONG_MS 内松开按单击交出去；超时按长按交出去（pressed=2），
     * 长按之后松手不再补一次单击。 */
    int  dly_key;               /* 待定键，LK_NONE = 没有 */
    int64_t dly_ms;
    int  dly_long;              /* 1 = 长按已经发过 */

    /* 最近一次交出去的事件的原始信息（测试台显示用，普通运行时没人看） */
    int  last_kind;
    int  last_code;
    char last_dev[32];
} fr_input;

int  fr_input_open(fr_input *in);    /* 返回打开的设备数，0 表示没找到任何输入 */
void fr_input_close(fr_input *in);
/* 等一个事件（最多 timeout_ms）；返回 1 有事件、0 超时、-1 出错。
 * pressed 三态：0 = 松开，1 = 按下，2 = 长按（只有 HOME 按住超过 FR_LONG_MS）。
 * 长按消费掉这次按下的单击，松手时不会再给一个 pressed=1。 */
/* 长按阈值：全工程只有这一个数。
 * 用在四处：HOME 长按退出、菜单「退出回菜单」长按 A、关机倒计时长按 B 取消、长按 SELECT 收藏。
 * 不要另写一个 350 / 500 之类的值——四个键的长按必须同手感。 */
#define FR_LONG_MS 600
int  fr_input_poll(fr_input *in, fr_key *k, int *pressed, int timeout_ms);
int  fr_input_held(const fr_input *in, fr_key k);
/* 软连发开关：测试台里关掉，否则按住方向会一次填满 3 次 */
void fr_input_repeat(fr_input *in, int on);
/* 取最近一次事件的原始种类/code/设备名 */
void fr_input_last(const fr_input *in, int *kind, int *code, const char **dev);

#endif
