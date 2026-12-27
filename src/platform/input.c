#define _GNU_SOURCE
#include "input.h"
#include "evdev_uapi.h"
#include "paths.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BIT_ISSET(bits, i) (((bits)[(i) / 8] >> ((i) % 8)) & 1)


static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* 只有方向键需要连发；A/B/X/Y 按一次算一次 */
static int is_dir(fr_key k)
{
    return k == LK_UP || k == LK_DOWN || k == LK_LEFT || k == LK_RIGHT;
}

static fr_key map_key(uint16_t code)
{
    switch (code) {
    /* 实测：这台十字键报的是 BTN_TRIGGER_HAPPY1..4（不是 KEY_*，也不是 HAT） */
    case BTN_TRIGGER_HAPPY1: return LK_UP;
    case BTN_TRIGGER_HAPPY2: return LK_DOWN;
    case BTN_TRIGGER_HAPPY3: return LK_LEFT;
    case BTN_TRIGGER_HAPPY4: return LK_RIGHT;

    case KEY_UP:    return LK_UP;
    case KEY_DOWN:  return LK_DOWN;
    case KEY_LEFT:  return LK_LEFT;
    case KEY_RIGHT: return LK_RIGHT;

    /* 这台实测：304=SOUTH(下)、305=EAST(右)、307=NORTH(上)、308=WEST(左)。
     * ANBERNIC 的丝印是 A 在右、B 在下 → A=EAST、B=SOUTH（与常见 Nintendo 相反）。 */
    case BTN_B:             return LK_A;   /* EAST */
    case BTN_A:             return LK_B;   /* SOUTH */
    case BTN_X:             return LK_X;   /* NORTH */
    case BTN_Y:             return LK_Y;   /* WEST */
    case BTN_C:             return LK_X;
    case BTN_TL: case BTN_TL2: return LK_L;
    case BTN_TR: case BTN_TR2: return LK_R;
    case BTN_START:         return LK_START;
    case BTN_SELECT:        return LK_SELECT;
    case BTN_MODE:          return LK_MENU;
    case BTN_Z:             return LK_HOME;   /* adc-keys-home */
    case BTN_THUMBL:        return LK_L3;     /* 左摇杆按下 */
    case BTN_THUMBR:        return LK_R3;     /* 右摇杆按下 */

    case KEY_ENTER:         return LK_A;      /* 键盘/其它设备兜底 */
    case KEY_SPACE:         return LK_B;
    case KEY_ESC:           return LK_B;
    case KEY_BACK:          return LK_B;

    case KEY_HOMEPAGE: case KEY_HOME: return LK_HOME;
    case KEY_VOLUMEUP:      return LK_VOLUP;
    case KEY_VOLUMEDOWN:    return LK_VOLDOWN;
    default:                return LK_NONE;
    }
}

/* 轴值折算成方向。fin 为这台的量程与死区，hat 用固定 ±1。 */
static fr_key dir_from_axis(int axis, int32_t value, const fr_input *in)
{
    int center, thr;
    if (axis == ABS_X || axis == ABS_Y) {
        int mn = axis == ABS_X ? in->min_x : in->min_y;
        int mx = axis == ABS_X ? in->max_x : in->max_y;
        thr = axis == ABS_X ? in->thr_x : in->thr_y;
        center = (mn + mx) / 2;
        int d = value - center;
        if (thr <= 0)
            return LK_NONE;
        if (d > thr)
            return axis == ABS_X ? LK_RIGHT : LK_DOWN;
        if (d < -thr)
            return axis == ABS_X ? LK_LEFT : LK_UP;
        return LK_NONE;
    }
    if (axis == ABS_RX || axis == ABS_RY) {
        int mn = axis == ABS_RX ? in->min_rx : in->min_ry;
        int mx = axis == ABS_RX ? in->max_rx : in->max_ry;
        thr = axis == ABS_RX ? in->thr_rx : in->thr_ry;
        center = (mn + mx) / 2;
        int d = value - center;
        if (thr <= 0)
            return LK_NONE;
        if (d > thr)
            return axis == ABS_RX ? LK_RIGHT : LK_DOWN;
        if (d < -thr)
            return axis == ABS_RX ? LK_LEFT : LK_UP;
        return LK_NONE;
    }
    /* ABS_HAT0X/Y：-1/0/1 */
    if (axis == ABS_HAT0X)
        return value < 0 ? LK_LEFT : value > 0 ? LK_RIGHT : LK_NONE;
    if (axis == ABS_HAT0Y)
        return value < 0 ? LK_UP : value > 0 ? LK_DOWN : LK_NONE;
    return LK_NONE;
}

