#define _GNU_SOURCE
#include "usercat.h"

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "json.h"
#include "platform/paths.h"

/* 编码名：只在列表右侧显示一行 */
const char *fr_codec_name(unsigned char codec)
{
    switch (codec) {
    case FR_CODEC_MP3:     return "MP3";
    case FR_CODEC_AAC:     return "AAC";
    case FR_CODEC_AACPLUS: return "AAC+";
    case FR_CODEC_OGG:     return "OGG";
    case FR_CODEC_OTHER:   return "其他";
    default:               return "未知";
    }
}

/* ---------- 小工具 ---------- */

/* 去掉两端空白：ASCII 空白 + 全角空格 U+3000（中文输入法很容易带出来） */
/* 去尾部空白（含全角空格 U+3000） */
static void trim_tail8(char *s)
{
    int n = (int)strlen(s);
    for (;;) {
        while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' ||
                         s[n - 1] == '\n'))
            s[--n] = 0;
        if (n >= 3 && (unsigned char)s[n - 3] == 0xE3 && (unsigned char)s[n - 2] == 0x80 &&
            (unsigned char)s[n - 1] == 0x80) {
            n -= 3;
            s[n] = 0;
        } else {
            break;
        }
    }
}

static void trim8(char *s)
{
    char *p = s;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')
            p++;
        if ((unsigned char)p[0] == 0xE3 && (unsigned char)p[1] == 0x80 &&
            (unsigned char)p[2] == 0x80) {
            p += 3;
            continue;
        }
        break;
    }
    if (p != s)
        memmove(s, p, strlen(p) + 1);

    trim_tail8(s);
}

/* 按字节上限截断，但不切半个 UTF-8 汉字 */
static void cut8(char *s, int cap)
{
    int n = (int)strlen(s);
    if (n <= cap)
        return;
    int i = cap;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80)
        i--;
    s[i] = 0;
}

/* 往块链里放一段反转义后的字符串，返回块内稳定指针。
 * 用块而不是一整块 realloc：块内地址永远不失效，item 可以直接存指针。 */
static const char *arena_take(fr_usercat *u, const char *s, int n)
{
    if (n < 0)
        n = 0;
    fr_uc_chunk *c = u->chunk;
    if (!c || c->cap - c->used < (size_t)n + 1) {
        size_t cap = 256u * 1024u;
        if ((size_t)n + 1 > cap)
            cap = (size_t)n + 1;
        fr_uc_chunk *nc = malloc(sizeof *nc + cap);
        if (!nc)
            return NULL;
        nc->cap = cap;
        nc->used = 0;
        nc->next = u->chunk;
        u->chunk = nc;
        c = nc;
    }
    char *dst = (char *)(c + 1) + c->used;
    int w = fr_js_unescape(s, n, dst);
    if (w < 0)
        w = 0;
    dst[w] = 0;
    c->used += (size_t)w + 1;
    return dst;
}

static unsigned char codec_of(const char *s)
{
    if (!s || !*s)
        return FR_CODEC_UNKNOWN;
    if (!strcasecmp(s, "mp3") || !strcasecmp(s, "mpeg"))
        return FR_CODEC_MP3;
    if (!strcasecmp(s, "aac"))
        return FR_CODEC_AAC;
    if (!strcasecmp(s, "aacp") || !strcasecmp(s, "aac+") || !strcasecmp(s, "he-aac"))
        return FR_CODEC_AACPLUS;
    if (!strcasecmp(s, "ogg") || !strcasecmp(s, "vorbis") || !strcasecmp(s, "opus"))
        return FR_CODEC_OGG;
    return FR_CODEC_OTHER;
}

unsigned char fr_codec_from_name(const char *s) { return codec_of(s); }

/* ---------- 组路径 ---------- */

/* 压一级进路径：超出 FR_UC_LV 不报错，用「·」并进最后一格。
 *
 * 注意别直接 snprintf 进 49 字节的格子再 cut8：snprintf 按字节硬截，
 * 会把一个汉字切成两半（strlen 正好等于 48，cut8 判 n <= cap 就不动手了），
 * 存进去就是非法 UTF-8 —— 随机对拍抓到的真 bug。
 * 一律先拼到临时缓冲，按 UTF-8 边界截断，再整段拷回去。 */
