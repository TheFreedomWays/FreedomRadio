#define _GNU_SOURCE
#include "ft_dyn.h"
#include "../platform/paths.h"

#include <dlfcn.h>
#include <stddef.h>

#include <ft2build.h>
#include FT_FREETYPE_H

/* 只取需要的入口，避免 ABI 面过大 */
typedef struct {
    FT_Error (*init)(FT_Library *);
    FT_Error (*done_lib)(FT_Library);
    FT_Error (*new_face)(FT_Library, const char *, FT_Long, FT_Face *);
    FT_Error (*done_face)(FT_Face);
    FT_Error (*set_px)(FT_Face, FT_UInt, FT_UInt);
    FT_Error (*load_char)(FT_Face, FT_ULong, FT_Int32);
    void     (*version)(FT_Library, FT_Int *, FT_Int *, FT_Int *);
} ft_api;

static void     *g_so;
static ft_api    g_api;
static FT_Library g_lib;
static FT_Face    g_face;

static const char *const SO_NAMES[] = {
    "libfreetype.so.6",
    "/usr/lib/libfreetype.so.6",
    "libfreetype.so",
};

int ft_dyn_open(void)
{
    if (g_lib)
        return 0;

    for (size_t i = 0; i < sizeof SO_NAMES / sizeof *SO_NAMES && !g_so; i++) {
        g_so = dlopen(SO_NAMES[i], RTLD_NOW | RTLD_GLOBAL);
        if (!g_so)
            fr_logf("text: dlopen %s 失败: %s", SO_NAMES[i], dlerror());
    }
    if (!g_so)
        return -1;

#define BIND(field, sym) do { \
        *(void **)(&g_api.field) = dlsym(g_so, sym); \
        if (!g_api.field) { fr_logf("text: dlsym %s 失败", sym); return -1; } \
    } while (0)

    BIND(init,      "FT_Init_FreeType");
    BIND(done_lib,  "FT_Done_FreeType");
    BIND(new_face,  "FT_New_Face");
    BIND(done_face, "FT_Done_Face");
    BIND(set_px,    "FT_Set_Pixel_Sizes");
    BIND(load_char, "FT_Load_Char");
#undef BIND
    /* 版本号只进日志，符号缺了不影响加载 */
    *(void **)(&g_api.version) = dlsym(g_so, "FT_Library_Version");

    if (g_api.init(&g_lib) != 0) {
        g_lib = NULL;
        fr_logf("text: FT_Init_FreeType 失败");
        return -1;
    }
    if (g_api.version) {
        FT_Int ma = 0, mi = 0, pa = 0;
        g_api.version(g_lib, &ma, &mi, &pa);
        fr_logf("text: freetype %d.%d.%d", ma, mi, pa);
    }
    return 0;
}

int ft_dyn_open_face(const char *path, long *num_glyphs)
{
    if (!g_lib || !path || !path[0])
        return -1;
    if (g_api.new_face(g_lib, path, 0, &g_face) != 0 || !g_face)
        return -1;
    if (num_glyphs)
        *num_glyphs = (long)g_face->num_glyphs;
    return 0;
}

int ft_dyn_glyph(uint32_t cp, int px, ft_gmetrics *m)
{
    if (!g_face || !m)
        return -1;
    if (g_api.set_px(g_face, 0, (FT_UInt)px) != 0)
        return -1;
    if (g_api.load_char(g_face, (FT_ULong)cp, FT_LOAD_RENDER | FT_LOAD_TARGET_NORMAL) != 0)
        return -1;

    FT_GlyphSlot s = g_face->glyph;
    m->w = (int)s->bitmap.width;
    m->h = (int)s->bitmap.rows;
    m->left = s->bitmap_left;
    m->top = s->bitmap_top;
    m->adv = (int)(s->advance.x >> 6);
    m->pitch = s->bitmap.pitch;
    m->bits = s->bitmap.buffer;
    return 0;
}

void ft_dyn_close(void)
{
    if (g_face) { g_api.done_face(g_face); g_face = NULL; }
    if (g_lib) { g_api.done_lib(g_lib); g_lib = NULL; }
    if (g_so) { dlclose(g_so); g_so = NULL; }
}
