/*
 * drm —— 直接走 KMS 画两块屏（DSI-1 下屏 / DSI-2 上屏），不经 SDL。
 *
 * 为什么自己开 /dev/dri/card0：主菜单是 DRM master，让出是异步的（点开 app 后约 67 ms
 * 才收屏），而且实测不给 store app 发 lease，所以这里 open 之后要自己成 master，
 * 失败就在 3 s 内重试——不重试的表现是「点一下闪一下回菜单」。
 *
 * 每块屏两张 dumb buffer 轮换，present 走 page_flip；翻不动就退回 setcrtc（会闪一下，
 * 但比不出画面强）。两个坑记死，别再踩：
 *  · GETCONNECTOR 第二次取模式表前必须把 count_props / props_ptr 置 0，否则内核 EFAULT；
 *  · drm_mode_modeinfo 字段顺序是 clock → 10×u16 → vrefresh，错位会读出 640x519 这种鬼值。
 *
 * 全部 ioctl 失败都只打日志并返回 -1，由上层降级（比如只剩一屏能画）：app 不该因为
 * KMS 没配好就退出，退出回菜单本身就是一条要保证的路径。
 */
#define _GNU_SOURCE
#include "drm.h"
#include "kms_uapi.h"
#include "paths.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int g_verbose;   /* 只在第一轮重试时打详细日志，避免刷屏 */

static const char *conn_type_name(uint32_t t)
{
    switch (t) {
    case DRM_MODE_CONNECTOR_DSI: return "DSI";
    case DRM_MODE_CONNECTOR_eDP: return "eDP";
    case DRM_MODE_CONNECTOR_LVDS: return "LVDS";
    case DRM_MODE_CONNECTOR_VIRTUAL: return "Virtual";
    case DRM_MODE_CONNECTOR_WRITEBACK: return "Writeback";
    default: return "conn";
    }
}