static void push_seg(char segs[][FR_UC_SEG], int *nseg, const char *raw)
{
    char tmp[FR_UC_SEG * 4];
    snprintf(tmp, sizeof tmp, "%s", raw);
    trim8(tmp);
    if (!tmp[0])
        return;

    if (*nseg >= FR_UC_LV) {
        char *dst = segs[FR_UC_LV - 1];
        int len = (int)strlen(dst);
        if (len + 3 >= FR_UC_SEG)              /* 拼上「·」也放不下一个字，放弃合并 */
            return;
        char merged[FR_UC_SEG * 4];
        if (snprintf(merged, sizeof merged, "%s\xC2\xB7%s", dst, tmp) < 0)
            return;
        cut8(merged, FR_UC_SEG - 1);
        trim_tail8(merged);                    /* 截断点可能正好落在空格前，露出尾巴 */
        memcpy(dst, merged, strlen(merged) + 1);
        return;
    }
    cut8(tmp, FR_UC_SEG - 1);
    trim_tail8(tmp);
    memcpy(segs[*nseg], tmp, strlen(tmp) + 1);
    (*nseg)++;
}

/* 字符串写法：按 '/' 或全角 '／' 切段。
 *
 * 累积缓冲按"整字符"进，天然不会把汉字切两半；段长超过缓冲就跳到本段末尾，
 * 让 push_seg 统一按 48 字节做 UTF-8 安全截断。 */
static void split_group(const char *s, char segs[][FR_UC_SEG], int *nseg)
{
    char cur[FR_UC_SEG * 4];
    int cl = 0;
    const unsigned char *p = (const unsigned char *)s;

    while (*p) {
        int sep = 0, step = 1;
        if (*p == '/') {
            sep = 1;
        } else if (*p == 0xEF && p[1] == 0xBC && p[2] == 0x8F) {   /* ／ */
            sep = 1;
            step = 3;
        }
        if (sep) {
            cur[cl] = 0;
            push_seg(segs, nseg, cur);
            cl = 0;
            p += step;
            continue;
        }

        int n = 1;
        if (*p >= 0xF0)
            n = 4;
        else if (*p >= 0xE0)
            n = 3;
        else if (*p >= 0xC0)
            n = 2;

        if (cl + n < (int)sizeof cur) {
            for (int i = 0; i < n && p[i]; i++)
                cur[cl + i] = (char)p[i];
            cl += n;
            p += n;
            continue;
        }

        /* 这一段超长：跳到本段末尾，已累积的部分交出去 */
        while (*p && *p != '/' && !(*p == 0xEF && p[1] == 0xBC && p[2] == 0x8F))
            p++;
        cur[cl] = 0;
        push_seg(segs, nseg, cur);
        cl = 0;
    }
    if (cl) {
        cur[cl] = 0;
        push_seg(segs, nseg, cur);
    }
}

/* ---------- 树 ---------- */

static int node_new(fr_usercat *u, int parent, const char *name)
{
    if (u->nnode >= FR_UC_MAXGRP)
        return -1;
    if (u->nnode >= u->capnode) {
        int cap = u->capnode ? u->capnode * 2 : 32;
        if (cap > FR_UC_MAXGRP)
            cap = FR_UC_MAXGRP;
        fr_uc_node *p = realloc(u->node, (size_t)cap * sizeof *p);
        if (!p)
            return -1;
        u->node = p;
        u->capnode = cap;
    }
    fr_uc_node *n = &u->node[u->nnode];
    memset(n, 0, sizeof *n);
    snprintf(n->name, sizeof n->name, "%s", name);
    n->parent = parent;
    n->first_child = n->last_child = -1;
    n->next_sib = -1;
    n->first = n->last = -1;
    n->minseq = INT_MAX;
    n->count = 0;

    if (parent >= 0) {                     /* 挂到父的子组链尾，O(1) */
        fr_uc_node *pn = &u->node[parent];
        if (pn->first_child < 0)
            pn->first_child = u->nnode;
        else
            u->node[pn->last_child].next_sib = u->nnode;
        pn->last_child = u->nnode;
    }
    return u->nnode++;
}

static int find_child(const fr_usercat *u, int parent, const char *name)
{
    for (int c = u->node[parent].first_child; c >= 0; c = u->node[c].next_sib)
        if (!strcasecmp(u->node[c].name, name))   /* 拉丁大小写不敏感合并 */
            return c;
    return -1;
}

