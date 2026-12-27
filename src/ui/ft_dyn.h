/* ft_dyn —— 运行时加载系统 libfreetype.so.6
 *
 * 为什么：交叉编译机上没有 aarch64 的 libfreetype，设备上却一定自带
 * （BananaOS 的 launcher 与 qmunana/manganana 都用它）。改为 dlopen +
 * dlsym 后，编译期只需要头文件（拿结构体布局），链接期不依赖任何目标
 * 库，二进制只链 libc / libdl。
 *
 * 职责边界：本文件是"唯一允许碰 freetype ABI 的地方"，上层只拿像素。
 */
#ifndef FR_FT_DYN_H
#define FR_FT_DYN_H

#include <stdint.h>

typedef struct {
    int w, h;              /* 位图宽高（像素） */
    int left, top;         /* 相对基线的偏移 */
    int adv;               /* 前进量（像素） */
    int pitch;             /* 位图行距，可能为负（自下而上） */
    const unsigned char *bits;  /* 8bpp alpha；下次 ft_dyn_glyph 前有效 */
} ft_gmetrics;

/* 0 = 就绪；失败返回 -1 并写日志 */
int ft_dyn_open(void);
int ft_dyn_open_face(const char *path, long *num_glyphs);
int ft_dyn_glyph(uint32_t cp, int px, ft_gmetrics *m);
void ft_dyn_close(void);

#endif