static int dumb_create(fr_drm *d, fr_screen *s, int slot, int w, int h)
{
    struct drm_mode_create_dumb cd;
    memset(&cd, 0, sizeof cd);
    cd.width = (uint32_t)w;
    cd.height = (uint32_t)h;
    cd.bpp = 32;

    if (ioctl(d->fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0) {
        fr_logf("drm: create_dumb failed: %s", strerror(errno));
        return -1;
    }
    s->handle[slot] = cd.handle;
    s->pitch = cd.pitch;
    s->stride = (int)(cd.pitch / 4);

    struct drm_mode_fb_cmd2 fbc;
    memset(&fbc, 0, sizeof fbc);
    fbc.width = (uint32_t)w;
    fbc.height = (uint32_t)h;
    fbc.pixel_format = DRM_FORMAT_XRGB8888;
    fbc.handles[0] = cd.handle;
    fbc.pitches[0] = cd.pitch;
    fbc.offsets[0] = 0;
    if (ioctl(d->fd, DRM_IOCTL_MODE_ADDFB2, &fbc) < 0) {
        fr_logf("drm: addfb2 failed: %s", strerror(errno));
        return -1;
    }
    s->fb[slot] = fbc.fb_id;

    struct drm_mode_map_dumb md;
    memset(&md, 0, sizeof md);
    md.handle = cd.handle;
    if (ioctl(d->fd, DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) {
        fr_logf("drm: map_dumb failed: %s", strerror(errno));
        return -1;
    }
    void *p = mmap(NULL, cd.size, PROT_READ | PROT_WRITE, MAP_SHARED, d->fd, (off_t)md.offset);
    if (p == MAP_FAILED) {
        fr_logf("drm: mmap failed: %s", strerror(errno));
        return -1;
    }
    s->map[slot] = p;
    s->map_size = cd.size;
    return 0;
}

static int set_crtc(fr_drm *d, fr_screen *s, int slot, const struct drm_mode_modeinfo *mode)
{
    struct drm_mode_crtc c;
    memset(&c, 0, sizeof c);
    c.crtc_id = s->crtc_id;
    c.fb_id = s->fb[slot];
    c.set_connectors_ptr = (uint64_t)(uintptr_t)&s->conn_id;
    c.count_connectors = 1;
    c.mode = *mode;
    c.mode_valid = 1;
    if (ioctl(d->fd, DRM_IOCTL_MODE_SETCRTC, &c) < 0) {
        fr_logf("drm: setcrtc %s failed: %s", s->conn_name, strerror(errno));
        return -1;
    }
    s->cur = slot;
    return 0;
}

static int page_flip(fr_drm *d, fr_screen *s, int slot)
{
    struct drm_mode_crtc_page_flip f;
    memset(&f, 0, sizeof f);
    f.crtc_id = s->crtc_id;
    f.fb_id = s->fb[slot];
    f.flags = DRM_MODE_PAGE_FLIP_EVENT;
    f.user_data = (uint64_t)(uintptr_t)s;
    if (ioctl(d->fd, DRM_IOCTL_MODE_PAGE_FLIP, &f) < 0) {
        fr_logf("drm: page_flip %s failed: %s (退回 setcrtc)", s->conn_name, strerror(errno));
        return -1;
    }
    return 0;
}

/* 把挂起的翻页事件抽干（最多等 timeout_ms） */
static void drain_events(fr_drm *d, int want, int timeout_ms)
{
    int got = 0;
    char buf[1024];
    struct pollfd pfd = { .fd = d->fd, .events = POLLIN };

    while (got < want) {
        int r = poll(&pfd, 1, timeout_ms);
        if (r <= 0)
            break;
        ssize_t n = read(d->fd, buf, sizeof buf);
        if (n <= 0)
            break;
        for (ssize_t off = 0; off + (ssize_t)sizeof(struct drm_event) <= n;) {
            struct drm_event *e = (struct drm_event *)(buf + off);
            if (e->length < sizeof(struct drm_event) || off + (ssize_t)e->length > n)
                break;
            if (e->type == DRM_EVENT_FLIP_COMPLETE)
                got++;
            off += e->length;
        }
    }
}

static int drm_setup(fr_drm *d)
{
    memset(d, 0, sizeof *d);

    /* 菜单（banana-ui）给游戏/应用发的是 DRM lease：创建租约后把 fd 通过
     * BANANA_DRM_LEASE_FD 交给子进程，自己仍是 master。拿到租约就不必抢 master，
     * SETCRTC 只对租约里的 CRTC/连接器生效。没有租约才退回自己开 card0 抢 master。 */
    const char *lf = getenv("BANANA_DRM_LEASE_FD");
    if (lf && *lf) {
        d->fd = atoi(lf);
        fr_logf("drm: 用菜单给的 lease fd=%d", d->fd);
    } else {
        d->fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
        fr_logf("drm: 无 lease，自开 card0 fd=%d", d->fd);
    }
    if (d->fd < 0) {
        fr_logf("drm: open card0: %s", strerror(errno));
        return -1;
    }

    struct drm_mode_card_res res;
    memset(&res, 0, sizeof res);
    if (ioctl(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        fr_logf("drm: getresources: %s", strerror(errno));
        return -1;
    }

    uint32_t conn_ids[32], crtc_ids[16], enc_ids[16];
    memset(conn_ids, 0, sizeof conn_ids);
    memset(crtc_ids, 0, sizeof crtc_ids);
    memset(enc_ids, 0, sizeof enc_ids);

    res.connector_id_ptr = (uint64_t)(uintptr_t)conn_ids;
    res.crtc_id_ptr = (uint64_t)(uintptr_t)crtc_ids;
    res.encoder_id_ptr = (uint64_t)(uintptr_t)enc_ids;
    res.count_connectors = 32;
    res.count_crtcs = 16;
    res.count_encoders = 16;
    if (ioctl(d->fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) {
        fr_logf("drm: getresources(2): %s", strerror(errno));
        return -1;
    }
    int n_conn = (int)res.count_connectors;
    int n_crtc = (int)res.count_crtcs;
    if (g_verbose)
        fr_logf("drm: %d connector(s), %d crtc(s)", n_conn, n_crtc);

    int used_crtc[16] = {0};
    int taken = 0;

    for (int i = 0; i < n_conn && d->n < FR_MAX_SCREENS; i++) {
        struct drm_mode_get_connector c;
        memset(&c, 0, sizeof c);
        c.connector_id = conn_ids[i];
        if (ioctl(d->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) {
            if (g_verbose) fr_logf("drm: conn %u 读失败: %s", conn_ids[i], strerror(errno));
            continue;
        }
        if (c.connector_type == DRM_MODE_CONNECTOR_WRITEBACK)
            continue;
        if (c.connection != DRM_MODE_CONNECTED || c.count_modes == 0) {
            if (g_verbose) fr_logf("drm: conn %u type=%u 未连接或无模式（connection=%u modes=%u）",
                                   c.connector_id, c.connector_type, c.connection, c.count_modes);
            continue;
        }

        struct drm_mode_modeinfo modes[32];
        uint32_t encs[4];
        memset(modes, 0, sizeof modes);
        memset(encs, 0, sizeof encs);
        c.modes_ptr = (uint64_t)(uintptr_t)modes;
        c.count_modes = 32;
        c.encoders_ptr = (uint64_t)(uintptr_t)encs;
        c.count_encoders = 4;
        /* 属性数组不要：内核看到 count_props > 0 而 props_ptr 为空就回 EFAULT（Bad address）。
         * 第二次取回同一个结构，只为拿模式表，所以这两个字段清零。 */
        c.props_ptr = 0;
        c.prop_values_ptr = 0;
        c.count_props = 0;
        if (ioctl(d->fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) {
            if (g_verbose) fr_logf("drm: conn %u 读模式失败: %s", conn_ids[i], strerror(errno));
            continue;
        }
        if (c.count_modes == 0)
            continue;

        fr_screen *s = &d->s[d->n];
        s->conn_id = c.connector_id;
        snprintf(s->conn_name, sizeof s->conn_name, "%s-%u",
                 conn_type_name(c.connector_type), c.connector_type_id);

        /* CRTC：优先用编码器绑定的那个，否则取一个没被占的 */
        uint32_t crtc = 0;
        if (c.encoder_id) {
            struct drm_mode_get_encoder e;
            memset(&e, 0, sizeof e);
            e.encoder_id = c.encoder_id;
            if (ioctl(d->fd, DRM_IOCTL_MODE_GETENCODER, &e) == 0)
                crtc = e.crtc_id;
        }
        if (!crtc) {
            for (int k = 0; k < n_crtc; k++) {
                if (!used_crtc[crtc_ids[k]]) { crtc = crtc_ids[k]; break; }
            }
        }
        if (!crtc) {
            fr_logf("drm: no free crtc for %s", s->conn_name);
            continue;
        }
        for (int k = 0; k < n_crtc; k++)
            if (crtc_ids[k] == crtc && crtc < 16) used_crtc[crtc] = 1;
        s->crtc_id = crtc;

        s->w = (int)modes[0].hdisplay;
        s->h = (int)modes[0].vdisplay;
        if (s->w <= 0 || s->h <= 0) { s->w = 640; s->h = 480; }

        fr_logf("drm: %s conn=%u crtc=%u mode=%ux%u@%u", s->conn_name,
                s->conn_id, s->crtc_id, s->w, s->h, modes[0].vrefresh);

        if (dumb_create(d, s, 0, s->w, s->h) != 0) continue;
        if (dumb_create(d, s, 1, s->w, s->h) != 0) continue;

        /* 先把两块缓冲灌成黑，避免上电闪白 */
        memset(s->map[0], 0, s->map_size);
        memset(s->map[1], 0, s->map_size);
        if (set_crtc(d, s, 0, &modes[0]) != 0) continue;

        s->valid = 1;
        d->n++;
        taken++;
    }

    if (d->n == 0)
        return -1;
    fr_logf("drm: %d screen(s) ready", d->n);
    (void)taken;
    return d->n;
}

/* 菜单让出 DRM master 是异步的：run-store-app 拉起我们之后，菜单才收屏。
 * 一次就判死的结果是"点了 app 闪一下回菜单"，所以最多等 8 秒、每 100 ms 重试。 */
int fr_drm_open(fr_drm *d)
{
    const int tries = 30;   /* 3 s：够菜单让出 master，又不至于等太久 */
    for (int i = 0; i < tries; i++) {
        g_verbose = (i == 0);
        int n = drm_setup(d);
        if (n > 0) {
            g_verbose = 0;
            return n;
        }

        fr_drm_close(d);
        if (i == 0)
            fr_logf("drm: 首轮没拿到显示，重试中…");
        else if ((i % 5) == 0)
            fr_logf("drm: 还在等显示（%d ms）", i * 100);
        usleep(100 * 1000);
    }
    g_verbose = 0;
    fr_logf("drm: 等了 %d ms 仍拿不到显示，退出", tries * 100);
    return -1;
}

uint32_t *fr_drm_back(fr_drm *d, int idx, int *w, int *h, int *stride)
{
    if (!d || idx < 0 || idx >= d->n)
        return NULL;
    fr_screen *s = &d->s[idx];
    if (!s->valid)
        return NULL;
    if (w) *w = s->w;
    if (h) *h = s->h;
    if (stride) *stride = s->stride;
    return s->map[1 - s->cur];
}

int fr_drm_present(fr_drm *d, int idx)
{
    if (!d || idx < 0 || idx >= d->n)
        return -1;
    fr_screen *s = &d->s[idx];
    if (!s->valid)
        return -1;

    int next = 1 - s->cur;
    if (page_flip(d, s, next) != 0)
        return -1;
    drain_events(d, 1, 80);
    s->cur = next;
    return 0;
}

void fr_drm_close(fr_drm *d)
{
    for (int i = 0; i < d->n; i++) {
        fr_screen *s = &d->s[i];
        if (!s->valid)
            continue;
        for (int k = 0; k < 2; k++) {
            if (s->map[k])
                munmap(s->map[k], s->map_size);
            if (s->fb[k]) {
                struct drm_mode_destroy_dumb dd;
                memset(&dd, 0, sizeof dd);
                dd.handle = s->handle[k];
                ioctl(d->fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
            }
        }
    }
    if (d->fd >= 0)
        close(d->fd);
    d->fd = -1;
    d->n = 0;
}