/* 沿路径逐级找或建，返回最末级节点 */
static int resolve_group(fr_usercat *u, char segs[][FR_UC_SEG], int nseg)
{
    int cur = UC_ROOT;
    for (int i = 0; i < nseg; i++) {
        int c = find_child(u, cur, segs[i]);
        if (c < 0) {
            c = node_new(u, cur, segs[i]);
            if (c < 0) {
                /* 组撞上限：挂在上一层，台不丢。只报一次，免得 3 万台刷屏。 */
                if (!u->grpfull) {
                    u->grpfull = 1;
                    fr_logf("[stations] 组数到上限（%d），之后的台挂到上层", FR_UC_MAXGRP - 1);
                }
                return cur;
            }
        }
        cur = c;
    }
    return cur;
}

static void item_push(fr_usercat *u, int grp, const char *name, const char *url)
{
    if (u->nitem >= FR_UC_MAXITEM) {
        u->capped = 1;
        return;
    }
    if (u->nitem >= u->capitem) {
        int cap = u->capitem ? u->capitem * 2 : 64;
        if (cap > FR_UC_MAXITEM)
            cap = FR_UC_MAXITEM;
        fr_uc_item *p = realloc(u->item, (size_t)cap * sizeof *p);
        if (!p)
            return;
        u->item = p;
        u->capitem = cap;
    }
    fr_uc_item *it = &u->item[u->nitem];
    memset(it, 0, sizeof *it);
    it->name = name;                        /* 指向 arena，不再拷贝也不截断 */
    it->url = url;
    it->grp = grp;
    it->seq = u->nitem;
    it->next = -1;

    fr_uc_node *g = &u->node[grp];           /* 链尾追加，O(1) */
    if (g->first < 0)
        g->first = u->nitem;
    else
        u->item[g->last].next = u->nitem;
    g->last = u->nitem;

    g->count++;
    if (g->minseq == INT_MAX)
        g->minseq = it->seq;
    u->nitem++;
}

/* 自底向上算排序键与台数：子节点下标恒大于父（父先建），倒序一遍就够 */
static void finalize(fr_usercat *u)
{
    for (int i = u->nnode - 1; i > 0; i--) {
        int p = u->node[i].parent;
        if (p < 0)
            continue;
        if (u->node[i].minseq < u->node[p].minseq)
            u->node[p].minseq = u->node[i].minseq;
        u->node[p].count += u->node[i].count;
    }
}

/* 每层显示序列一次算好：子组按 minseq、直属台按 seq（链上天然递增）归并。
 * 不预计算的话 uc_entry 是 O(k·n)，2 万台的一层每帧都要重排，滚动必卡。 */
static const fr_usercat *g_uc;

static int cmp_minseq(const void *a, const void *b)
{
    int ia = *(const int *)a, ib = *(const int *)b;
    int ma = g_uc->node[ia].minseq, mb = g_uc->node[ib].minseq;
    if (ma != mb)
        return ma < mb ? -1 : 1;
    return ia - ib;                      /* 同键按建立顺序，排序是稳定的 */
}

static void build_orders(fr_usercat *u)
{
    g_uc = u;
    for (int n = 0; n < u->nnode; n++) {
        fr_uc_node *nd = &u->node[n];
        int nc = 0, ni = 0;
        for (int c = nd->first_child; c >= 0; c = u->node[c].next_sib)
            nc++;
        for (int i = nd->first; i >= 0; i = u->item[i].next)
            ni++;
        nd->order = NULL;
        nd->norder = nc + ni;
        if (!nd->norder)
            continue;

        int *kids = NULL;
        if (nc) {
            kids = malloc(sizeof(int) * (size_t)nc);
            if (!kids) {
                nd->norder = 0;
                continue;
            }
            int k = 0;
            for (int c = nd->first_child; c >= 0; c = u->node[c].next_sib)
                kids[k++] = c;
            qsort(kids, (size_t)nc, sizeof(int), cmp_minseq);
        }
        nd->order = malloc(sizeof(int) * (size_t)nd->norder);
        if (!nd->order) {
            free(kids);
            nd->norder = 0;
            continue;
        }
        int i = 0;
        int it = nd->first;
        int w = 0;
        while (w < nd->norder) {
            int take_grp;
            if (i >= nc)
                take_grp = 0;
            else if (it < 0)
                take_grp = 1;
            else
                take_grp = (u->node[kids[i]].minseq < u->item[it].seq);
            if (take_grp) {
                nd->order[w++] = kids[i] + 1;
                i++;
            } else {
                nd->order[w++] = -(it + 1);
                it = u->item[it].next;
            }
        }
        free(kids);
    }
}

