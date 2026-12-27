#ifndef FR_EVDEV_UAPI_H
#define FR_EVDEV_UAPI_H

/* evdev 的最小定义（照抄 linux/input.h），理由同 kms_uapi.h：
 * 编译机不必有内核头，运行时只跟 /dev/input/event* 打交道。 */

#include <stdint.h>
#include <sys/ioctl.h>

#define EV_SYN 0x00
#define EV_KEY 0x01
#define EV_ABS 0x03
#define EV_SW  0x05

#define KEY_MAX 0x2ff
#define SW_MAX  0x0f

struct fr_input_event {
    long   tv_sec;
    long   tv_usec;
    uint16_t type;
    uint16_t code;
    int32_t  value;
};

#define EVIOCGNAME(len)      _IOC(_IOC_READ, 'E', 0x06, len)
#define EVIOCGBIT(ev, len)   _IOC(_IOC_READ, 'E', 0x20 + (ev), len)

/* 用得到的键码 */
#define KEY_ESC        1
#define KEY_ENTER      28
#define KEY_SPACE      57
#define KEY_UP         103
#define KEY_DOWN       108
#define KEY_LEFT       105
#define KEY_RIGHT      106
#define KEY_HOME       102
#define KEY_BACK       158
#define KEY_HOMEPAGE   172
#define KEY_VOLUMEDOWN 114
#define KEY_VOLUMEUP   115
#define KEY_POWER      116
#define KEY_SLEEP      142
#define KEY_PLAYPAUSE  164
#define KEY_NEXTSONG   163
#define KEY_PREVIOUSSONG 165

#define BTN_A      0x130 /* BTN_SOUTH */
#define BTN_B      0x131 /* BTN_EAST  */
#define BTN_C      0x132
#define BTN_X      0x133 /* BTN_NORTH */
#define BTN_Y      0x134 /* BTN_WEST  */
#define BTN_Z      0x135
#define BTN_TL     0x136
#define BTN_TR     0x137
#define BTN_TL2    0x138
#define BTN_TR2    0x139
#define BTN_SELECT 0x13a
#define BTN_START  0x13b
#define BTN_MODE   0x13c
#define BTN_THUMBL 0x13d
#define BTN_THUMBR 0x13e
#define BTN_TRIGGER_HAPPY1 0x220   /* 实测这台十字键就是这四个 */
#define BTN_TRIGGER_HAPPY2 0x221
#define BTN_TRIGGER_HAPPY3 0x222
#define BTN_TRIGGER_HAPPY4 0x223

#define ABS_MAX   0x3f
#define ABS_HAT0X 0x10
#define ABS_HAT0Y 0x11
#define ABS_X     0x00
#define ABS_Y     0x01
#define ABS_RX    0x03   /* 右摇杆 X（实测 joypad 上有） */
#define ABS_RY    0x04   /* 右摇杆 Y */

#define SW_LID 0x00

/* 取某个 ABS 轴的取值范围（EVIOCGABS(code)）：摇杆换算方向要用到量程与死区 */
struct fr_input_absinfo {
    int32_t value;
    int32_t minimum;
    int32_t maximum;
    int32_t fuzz;
    int32_t flat;
    int32_t resolution;
};
#define EVIOCGABS(abs) _IOC(_IOC_READ, 'E', 0x40 + (abs), sizeof(struct fr_input_absinfo))

#endif
