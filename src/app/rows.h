#ifndef FR_ROWS_H
#define FR_ROWS_H

#include "state.h"

/* 「当前视图有多少行、第几行长什么样」——只查数据，不画、不改状态。
 * 电台树 / 收藏 / 最近三种来源收敛成同一种行，
 * 于是滚动与绘制各写一次就够。 */

typedef struct {
    const char *name;
    const char *sub;     /* 台行：分组路径「中国·国家台」或收藏/最近的语义标签 */
    const char *url;     /* 电台行才有 */
    uint8_t     is_group;/* 1 = 组行（点进去），0 = 台/普通行 */
    int         node;    /* 组行：uc 节点下标 */
    int         item;    /* 台行：uc 台下标（拿所属分组路径用），-1 = 收藏/最近的副本 */
    int         kids;    /* 组行：子树里的台数 */
} fr_row;

int  rows_view(const fr_state *s);          /* 当前视图键 V_* */
int  rows_count(const fr_state *s);
/* 从 from 开始填 n 行，返回实际行数 */
int  rows_build(const fr_state *s, fr_row *out, int from, int n);
/* 当前光标那一行，0 = 拿到，-1 = 空列表 */
int  rows_cur_row(const fr_state *s, fr_row *out);
int  rows_is_station(const fr_state *s);    /* 当前视图的行是否都可播 */
void rows_crumb(const fr_state *s, char *buf, int cap);
const char *rows_empty_hint(const fr_state *s);

#endif