/* ---------- JSON ---------- */

static void cp_unesc(char *dst, int cap, const char *s, int n)
{
    char tmp[1024];
    if (n > (int)sizeof tmp - 1)
        n = (int)sizeof tmp - 1;
    int w = fr_js_unescape(s, n, tmp);
    if (w > cap - 1) {
        /* 台名 96 字节、链接 384 字节，硬截一样会切半个汉字 */
        w = cap - 1;
        while (w > 0 && ((unsigned char)tmp[w] & 0xC0) == 0x80)
            w--;
    }
    memcpy(dst, tmp, (size_t)w);
    dst[w] = 0;
}

static int key_is(const char *k, int kn, const char *a, const char *b, const char *c)
{
    if ((int)strlen(a) == kn && !strncasecmp(k, a, (size_t)kn))
        return 1;
    if (b && (int)strlen(b) == kn && !strncasecmp(k, b, (size_t)kn))
        return 1;
    if (c && (int)strlen(c) == kn && !strncasecmp(k, c, (size_t)kn))
        return 1;
    return 0;
}

/* group 的值：数组（每元素一段）或字符串（按 / 切） */
static void read_group(fr_js *j, char segs[][FR_UC_SEG], int *nseg)
{
    fr_js_ws(j);
    int c = fr_js_ch(j);
    if (c == '[') {
        j->p++;
        for (;;) {
            fr_js_ws(j);
            c = fr_js_ch(j);
            if (c < 0)
                return;
            if (c == ']') {
                j->p++;
                return;
            }
            if (c == ',') {                   /* 容忍尾逗号 */
                j->p++;
                continue;
            }
            if (c == '"') {
                const char *s;
                int n;
                if (fr_js_str(j, &s, &n) != 0)
                    return;
                char tmp[FR_UC_SEG * 4];
                cp_unesc(tmp, sizeof tmp, s, n);
                push_seg(segs, nseg, tmp);
            } else {
                fr_js_skip(j);
            }
        }
    }
    if (c == '"') {
        const char *s;
        int n;
        if (fr_js_str(j, &s, &n) == 0) {
            /* group 写成字符串时可能很长：5 段 × 48 字节再加分隔符，200 字节量级很正常。
             * 曾经用 char tmp[192] 兜着 —— 超过 191 字节就把尾段砍掉，
             * 随机对拍抓到过：`…／Lo-Fi Chillout／Groove Salad` 变成 `Groov`。
             * 小串走栈，大串按 n 现分配，不设第二个人为上限。 */
            char sbuf[FR_UC_SEG * 4];
            char *tmp = sbuf;
            if (n + 1 > (int)sizeof sbuf) {
                tmp = malloc((size_t)n + 1);
                if (!tmp)
                    return;
            }
            fr_js_unescape(s, n, tmp);
            split_group(tmp, segs, nseg);
            if (tmp != sbuf)
                free(tmp);
        }
        return;
    }
    fr_js_skip(j);
}

/* 解一条；-1 = 跳过。lineno 是文件里的行号，报错时带上它能直接定位到那一行 */
static int parse_item(fr_usercat *u, fr_js *j, int lineno, const char *fn)
{
    const char *ns = NULL;                 /* 台名/链接先记住原始位置，最后一次性进 arena */
    int nn = 0;
    const char *us = NULL;
    int un = 0;
    char segs[FR_UC_LV + 2][FR_UC_SEG];
    int nseg = 0;
    const char *k;
    int kn;

    memset(segs, 0, sizeof segs);
    while (fr_js_next_key(j, &k, &kn) == 1) {
        if (key_is(k, kn, "name", "title", "station")) {
            const char *s;
            int n;
            if (fr_js_str(j, &s, &n) == 0) {
                ns = s;
                nn = n;
            } else {
                fr_js_skip(j);
            }
        } else if (key_is(k, kn, "url", "stream", "src")) {
            const char *s;
            int n;
            if (fr_js_str(j, &s, &n) == 0) {
                us = s;
                un = n;
            } else {
                fr_js_skip(j);
            }
        } else if (key_is(k, kn, "group", "category", "genre")) {
            read_group(j, segs, &nseg);
        } else {
            fr_js_skip(j);                    /* 未知字段忽略：以后加字段不破老文件；
                                               * 老台单里的 codec / bitrate 就走这里被忽略 */
        }
    }

    if (!ns || nn <= 0 || !us || un <= 0) {
        u->skipped++;
        fr_logf("[stations] %s 第 %d 行：缺 name/url，已跳过", fn, lineno);
        return -1;
    }
    char *nm = (char *)arena_take(u, ns, nn);
    char *ur = (char *)arena_take(u, us, un);
    if (!nm || !ur) {
        u->skipped++;
        return -1;
    }
    trim8(nm);
    trim8(ur);
    if (!nm[0] || !ur[0]) {
        u->skipped++;
        fr_logf("[stations] %s 第 %d 行：name/url 是空白，已跳过", fn, lineno);
        return -1;
    }
    if ((int)strlen(nm) > FR_UC_NAMEMAX || (int)strlen(ur) > FR_UC_URLMAX) {
        u->skipped++;
        u->toolong++;
        fr_logf("[stations] %s 第 %d 行：「%s」名 %d 字节 / 链接 %d 字节，超上限已跳过", fn,
                lineno, nm, (int)strlen(nm), (int)strlen(ur));
        return -1;
    }
    if (strncasecmp(ur, "http://", 7) && strncasecmp(ur, "https://", 8)) {
        u->skipped++;
        fr_logf("[stations] %s 第 %d 行：「%s」协议不是 http(s)，已跳过", fn, lineno, nm);
        return -1;
    }

    int grp = resolve_group(u, segs, nseg);
    item_push(u, grp, nm, ur);
    return 0;
}

