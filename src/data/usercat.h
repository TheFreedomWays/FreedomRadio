#ifndef FR_USERCAT_H
#define FR_USERCAT_H

#include <stddef.h>
#include <stdint.h>

/* 电台表：<data>/stations 下的 *.json 就是全部电台数据 —— 只有这一套格式，
 * 没有「内置库」和「自定义库」之分。随包那套也是按这个格式发的
 * （旧 stations.json 用 tools/convert-stations.py 转过来）。
 *
 * 格式契约见仓库 FORMAT-电台表.md，这里只认三件事：
 *   一台三个必填字段  name / url / group
 *   层级 = group 数组的长度（字符串写法按 / 切），根层也能直接放台
 *   顺序 = 条目在文件里的先后（组的排序键 = 它子树里第一台的序号）
 *
 * 两条与规模有关的实现选择（别改回去）：
 *   台名/链接走分块 arena，不定长数组 —— 实测最长链接 7833 字节，
 *   定长 384 会把它截成播不了的地址；定长 8KB 又要 300 MB。
 *   每层的显示序列在 finalize 里一次算好（order），uc_entry 变 O(1) ——
 *   否则 2 万台的一层每帧都要重排一次，滚动必卡。 */

#define FR_UC_LV       5        /* 组路径级数上限：3 级日常 + 2 级冗余 */
#define FR_UC_SEG      49       /* 每级组名 48 字节 + 0（最长国名 30 字节） */
#define FR_UC_MAXITEM  60000    /* 合并后台数上限（旧库 38335 + 余量） */
#define FR_UC_MAXGRP   4097     /* 节点上限，含根节点（下标 0）：真组最多 4096 */
#define FR_UC_MAXFILE  64       /* 最多扫这么多个 *.json */
#define FR_UC_NAMEMAX  256      /* 单个台名上限（字节），超过跳过并记日志 */
#define FR_UC_URLMAX   8192     /* 单个链接上限（字节），超过跳过并记日志 */

/* 编码：只用来把流内报出的解码器名换成界面上的短标签，
 * 台单里不再有 codec / bitrate 字段（编码与码率一律从流里读）。 */
typedef enum {
    FR_CODEC_UNKNOWN = 0,
    FR_CODEC_MP3,
    FR_CODEC_AAC,
    FR_CODEC_AACPLUS,
    FR_CODEC_OGG,
    FR_CODEC_OTHER
} fr_codec;

const char *fr_codec_name(unsigned char codec);

/* codec 字符串 → 枚举。台单字段与流内真值走同一张表，
 * 免得「mp3」在一处认、另一处认不出。 */
unsigned char fr_codec_from_name(const char *s);

typedef struct fr_uc_chunk {  /* 字符串块：块内地址在扩容后依然有效 */
    struct fr_uc_chunk *next;
    size_t cap, used;
} fr_uc_chunk;

typedef struct {
    char name[FR_UC_SEG];
    int  parent;        /* -1 = 根 */
    int  first_child;   /* 子组链头 */
    int  last_child;    /* 子组链尾，追加 O(1) */
    int  next_sib;
    int  first;         /* 直属台的链头，-1 = 没有 */
    int  last;          /* 直属台链尾 */
    int  minseq;        /* 子树里第一台的序号 —— 就是它在同层的排序键 */
    int  count;         /* 子树台数（含后代） */
    int *order;         /* 本层显示序列：组 = 节点下标 + 1，台 = -(台下标 + 1) */
    int  norder;
} fr_uc_node;

typedef struct {
    const char *name;   /* 指向 arena，NUL 结尾，不截断 */
    const char *url;
    int   grp;          /* 所属组节点下标，0 = 根层 */
    int   seq;          /* 全局序号：多文件按文件名序 + 文件内出现序 */
    int   next;         /* 同组下一台 */
} fr_uc_item;

typedef struct {
    fr_uc_node  *node;   int nnode, capnode;
    fr_uc_item  *item;   int nitem, capitem;
    fr_uc_chunk *chunk;  /* 字符串 arena 的块链 */
    int skipped;         /* 跳过的条目数（缺字段 / 协议不对 / 超长） */
    int toolong;         /* 其中因为超长被跳过的 */
    int files;           /* 读成功的文件数 */
    int capped;          /* 是否撞到 FR_UC_MAXITEM */
    int grpfull;         /* 是否撞到 FR_UC_MAXGRP（撞了之后台挂上层，只报一次） */
} fr_usercat;

/* 扫 dir 下所有 *.json（按文件名排序合并）。0 = 至少读到一个文件 */
int  uc_load(const char *dir, fr_usercat *u);
void uc_free(fr_usercat *u);

#define UC_ROOT 0                   /* 根节点恒为下标 0 */

const fr_uc_node *uc_node(const fr_usercat *u, int i);
const fr_uc_item *uc_item(const fr_usercat *u, int i);

/* 取 node 这一层按显示顺序的第 k 项：组和台混排，
 * 组的键是子树首台序号、台的键是自身序号，谁小谁在前。
 * 返回下标（>=0），*is_group 告出是组还是台；越界返回 -1。 */
int  uc_entry(const fr_usercat *u, int node, int k, int *is_group);
int  uc_entry_n(const fr_usercat *u, int node);

/* 由台下标反查路径串「音乐/爵士」，给前台面板用；返回写长度 */
int  uc_path_of(const fr_usercat *u, int item, char *out, int cap);

/* 自测：把树按显示顺序打印到 stdout（--user 用） */
void uc_dump(const fr_usercat *u);

#endif
