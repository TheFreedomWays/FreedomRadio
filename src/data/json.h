#ifndef FR_JSON_H
#define FR_JSON_H

#include <stddef.h>

/* 极简 JSON 扫描器：只服务我们自己的两个文件（stations.json、收藏/最近）。
 * 不做 DOM、不递归建树，一次读进内存、按切片取值，字符串由调用方复制。
 * 好处：10 MB 数据在 RK3568 上解析进 100 ms 量级，内存只多一份 arena。 */

typedef struct {
    const char *p;
    const char *end;
} fr_js;

/* 整个文件读进 malloc 缓冲；成功返回 0，*buf 由调用方 free */
int  fr_js_load(const char *path, char **buf, size_t *len);

void fr_js_begin(fr_js *j, const char *buf, size_t len);
int  fr_js_ch(const fr_js *j);              /* 当前字符，EOF 返回 -1 */
void fr_js_ws(fr_js *j);                    /* 跳过空白 */
int  fr_js_expect(fr_js *j, char c);        /* 吃掉 c（先跳空白），不是 c 返回 -1 */

/* 对象内取下一个 key（返回到 ':' 之后）；对象结束时返回 0 */
int  fr_js_next_key(fr_js *j, const char **k, int *klen);

/* 读一个字符串值，返回 [*s, *s+*n) 原始切片（未反转义）；不是字符串返回 -1 */
int  fr_js_str(fr_js *j, const char **s, int *n);
int  fr_js_skip(fr_js *j);                  /* 跳过一个值（字符串/数字/嵌套） */

/* 把 [s, s+n) 的 JSON 串内容反转义进 out（out 至少 n+1 字节），返回写入长度 */
int  fr_js_unescape(const char *s, int n, char *out);

#endif