/* 记事本存 UTF-8 会带 BOM；拿单引号当引号用的也不少，就地转掉 */
static void normalize(char *b, size_t n)
{
    if (n >= 3 && (unsigned char)b[0] == 0xEF && (unsigned char)b[1] == 0xBB &&
        (unsigned char)b[2] == 0xBF)
        memmove(b, b + 3, n - 2);

    int in_dq = 0;
    for (size_t i = 0; b[i]; i++) {
        if (in_dq && b[i] == '\\') {
            i++;
            continue;
        }
        if (b[i] == '"')
            in_dq = !in_dq;
        else if (b[i] == '\'' && !in_dq)
            b[i] = '"';
    }
}

static int load_file(fr_usercat *u, const char *path, const char *fn)
{
    char *buf = NULL;
    size_t len = 0;
    if (fr_js_load(path, &buf, &len) != 0 || !buf) {
        fr_logf("[stations] 读不动 %s", fn);
        return -1;
    }
    normalize(buf, len);

    fr_js j;
    fr_js_begin(&j, buf, len);
    if (fr_js_expect(&j, '{') != 0) {
        fr_logf("[stations] %s 顶层不是对象，跳过", fn);
        free(buf);
        return -1;
    }

    int line = 1;
    const char *scanned = buf;       /* 已数过换行的位置：不做每台从头数一遍的 O(n²) */
    const char *k;
    int kn;
    while (fr_js_next_key(&j, &k, &kn) == 1) {
        if (!key_is(k, kn, "stations", "items", "channels")) {
            fr_js_skip(&j);                   /* v / 未知顶层字段 */
            continue;
        }
        if (fr_js_expect(&j, '[') != 0) {
            fr_js_skip(&j);
            continue;
        }
        for (;;) {
            fr_js_ws(&j);
            int c = fr_js_ch(&j);
            if (c < 0)
                break;
            if (c == ']') {
                j.p++;
                break;
            }
            if (c == ',') {                   /* 尾逗号 / 多余逗号一律容忍 */
                j.p++;
                continue;
            }
            if (c == '{') {
                j.p++;
                for (const char *q = scanned; q < j.p; q++)
                    if (*q == '\n')
                        line++;
                scanned = j.p;
                parse_item(u, &j, line, fn);
            } else {
                fr_js_skip(&j);
            }
        }
    }
    free(buf);
    return 0;
}

/* ---------- 对外 ---------- */