static void set_held(fr_input *in, fr_key k, int on)
{
    if (k == LK_NONE)
        return;
    unsigned char mask = (unsigned char)(1u << (k % 8));
    if (on)
        in->held[k / 8] |= mask;
    else
        in->held[k / 8] &= (unsigned char)~mask;
}

void fr_input_repeat(fr_input *in, int on) { in->rep_off = !on; }

void fr_input_last(const fr_input *in, int *kind, int *code, const char **dev)
{
    if (kind) *kind = in->last_kind;
    if (code) *code = in->last_code;
    if (dev)  *dev = in->last_dev;
}

int fr_input_held(const fr_input *in, fr_key k)
{
    if (k == LK_NONE)
        return 0;
    return (in->held[k / 8] >> (k % 8)) & 1;
}

int fr_input_open(fr_input *in)
{
    memset(in, 0, sizeof *in);
    for (int i = 0; i < FR_MAX_DEV; i++)
        in->fd[i] = -1;

    DIR *d = opendir("/dev/input");
    if (!d) {
        fr_logf("input: /dev/input: %s", strerror(errno));
        return 0;
    }

    struct dirent *de;
    while ((de = readdir(d)) && in->n < FR_MAX_DEV) {
        if (strncmp(de->d_name, "event", 5) != 0)
            continue;

        char path[64];
        snprintf(path, sizeof path, "/dev/input/%s", de->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;

        unsigned char evbits[(EV_SW + 8) / 8 + 1] = {0};
        if (ioctl(fd, EVIOCGBIT(0, sizeof evbits), evbits) < 0) {
            close(fd);
            continue;
        }
        unsigned char keybits[KEY_MAX / 8 + 1];
        memset(keybits, 0, sizeof keybits);
        int has_key = BIT_ISSET(evbits, EV_KEY);
        int has_abs = BIT_ISSET(evbits, EV_ABS);
        int has_sw  = BIT_ISSET(evbits, EV_SW);
        if (!has_key && !has_abs && !has_sw) {
            close(fd);
            continue;
        }
        if (has_key)
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keybits), keybits);

        /* 只留能产出「我们认识的键」的设备（手柄、gpio-keys、HOME 的 adc-keys） */
        int useful = 0;
        for (int code = 0; code <= KEY_MAX && has_key; code++)
            if (BIT_ISSET(keybits, code) && map_key((uint16_t)code) != LK_NONE) {
                useful = 1;
                break;
            }
        if (!useful && has_abs) {
            unsigned char absbits[ABS_HAT0Y / 8 + 1];
            memset(absbits, 0, sizeof absbits);
            ioctl(fd, EVIOCGBIT(EV_ABS, sizeof absbits), absbits);
            if (BIT_ISSET(absbits, ABS_HAT0X) || BIT_ISSET(absbits, ABS_HAT0Y))
                useful = 1;
        }
        if (!useful && has_sw) {
            unsigned char swbits[SW_MAX / 8 + 1];
            memset(swbits, 0, sizeof swbits);
            ioctl(fd, EVIOCGBIT(EV_SW, sizeof swbits), swbits);
            if (BIT_ISSET(swbits, SW_LID))
                useful = 1;
        }
        if (!useful) {
            close(fd);
            continue;
        }

        char name[64] = "?";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);

        /* 十字键走 ABS_X/ABS_Y：读量程定死区（|值| 超过 1/4 量程算按下） */
        struct fr_input_absinfo ax = { 0 }, ay = { 0 };
        if (has_abs) {
            if (ioctl(fd, EVIOCGABS(ABS_X), &ax) == 0) {
                in->min_x = ax.minimum;
                in->max_x = ax.maximum;
                int span = ax.maximum - ax.minimum;
                in->thr_x = span > 0 ? span / 4 : 1;
            }
            if (ioctl(fd, EVIOCGABS(ABS_Y), &ay) == 0) {
                in->min_y = ay.minimum;
                in->max_y = ay.maximum;
                int span = ay.maximum - ay.minimum;
                in->thr_y = span > 0 ? span / 4 : 1;
            }
            if (ioctl(fd, EVIOCGABS(ABS_RX), &ax) == 0 && ax.maximum > ax.minimum) {
                in->min_rx = ax.minimum;
                in->max_rx = ax.maximum;
                in->thr_rx = (ax.maximum - ax.minimum) / 4;
            }
            if (ioctl(fd, EVIOCGABS(ABS_RY), &ay) == 0 && ay.maximum > ay.minimum) {
                in->min_ry = ay.minimum;
                in->max_ry = ay.maximum;
                in->thr_ry = (ay.maximum - ay.minimum) / 4;
            }
        }
        int slot = in->n;
        in->fd[slot] = fd;
        snprintf(in->name[slot], sizeof in->name[slot], "%s", name);
        in->n++;
        fr_logf("input: %s = %s", path, name);
    }
    closedir(d);

    fr_logf("input: %d device(s)", in->n);
    return in->n;
}

