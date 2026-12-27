/*
 * json —— 只够读台单用的极简扫描器，不建 AST、不做错误恢复。
 *
 * 台单格式只要「对象里按 key 取值」这一条路径，所以这里给的是
 * 流式接口：fr_js_expect('{') 之后循环 fr_js_next_key → 认识的键走 fr_js_str，
 * 不认识的走 fr_js_skip 整段跳掉。**这就是台单里多出 codec / bitrate 或任何未知字段
 * 都不报错的原因**，别改成「遇到未知键就失败」。
 *
 * 返回值基本都是 0/-1：-1 表示格式坏了，调用方整份台单作废，不做局部修复。
 * fr_js_str 拿到的是缓冲里的**原始切片**（可能带 \uXXXX 转义与换行），
 * 要落盘或上屏前必须过 fr_js_unescape。切片不拷贝、不 NUL 结尾，长度单独给。
 */
#define _GNU_SOURCE
#include "json.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int fr_js_load(const char *path, char **buf, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return -1;
    }
    long sz = ftell(f);
    if (sz <= 0) {
        fclose(f);
        return -1;
    }
    rewind(f);
    char *b = malloc((size_t)sz + 1);
    if (!b) {
        fclose(f);
        return -1;
    }
    size_t got = fread(b, 1, (size_t)sz, f);
    fclose(f);
    b[got] = 0;
    *buf = b;
    *len = got;
    return 0;
}

void fr_js_begin(fr_js *j, const char *buf, size_t len)
{
    j->p = buf;
    j->end = buf + len;
}

int fr_js_ch(const fr_js *j)
{
    return (j->p < j->end) ? (unsigned char)*j->p : -1;
}

void fr_js_ws(fr_js *j)
{
    while (j->p < j->end && isspace((unsigned char)*j->p))
        j->p++;
}

int fr_js_expect(fr_js *j, char c)
{
    fr_js_ws(j);
    if (j->p < j->end && *j->p == c) {
        j->p++;
        return 0;
    }
    return -1;
}

/* 从当前指针读一个字符串（要求当前是 '"'），返回内部切片 */
static int raw_str(fr_js *j, const char **s, int *n)
{
    fr_js_ws(j);
    if (j->p >= j->end || *j->p != '"')
        return -1;
    const char *q = j->p + 1;
    const char *begin = q;
    while (q < j->end && *q != '"') {
        if (*q == '\\' && q + 1 < j->end)
            q++;
        q++;
    }
    if (q >= j->end) {
        j->p = j->end;
        return -1;
    }
    *s = begin;
    *n = (int)(q - begin);
    j->p = q + 1;
    return 0;
}

int fr_js_next_key(fr_js *j, const char **k, int *klen)
{
    fr_js_ws(j);
    int c = fr_js_ch(j);
    if (c == ',' || c == '{') {
        if (c == ',')
            j->p++;
        fr_js_ws(j);
        c = fr_js_ch(j);
    }
    if (c == '}') {
        j->p++;
        return 0;
    }
    if (c != '"')
        return 0;
    if (raw_str(j, k, klen) != 0)
        return 0;
    if (fr_js_expect(j, ':') != 0)
        return 0;
    return 1;
}

int fr_js_str(fr_js *j, const char **s, int *n)
{
    return raw_str(j, s, n);
}

int fr_js_skip(fr_js *j)
{
    fr_js_ws(j);
    int c = fr_js_ch(j);
    if (c < 0)
        return -1;
    if (c == '"') {
        const char *s;
        int n;
        return raw_str(j, &s, &n);
    }
    if (c == '{' || c == '[') {
        char open = (char)c, close = (c == '{') ? '}' : ']';
        int depth = 0;
        while (j->p < j->end) {
            char ch = *j->p++;
            if (ch == '"') {                 /* 跳过字符串里的括号 */
                j->p--;
                const char *s;
                int n;
                if (raw_str(j, &s, &n) != 0)
                    return -1;
                continue;
            }
            if (ch == open)
                depth++;
            else if (ch == close) {
                depth--;
                if (depth == 0)
                    return 0;
            }
        }
        return -1;
    }
    while (j->p < j->end) {
        char ch = *j->p;
        if (ch == ',' || ch == '}' || ch == ']' || isspace((unsigned char)ch))
            return 0;
        j->p++;
    }
    return 0;
}

int fr_js_unescape(const char *s, int n, char *out)
{
    int w = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] != '\\' || i + 1 >= n) {
            out[w++] = s[i];
            continue;
        }
        i++;
        switch (s[i]) {
        case 'n': out[w++] = '\n'; break;
        case 't': out[w++] = '\t'; break;
        case 'r': out[w++] = '\r'; break;
        case 'b': out[w++] = '\b'; break;
        case 'f': out[w++] = '\f'; break;
        case 'u': {
            /* 只处理 BMP；代理对直接降级成 '?'，我们的数据里没有 */
            if (i + 4 >= n) {
                out[w++] = '?';
                break;
            }
            char hex[5] = { s[i + 1], s[i + 2], s[i + 3], s[i + 4], 0 };
            unsigned cp = (unsigned)strtoul(hex, NULL, 16);
            i += 4;
            if (cp < 0x80) {
                out[w++] = (char)cp;
            } else if (cp < 0x800) {
                out[w++] = (char)(0xC0 | (cp >> 6));
                out[w++] = (char)(0x80 | (cp & 0x3F));
            } else {
                out[w++] = (char)(0xE0 | (cp >> 12));
                out[w++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[w++] = (char)(0x80 | (cp & 0x3F));
            }
            break;
        }
        default: out[w++] = s[i]; break;
        }
    }
    out[w] = 0;
    return w;
}