int uc_load(const char *dir, fr_usercat *u)
{
    memset(u, 0, sizeof *u);
    node_new(u, -1, "");                      /* UC_ROOT */

    static char names[FR_UC_MAXFILE][192];
    int nf = 0;
    DIR *d = opendir(dir);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) && nf < FR_UC_MAXFILE) {
            int n = (int)strlen(e->d_name);
            if (n < 6 || strcasecmp(e->d_name + n - 5, ".json"))
                continue;
            char full[320];
            snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
            FILE *f = fopen(full, "rb");
            if (!f)
                continue;
            fclose(f);
            snprintf(names[nf], sizeof names[nf], "%s", e->d_name);
            nf++;
        }
        closedir(d);
    }
    for (int i = 0; i < nf; i++)              /* 文件名序决定文件之间的先后 */
        for (int k = i + 1; k < nf; k++)
            if (strcmp(names[i], names[k]) > 0) {
                char t[192];
                memcpy(t, names[i], sizeof t);
                memcpy(names[i], names[k], sizeof t);
                memcpy(names[k], t, sizeof t);
            }

    for (int i = 0; i < nf; i++) {
        char full[320];
        snprintf(full, sizeof full, "%s/%s", dir, names[i]);
        if (load_file(u, full, names[i]) == 0)
            u->files++;
    }
    finalize(u);
    build_orders(u);
    fr_logf("[stations] %s：%d 文件 / %d 台 / %d 组 / 跳过 %d 条（超长 %d）%s", dir, u->files,
            u->nitem, u->nnode - 1, u->skipped, u->toolong,
            u->capped ? "（已到 60000 台上限）" : "");
    return u->files > 0 ? 0 : -1;
}

void uc_free(fr_usercat *u)
{
    for (int i = 0; i < u->nnode; i++)
        free(u->node[i].order);
    free(u->node);
    free(u->item);
    fr_uc_chunk *c = u->chunk;
    while (c) {
        fr_uc_chunk *nx = c->next;
        free(c);
        c = nx;
    }
    memset(u, 0, sizeof *u);
}

const fr_uc_node *uc_node(const fr_usercat *u, int i)
{
    return (i >= 0 && i < u->nnode) ? &u->node[i] : NULL;
}

const fr_uc_item *uc_item(const fr_usercat *u, int i)
{
    return (i >= 0 && i < u->nitem) ? &u->item[i] : NULL;
}

int uc_entry_n(const fr_usercat *u, int node)
{
    if (node < 0 || node >= u->nnode)
        return 0;                        /* 重载后表变了，旧下标一律当空 */
    return u->node[node].norder;
}

/* 第 k 项：序列已预排好，这里只解码 */
int uc_entry(const fr_usercat *u, int node, int k, int *is_group)
{
    if (node < 0 || node >= u->nnode)
        return -1;
    const fr_uc_node *nd = &u->node[node];
    if (!nd->order || k < 0 || k >= nd->norder)
        return -1;
    int v = nd->order[k];
    if (v > 0) {
        if (is_group)
            *is_group = 1;
        return v - 1;
    }
    if (is_group)
        *is_group = 0;
    return -v - 1;
}

int uc_path_of(const fr_usercat *u, int item, char *out, int cap)
{
    const fr_uc_item *it = uc_item(u, item);
    if (!it) {
        if (cap)
            out[0] = 0;
        return 0;
    }
    int idx[FR_UC_LV];
    int n = 0;
    for (int g = it->grp; g > 0 && n < FR_UC_LV; g = u->node[g].parent)
        idx[n++] = g;

    int w = 0;
    for (int i = n - 1; i >= 0; i--) {
        int len = snprintf(out + w, (size_t)(cap - w), "%s%s", (w ? "/" : ""),
                           u->node[idx[i]].name);
        if (len < 0 || w + len >= cap)
            break;
        w += len;
    }
    return w;
}

/* ---------- 自测 ---------- */

static void dump_node(const fr_usercat *u, int n, int depth)
{
    char pad[24];
    int p = depth * 2;
    if (p > 20)
        p = 20;
    memset(pad, ' ', (size_t)p);
    pad[p] = 0;

    if (n != UC_ROOT) {
        const fr_uc_node *nd = &u->node[n];
        printf("[user] %s+ %s  (%d 台, key=%d)\n", pad, nd->name, nd->count,
               nd->minseq == INT_MAX ? -1 : nd->minseq);
    }
    for (int k = 0;; k++) {
        int is_grp = 0;
        int e = uc_entry(u, n, k, &is_grp);
        if (e < 0)
            break;
        if (is_grp)
            dump_node(u, e, depth + 1);
        else
            printf("[user] %s  · %s  seq=%d\n", pad, u->item[e].name, u->item[e].seq);
    }
}

void uc_dump(const fr_usercat *u)
{
    printf("[user] files=%d items=%d groups=%d skipped=%d capped=%d\n", u->files, u->nitem,
           u->nnode - 1, u->skipped, u->capped);
    dump_node(u, UC_ROOT, 0);
    fflush(stdout);
}