void fr_input_close(fr_input *in)
{
    for (int i = 0; i < in->n; i++)
        if (in->fd[i] >= 0)
            close(in->fd[i]);
    in->n = 0;
}

int fr_input_poll(fr_input *in, fr_key *k, int *pressed, int timeout_ms)
{
    struct pollfd pfd[FR_MAX_DEV];
    int idx[FR_MAX_DEV];
    int n = 0;

    /* HOME 长按必须先于 poll 判定：按住不放时没有新事件，
     * poll 会一路超时返回 0，上层就永远收不到长按。 */
    if (in->dly_key != LK_NONE && !in->dly_long &&
        now_ms() - in->dly_ms >= FR_LONG_MS) {
        in->dly_long = 1;
        *k = (fr_key)in->dly_key;
        *pressed = 2;
        in->last_kind = FR_RAW_KEY;
        in->last_code = -1;
        return 1;
    }

    for (int i = 0; i < in->n; i++) {
        if (in->fd[i] < 0)
            continue;
        pfd[n].fd = in->fd[i];
        pfd[n].events = POLLIN;
        pfd[n].revents = 0;
        idx[n] = i;
        n++;
    }
    if (n == 0) {
        usleep((useconds_t)timeout_ms * 1000);
        return 0;
    }

    int r = poll(pfd, (nfds_t)n, timeout_ms);
    if (r < 0) {
        if (errno == EINTR)
            return 0;
        fr_logf("input: poll: %s", strerror(errno));
        return -1;
    }
    if (r == 0) {
        if (!in->rep_off && in->rep_key != LK_NONE && now_ms() >= in->rep_next_ms) {
            in->rep_next_ms = now_ms() + 90;   /* 连发间隔 90ms */
            *k = (fr_key)in->rep_key;
            *pressed = 1;
            in->last_kind = FR_RAW_KEY;
            in->last_code = in->rep_code;
            return 1;
        }
        return 0;
    }

    for (int i = 0; i < n; i++) {
        if (!(pfd[i].revents & POLLIN))
            continue;

        struct fr_input_event ev;
        snprintf(in->last_dev, sizeof in->last_dev, "%s", in->name[idx[i]]);
        while (read(in->fd[idx[i]], &ev, sizeof ev) == (ssize_t)sizeof ev) {
            if (ev.type == EV_KEY) {
                fr_key key = map_key(ev.code);
                if (ev.value == 2)
                    continue;   /* 自动重复交给应用层节流 */

                /* HOME 区分单击/长按（单击不做事 / 长按退出），按下先压着不交出去；
                 * 超时由 fr_input_poll 开头升级成 pressed=2。其余键一律立即响应。 */
                if (key == LK_HOME) {
                    if (ev.value == 1) {
                        in->dly_key = key;
                        in->dly_ms = now_ms();
                        in->dly_long = 0;
                        set_held(in, key, 1);
                        continue;
                    }
                    if (in->dly_key == (int)key) {
                        int was_long = in->dly_long;
                        in->dly_key = LK_NONE;
                        in->dly_long = 0;
                        set_held(in, key, 0);
                        if (was_long)
                            continue;       /* 长按已经交过，松手只是收尾 */
                        *k = key;
                        *pressed = 1;
                        in->last_kind = FR_RAW_KEY;
                        in->last_code = ev.code;
                        return 1;
                    }
                    continue;
                }

                if (key == LK_NONE) {
                    /* 不认识的码也要交出去：按键测试台靠它显示"未识别 code=…"，
                     * 普通运行时 act_key 对 LK_NONE 不做任何事。 */
                    fr_logf("input: 未映射 code=%u val=%d dev=%s", ev.code, ev.value,
                            in->name[idx[i]]);
                    *k = LK_NONE;
                    *pressed = ev.value != 0;
                    in->last_kind = FR_RAW_KEY;
                    in->last_code = ev.code;
                    return 1;
                }
                fr_logf("input: %s code=%u val=%d", in->name[idx[i]], ev.code, ev.value);
                set_held(in, key, ev.value != 0);
                if (is_dir(key)) {
                    if (ev.value != 0) {
                        in->rep_key = key;
                        in->rep_code = ev.code;
                        in->rep_next_ms = now_ms() + 420;   /* 首延 0.42s 再开始连发 */
                    } else if (in->rep_key == (int)key) {
                        in->rep_key = LK_NONE;
                    }
                }
                *k = key;
                *pressed = ev.value != 0;
                in->last_kind = FR_RAW_KEY;
                in->last_code = ev.code;
                return 1;
            }
            if (ev.type == EV_ABS) {
                int x_axis = (ev.code == ABS_X || ev.code == ABS_HAT0X ||
                              ev.code == ABS_RX);
                int y_axis = (ev.code == ABS_Y || ev.code == ABS_HAT0Y ||
                              ev.code == ABS_RY);
                if (!x_axis && !y_axis)
                    continue;              /* ABS_Z / ABS_BRAKE 等不参与方向 */

                fr_key nd = dir_from_axis(ev.code, ev.value, in);
                int right = (ev.code == ABS_RX || ev.code == ABS_RY);
                int *xst = right ? &in->rax : &in->ax;
                int *yst = right ? &in->ray : &in->ay;
                fr_key old = (fr_key)(x_axis ? *xst : *yst);
                if (nd == old)
                    continue;
                if (x_axis)
                    *xst = nd;
                else
                    *yst = nd;

                if (old != LK_NONE)
                    set_held(in, old, 0);
                if (nd != LK_NONE) {
                    set_held(in, nd, 1);
                    in->rep_key = nd;
                    in->rep_code = ev.code;
                    in->rep_next_ms = now_ms() + 420;
                    *k = nd;
                    *pressed = 1;
                    in->last_kind = (ev.code == ABS_RX ? FR_RAW_AXIS_RX
                                     : ev.code == ABS_RY ? FR_RAW_AXIS_RY
                                     : ev.code == ABS_X ? FR_RAW_AXIS_X : FR_RAW_AXIS_Y);
                    in->last_code = ev.code;
                    return 1;
                }
                if (in->rep_key == (int)old)
                    in->rep_key = LK_NONE;
                /* 回中：把刚松开的方向当一次"松开"事件交出去 */
                *k = old;
                *pressed = 0;
                in->last_kind = (ev.code == ABS_RX ? FR_RAW_AXIS_RX
                                 : ev.code == ABS_RY ? FR_RAW_AXIS_RY
                                 : ev.code == ABS_X ? FR_RAW_AXIS_X : FR_RAW_AXIS_Y);
                in->last_code = ev.code;
                return 1;
            }
            if (ev.type == EV_SW && ev.code == SW_LID) {
                set_held(in, LK_LID, ev.value);
                *k = LK_LID;
                *pressed = ev.value;
                in->last_kind = FR_RAW_SW;
                in->last_code = ev.code;
                return 1;
            }
        }
    }
    return 0;
}
