#ifndef FR_DRM_H
#define FR_DRM_H

#include <stdint.h>
#include <stddef.h>

/* 双屏 KMS。RG DS 上 DSI-1 / DSI-2 各 640×480，系统没有 /dev/fb*，
 * 所以直连 DRM：每屏两个 dumb buffer，页面直接画在后备缓冲里，画完翻页。
 * 只用内核 UAPI ioctl，不链 libdrm —— 设备的 libdrm 有没有都不影响我们。
 *
 * 分层：本层只管"哪块内存会被显示"，不认识 canvas/页面。
 * 上层用 fr_drm_back() 拿到后备缓冲，自己绑 canvas 去画。 */

#define FR_MAX_SCREENS 2

typedef struct {
    int       valid;
    uint32_t  conn_id;
    uint32_t  crtc_id;
    int       w, h;
    char      conn_name[32];
    uint32_t  handle[2];
    uint32_t  fb[2];
    uint32_t  pitch;      /* 字节 */
    int       stride;     /* 像素（pitch/4） */
    uint32_t *map[2];
    size_t    map_size;
    int       cur;        /* 正在显示的那块 */
} fr_screen;

typedef struct {
    int       fd;
    int       n;
    fr_screen s[FR_MAX_SCREENS];
} fr_drm;

int  fr_drm_open(fr_drm *d);
void fr_drm_close(fr_drm *d);

/* 取一块屏的"后备缓冲"（当前没在显示的那块），画完调 fr_drm_present 翻上去。
 * stride 为一行的像素数，可能大于 w。返回 NULL 表示该屏不可用。 */
uint32_t *fr_drm_back(fr_drm *d, int idx, int *w, int *h, int *stride);

/* 把后备缓冲翻上屏并等翻页完成；返回 0 成功 */
int  fr_drm_present(fr_drm *d, int idx);

#endif
