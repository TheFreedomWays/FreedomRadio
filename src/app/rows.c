/*
 * rows —— 把三套数据（电台树 / 收藏 / 最近）折成同一份「行表」交给列表页。
 *
 * 页面只认行号：`cur[view]` 是绝对下标，上下键加减它，翻页时页面自己算可视窗口。
 * 一行要么是组行（is_group、带 node 与 kids，能进去），要么是台行（带 item 与 url，能播）——
 * 电台树里两种行同层混排，收藏与最近则全是台行（rows_is_station 就是给这个差别用的）。
 *
 * 只构造当前这一屏要的可见行（rows_build 按 from/count 取），不缓存整棵树：
 * 台单最大 6 万台，为翻页留一份完整行表没有意义。
 */
#include "rows.h"

#include <stdio.h>
#include <string.h>

#include "ui/i18n.h"

int rows_view(const fr_state *s)
{
    switch (s->tab) {
    case FR_TAB_FAV:    return V_FAV;
    case FR_TAB_RECENT: return V_RECENT;
    default:            return V_LIST;
    }
}

int rows_count(const fr_state *s)
{
    switch (s->tab) {
    case FR_TAB_FAV:
        return s->nfav;
    case FR_TAB_RECENT:
        return s->nrecent;
    default:
        return s->uc_ok ? uc_entry_n(&s->uc, s->my_node) : 0;
    }
}

int rows_is_station(const fr_state *s)
{
    if (s->tab == FR_TAB_LIST)
        return 0;                    /* 树里组台混排，得看具体那一行 */
    return 1;
}

int rows_build(const fr_state *s, fr_row *out, int from, int n)
{
    int total = rows_count(s);
    int k = 0;
    for (int i = from; i < total && k < n; i++, k++) {
        memset(&out[k], 0, sizeof out[k]);
        out[k].node = -1;
        out[k].item = -1;
        switch (s->tab) {
        case FR_TAB_FAV:
            out[k].name = s->fav[i].name;
            out[k].sub = s->fav[i].sub;
            out[k].url = s->fav[i].url;
            break;
        case FR_TAB_RECENT:
            out[k].name = s->recent[i].name;
            out[k].sub = s->recent[i].sub;
            out[k].url = s->recent[i].url;
            break;
        default: {
            int isg = 0;
            int idx = uc_entry(&s->uc, s->my_node, i, &isg);
            if (idx < 0)
                return k;
            if (isg) {
                const fr_uc_node *nd = uc_node(&s->uc, idx);
                out[k].name = nd->name;
                out[k].is_group = 1;
                out[k].node = idx;
                out[k].kids = nd->count;
            } else {
                const fr_uc_item *it = uc_item(&s->uc, idx);
                out[k].name = it->name;
                out[k].url = it->url;
                out[k].item = idx;
            }
            break;
        }
        }
    }
    return k;
}

int rows_cur_row(const fr_state *s, fr_row *out)
{
    return rows_build(s, out, s->cur[rows_view(s)], 1) == 1 ? 0 : -1;
}

/* 面包屑「电台 · 中国 · 国家台 · 10 台」。
 * 从最内层往外拼，放不下就丢掉最外面那一层、前头补省略号。 */
static int join_crumb(int start, int ns, const char **seg, char *out, int cap)
{
    int w = snprintf(out, (size_t)cap, "%s%s", start ? "… · " : "", T(S_CRUMB_ROOT));
    if (w > cap - 1)
        w = cap - 1;
    for (int i = ns - 1; i >= start; i--) {
        w += snprintf(out + w, (size_t)(cap - w), " · %s", seg[i]);
        if (w > cap - 1)
            return w;                  /* 写满了：返回"本该多长"，交给调用方决定丢层 */
    }
    return w;
}

static void list_crumb(const fr_state *s, char *buf, int cap)
{
    if (!s->uc_ok) {
        snprintf(buf, cap, "%s", T(S_CRUMB_NO_TABLE));
        return;
    }
    const char *seg[FR_UC_LV];
    int ns = 0;
    for (int nd = s->my_node; nd > UC_ROOT && ns < FR_UC_LV;) {
        const fr_uc_node *n = uc_node(&s->uc, nd);
        if (!n)
            break;
        seg[ns++] = n->name;
        nd = n->parent;
    }

    /* 尾巴那个「N 台」必须是**当前所在组**的台数，不是全库台数。
     * 曾经写成 root->count，进到「国家台」还显示 38335 台，跟右边的「10 项」打架。 */
    const fr_uc_node *cur = uc_node(&s->uc, s->my_node);
    if (!cur)
        cur = uc_node(&s->uc, UC_ROOT);
    int total = cur ? cur->count : 0;
    int w = 0;
    for (int start = 0; start < ns; start++) {
        w = join_crumb(start, ns, seg, buf, cap);
        if (w < cap - 24 || start >= ns - 1) {
            snprintf(buf + (w < cap ? w : cap - 1), (size_t)(cap - (w < cap ? w : cap - 1)),
                     T(S_FMT_CRUMB_STN), total);
            return;
        }
    }
    w = join_crumb(ns ? ns - 1 : 0, ns, seg, buf, cap);
    if (w < cap)
        snprintf(buf + w, (size_t)(cap - w), T(S_FMT_CRUMB_STN), total);
}

void rows_crumb(const fr_state *s, char *buf, int cap)
{
    switch (s->tab) {
    case FR_TAB_FAV:
        snprintf(buf, cap, T(S_FMT_CRUMB_FAV), s->nfav);
        return;
    case FR_TAB_RECENT:
        snprintf(buf, cap, T(S_FMT_CRUMB_RECENT), s->nrecent);
        return;
    default:
        list_crumb(s, buf, cap);
        return;
    }
}

const char *rows_empty_hint(const fr_state *s)
{
    switch (s->tab) {
    case FR_TAB_FAV:
        return s->nfav ? "" : T(S_E_FAV);
    case FR_TAB_RECENT:
        return s->nrecent ? "" : T(S_E_RECENT);
    default:
        if (!s->uc_ok)
            return T(S_E_NO_TABLE);
        return T(S_E_EMPTY_GROUP);
    }
}
