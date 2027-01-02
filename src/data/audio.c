#define _GNU_SOURCE
#include "audio.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "platform/paths.h"

/* 只要 12 个符号；mpv 的 ABI 只在这一处出现（和 ui/ft_dyn.c 同一个套路） */
typedef void mpv_handle;
typedef struct { int event_id; int error; uint64_t reply_userdata; void *data; } mpv_event;
typedef struct {
    int reason;
    int error;
    int64_t playlist_entry_id;
    int64_t playlist_insert_id;
    int playlist_insert_num_entries;
} mpv_event_end_file;

enum {
    MPV_FORMAT_NONE = 0, MPV_FORMAT_STRING, MPV_FORMAT_OSD_STRING, MPV_FORMAT_FLAG,
    MPV_FORMAT_INT64, MPV_FORMAT_DOUBLE
};
enum { MPV_EVENT_NONE = 0, MPV_EVENT_SHUTDOWN = 1, MPV_EVENT_END_FILE = 7, MPV_EVENT_FILE_LOADED = 8 };
enum { MPV_END_FILE_REASON_EOF = 0, MPV_END_FILE_REASON_STOP = 1,
       MPV_END_FILE_REASON_QUIT = 2, MPV_END_FILE_REASON_ERROR = 3 };

typedef mpv_handle *(*fn_create)(void);
typedef int  (*fn_init)(mpv_handle *);
typedef int  (*fn_opt)(mpv_handle *, const char *, const char *);
typedef int  (*fn_cmd)(mpv_handle *, const char **);
typedef int  (*fn_set_str)(mpv_handle *, const char *, const char *);
typedef int  (*fn_set_prop)(mpv_handle *, const char *, int, void *);
typedef int  (*fn_get_prop)(mpv_handle *, const char *, int, void *);
typedef char *(*fn_get_str)(mpv_handle *, const char *);
typedef void (*fn_free)(void *);
typedef mpv_event *(*fn_wait)(mpv_handle *, double);
typedef void (*fn_destroy)(mpv_handle *);
typedef const char *(*fn_err)(int);

static struct {
    void *lib;
    fn_create create;
    fn_init init;
    fn_opt opt;
    fn_cmd cmd;
    fn_set_str set_str;
    fn_set_prop set_prop;
    fn_get_prop get_prop;
    fn_get_str get_str;
    fn_free mfree;
    fn_wait wait;
    fn_destroy destroy;
    fn_err errstr;

    mpv_handle *h;
    fr_au_state st;
    int vol;
    int loaded;
    int64_t deadline_ms;
    int64_t wait_ms;      /* 本次允许的等待上限，只用于日志 */
    int64_t props_at;     /* 上次读属性的时刻（节流用，见 au_tick） */
    int64_t tech_at;      /* 上次读流内编码/码率的时刻（1 s 节流） */
    int tune;             /* 1 = 队列当前这条是换台声，电台还在后面排着 */
    int tune_seen;        /* 换台声自己的 FILE_LOADED 已收到（第二条才是电台） */
    int64_t tune_until;   /* 换台声该结束的时刻（定长兜底，不只靠 EOF 事件） */
    int ignore_end;       /* 1 = 下一条 END_FILE 是「换掉换台声」，不是电台出错 */
    int reself;           /* 1 = 下一条 END_FILE(STOP) 是自己下 loadfile 顶掉旧连接换来的 */
    int retried;          /* 1 = 这一台首连超时已经自动重发过一次 */
    int stalled;          /* 1 = 这一台播放中断流已经自动救过一次 */
    int64_t t0_ms;        /* 这一台开始等的时刻；自动重发不重置，界面秒数才连续 */
    double adv_pos;       /* 上次看到的播放位置 time-pos */
    int64_t adv_ms;       /* 播放位置最后一次前进的时刻（卡死判定用） */
    int cache_stall;      /* 1 = mpv 报 paused-for-cache，正在等缓存（界面显示「… 缓冲中」） */
    int64_t cache_ms;     /* paused-for-cache 变成真的时刻（判「一直在缓冲」用） */
    double time;
    char url[384];
    char title[128];
    char reason[64];
    fr_rsn rsn;          /* 失败原因类别：界面按当前语言取词（见 ui/i18n.h） */
    char codec[24];       /* 流内解码器名，如 "aac"/"mp3"；空 = 还没读到 */
    int  kbps;            /* 流内码率，0 = 拿不到 */
} A;

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void set_fail(fr_rsn kind, const char *s)
{
    A.rsn = kind;
    snprintf(A.reason, sizeof A.reason, "%s", s);
}

/* 起播等多久算失败。实测最慢的台 4.0 s 起播，默认取 6 s（反馈比 8 s 跟手）。
 * 现场遇到疑似慢台时用 FR_AU_CONNECT_MS=30000 复核，不要改代码。 */
int64_t au_connect_ms(void)
{
    const char *e = getenv("FR_AU_CONNECT_MS");
    int v = e ? atoi(e) : 0;
    if (v < 2000)
        v = 6000;
    if (v > 60000)
        v = 60000;
    return (int64_t)v;
}

/* 这台流允许等多久。HLS 天生慢（要先拉一段 .ts 分片才出声），给 15 s；
 * 普通 mp3/aac 直播给默认 6 s。设了 FR_AU_CONNECT_MS 就统一听它的，方便做对比测试。 */
static int64_t deadline_for(const char *url)
{
    const char *e = getenv("FR_AU_CONNECT_MS");
    if (e && atoi(e) > 0)
        return au_connect_ms();
    if (strstr(url, ".m3u8") || strstr(url, ".m3u"))
        return 15000;
    return au_connect_ms();
}

/* 自动重发 / 自动重连的等待上限：比首连短一档。
 * 第一次已经用满预算还没出声，说明这条 CDN 不是「稍慢」；第二次只覆盖短抖动，
 * 真死的地址就该快点给结论（普通流 6 s → 4 s，HLS 15 s → 10 s）。
 * 缩短的是「再等多久」，不是重试次数——每台每条路仍然只自动试一次。 */
static int64_t retry_deadline_for(const char *url)
{
    int64_t v = deadline_for(url);
    return v * 2 / 3;
}

/* 播放中「流不往前走了」多久算断流。
 * 起播后 mpv 的 time-pos 是一直推进的（缓存 20 s，正常抖动碰不到它），
 * 一旦 CDN 挂住不送数据，mpv 只是停在那儿缓冲、**不报 END_FILE**，
 * 界面就会一直显示「播放中」却没声音——这正是最容易被当成「没 bug」的假状态。
 * 5 s 是「耳朵已经听出断了」与「别把一次抖动静音误判成断流」的折中。 */
#define STALL_MS 5000

static int load_syms(void)
{
    static const char *names[] = { "libmpv.so.2", "libmpv.so.1", "libmpv.so",
                                   "/data/store/apps/bilinana/lib/mpv/libmpv.so.2",
                                   "/data/store/apps/qmunana/lib/mpv/libmpv.so.2",
                                   "/usr/share/banana/media/bilinana/lib/mpv/libmpv.so.2",
                                   "/usr/share/banana/media/qmunana/lib/mpv/libmpv.so.2" };
    /* RTLD_LAZY 是必须的：ROM 里的 libmpv 链了 libpulse（PULSE_0），而系统只有
     * lib/stubs/libpulse.so.0 这个空壳（连 pa_context_* 都没导出）。我们固定
     * ao=alsa、永不碰音频服务的 API，让这些符号「用到再解析」即可；
     * RTLD_NOW 会在 dlopen 当场失败。 */
    for (size_t i = 0; i < sizeof names / sizeof names[0] && !A.lib; i++) {
        A.lib = dlopen(names[i], RTLD_LAZY | RTLD_GLOBAL);
        if (!A.lib)
            fr_logf("audio: dlopen %s 失败：%s", names[i], dlerror());
    }
    if (!A.lib) {
        fr_logf("audio: 找不到 libmpv");
        return -1;
    }
#define SYM(field, name)                                                   \
    do {                                                                   \
        *(void **)(&A.field) = dlsym(A.lib, name);                          \
        if (!A.field) {                                                    \
            fr_logf("audio: libmpv 缺符号 %s", name);                       \
            return -1;                                                     \
        }                                                                  \
    } while (0)
    SYM(create, "mpv_create");
    SYM(init, "mpv_initialize");
    SYM(opt, "mpv_set_option_string");
    SYM(cmd, "mpv_command");
    SYM(set_str, "mpv_set_property_string");
    SYM(set_prop, "mpv_set_property");
    SYM(get_prop, "mpv_get_property");
    SYM(get_str, "mpv_get_property_string");
    SYM(mfree, "mpv_free");
    SYM(wait, "mpv_wait_event");
    SYM(destroy, "mpv_terminate_destroy");
    A.errstr = (fn_err)dlsym(A.lib, "mpv_error_string");
#undef SYM
    return 0;
}

int au_init(int vol)
{
    memset(&A, 0, sizeof A);
    A.st = FR_AU_OFF;
    A.vol = vol;
    if (load_syms() != 0)
        return -1;

    A.h = A.create();
    if (!A.h) {
        fr_logf("audio: mpv_create 失败");
        return -1;
    }
    A.opt(A.h, "vo", "null");            /* 我们不用 mpv 出画 */
    A.opt(A.h, "ao", "alsa");
    A.opt(A.h, "audio-display", "no");
    A.opt(A.h, "idle", "yes");
    A.opt(A.h, "cache", "yes");
    A.opt(A.h, "cache-secs", "20");
    A.opt(A.h, "network-timeout", "10");
    A.opt(A.h, "user-agent", "FreedomRadio/0.2");
    A.opt(A.h, "audio-client-name", "freedom-radio");
    A.opt(A.h, "terminal", "no");
    /* 换台声与电台是排在一个队列里播的（见 au_tune）：打开预取，mpv 放调台声的
     * 同时就把下一条电台连上，本地台的连接时间藏进那一两百毫秒。 */
    A.opt(A.h, "prefetch-playlist", "yes");
    /* HLS 起播偏慢：同一个 .m3u8，国内台 0.2–0.5 s 出声，跨境 CDN 要 6.5–9.5 s，
     * 慢在拉第一段 .ts 分片，不在我们这边。对策是按协议分开等待上限（见 deadline_for）。 */
    if (A.init(A.h) != 0) {
        fr_logf("audio: mpv_initialize 失败");
        return -1;
    }
    au_set_volume(vol);
    au_tune_sel_load();                  /* 换台声档位（<data>/tune.txt，默认 1） */
    fr_logf("audio: libmpv 就绪（%s）", "system");
    return 0;
}

void au_shutdown(void)
{
    if (A.h && A.destroy)
        A.destroy(A.h);
    A.h = NULL;
    if (A.lib)
        dlclose(A.lib);
    A.lib = NULL;
}

static void reset_state(fr_au_state st)
{
    A.st = st;
    A.loaded = 0;
    A.time = 0;
    A.adv_pos = 0;           /* 卡死看门狗从这一刻重新算 */
    A.adv_ms = now_ms();
    A.cache_stall = 0;
    A.cache_ms = 0;
    A.tune = 0;
    A.tune_seen = 0;
    A.title[0] = 0;
    A.codec[0] = 0;
    A.kbps = 0;
    A.tech_at = 0;           /* 换台后第一轮就重读 */
    A.props_at = 0;          /* 切台后第一次 tick 立刻读，不等节流 */
}

/* 换台声：
 * 只有一个 mpv 实例、一个 ALSA 设备（`pcm.!default` 经 banana_eq 直连 hw:0，没有 dmix），
 * 做不了混音，只能顺序播：先放一记短促的调台声，再 loadfile 电台。
 * 素材是 deploy/sfx/station-switch.wav（gen_station_switch.py 生成：一记低频咚加一段
 * 拉长的嘶，静噪硬切收尾），部署到设备 <data>/sfx/。没有这个文件就退化成直接起播，不报错。
 * 音色约束：不能有正弦啸叫，也不能是带起伏的长扫频——真机换台是一记短沙被静噪一刀切断。 */
#define TUNE_SFX  "station-switch.wav"
#define TUNE_MS   600        /* 等换台声放完（素材 545 ms + 55 余量；EOF 先到就先交棒） */
#define TUNE_VOL  0.60       /* 换台声约 -4.5 dB；素材峰值 0.99 × 0.60 = 0.59，功放端不会削 */

static void set_mpv_volume(double v)
{
    if (A.h)
        A.set_prop(A.h, "volume", MPV_FORMAT_DOUBLE, &v);
}

/* 真正把电台交给 mpv：设定等待上限、记日志、下 loadfile。
 * 从「换台声还在播」这条兜底路径进来时（A.tune 仍为 1），loadfile 会顶掉换台声、
 * 换来一条 END_FILE(STOP)，那条不算电台事件 —— 用 ignore_end 吃掉。 */
static void start_stream(void)
{
    A.ignore_end = A.tune;
    A.tune = 0;
    A.reself = 1;                           /* 顶掉旧连接换来的 STOP 不算用户停播 */
    set_mpv_volume((double)A.vol);          /* 换台声期间压过音量，起播还原 */
    A.deadline_ms = now_ms() + deadline_for(A.url);
    A.wait_ms = deadline_for(A.url);
    if (!A.h || !A.url[0]) {
        /* 没有地址就别留在「连接中」：那里的 deadline 是上一次的旧值，
         * 下一帧立刻会判成超时，日志里就是一条不带 URL 的假「连接超时」。 */
        reset_state(FR_AU_FAILED);
        set_fail(FR_RSN_URL, "地址打不开");
        fr_logf("audio: 没有可用地址，起播中止");
        return;
    }
    /* 起播留痕：现场听到「这台没声」时，日志里要能对上是哪条 url、走到哪一步断的。
     * 截 120 字节够定位。 */
    fr_logf("audio: 请求 %.120s", A.url);
    const char *argv[] = { "loadfile", A.url, NULL };
    if (A.cmd(A.h, argv) != 0) {
        reset_state(FR_AU_FAILED);
        set_fail(FR_RSN_URL, "地址打不开");
        fr_logf("audio: loadfile 失败 %s", A.url);
    }
}

/* 同一台原地重发（首连超时、播放中断流两条路共用）。
 * 不走 au_play：那会重置「这一台等多久」的起点、清掉重试额度，等于让它偷偷多试一次。
 * why 只进日志。返回 1 = loadfile 已下发（状态已回到 CONNECTING），0 = 下发失败（状态未动）。
 * **必须在事件循环外面调**：在 END_FILE 处理里重入 mpv 会遇到「刚 loadfile 就收到
 * END_FILE(EOF)」的假结束。 */
static int reload_stream(const char *why)
{
    if (!A.h || !A.url[0])
        return 0;
    reset_state(FR_AU_CONNECTING);
    A.deadline_ms = now_ms() + retry_deadline_for(A.url);
    A.wait_ms = retry_deadline_for(A.url);
    A.reself = 1;
    const char *argv[] = { "loadfile", A.url, NULL };
    if (A.cmd(A.h, argv) != 0) {
        reset_state(FR_AU_CONNECTING);
        A.deadline_ms = 0;                  /* 让下一帧按超时收口，别卡在连接中 */
        fr_logf("audio: %s后重发失败 %.112s", why, A.url);
        return 0;
    }
    fr_logf("audio: %s，自动重发一次 %.112s", why, A.url);
    return 1;
}

void au_play(const char *url)   /* 不响换台声：开机自动播、暂停恢复、失败重试 */
{
    if (!A.h || !url || !*url)
        return;
    /* 源就是 A.url 本身时不能拷回自己：重叠的 snprintf 是未定义行为，
     * 会把缓冲清成空串，接着 start_stream 提前返回，
     * 状态停在「连接中」，表现为连不上之后再按 A 没有反应。 */
    if (url != A.url)
        snprintf(A.url, sizeof A.url, "%s", url);
    reset_state(FR_AU_CONNECTING);
    set_fail(FR_RSN_NONE, "");
    A.ignore_end = 0;
    A.reself = 0;
    A.retried = 0;
    A.stalled = 0;
    A.t0_ms = now_ms();
    start_stream();
}

/* 手动换台（列表按 A / L R 翻台）：mpv 队列里排 [调台声, 电台]，用 append-play 起播调台声，
 * 电台紧跟其后。这样两件事同时发生：
 *   · 调台声放完，电台音频直接接上——本地台基本无缝，不会出现「沙 → 静音 → 音乐」
 *     （那段死气是最容易被听成「不对味」的地方，比音色更关键）；
 *   · 队列播放让 mpv 一边放调台声一边就开始连电台（prefetch-playlist），
 *     把连接时间藏进这一两百毫秒里。 */
/* ---- 换台声开关（菜单「换台声」那行改，改完立即生效） ----
 * 0 = 关（不响，直接起播）；1 = 开（放 <data>/sfx/station-switch.wav）。
 * 口径同 theme.txt / lang.txt：这是「这台机器怎么配的」，落 <data>/tune.txt，
 * 不进 state.txt（那是播放状态）。 */
static int tune_sel = 1;

int au_tune_sel(void)
{
    return tune_sel;
}

/* 素材路径：<data>/sfx/station-switch.wav。
 * 返回 0 = 不响（关掉了，或素材不在）。 */
static int tune_path(char *out, size_t n)
{
    if (tune_sel <= 0)
        return 0;
    snprintf(out, n, "%s/sfx/%s", fr_data_dir(), TUNE_SFX);
    return access(out, R_OK) == 0;
}

void au_tune_sel_load(void)
{
    char path[256], buf[16] = { 0 };
    snprintf(path, sizeof path, "%s/tune.txt", fr_data_dir());
    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(buf, sizeof buf, f))
            tune_sel = atoi(buf);
        fclose(f);
    }
    if (tune_sel < 0 || tune_sel > 1)
        tune_sel = 1;                      /* 文件坏 / 超范围一律回默认（只有 0/1 两态） */
    fr_logf("tune: 换台声 %s", tune_sel ? "开" : "关");
}

void au_tune_sel_set(int sel)
{
    if (sel < 0) sel = 0;
    if (sel > 1) sel = 1;
    tune_sel = sel;
    char path[256];
    snprintf(path, sizeof path, "%s/tune.txt", fr_data_dir());
    FILE *f = fopen(path, "w");
    if (f) {
        fprintf(f, "%d\n", tune_sel);
        fclose(f);
    }
    fr_logf("tune: 换台声改为 %s", tune_sel ? "开" : "关");
}

void au_tune(const char *url)
{
    if (!A.h || !url || !*url)
        return;
    char path[256];
    snprintf(A.url, sizeof A.url, "%s", url);
    reset_state(FR_AU_CONNECTING);
    set_fail(FR_RSN_NONE, "");
    A.reself = 0;
    A.retried = 0;
    A.stalled = 0;
    A.t0_ms = now_ms();
    if (!tune_path(path, sizeof path)) {    /* 选「关」或没带素材：直接起播 */
        start_stream();
        return;
    }
    int64_t t = now_ms();
    A.deadline_ms = t + TUNE_MS + deadline_for(A.url);
    A.wait_ms = deadline_for(A.url);
    A.tune = 1;
    A.tune_seen = 0;
    A.tune_until = t + TUNE_MS;
    set_mpv_volume((double)A.vol * TUNE_VOL);
    fr_logf("audio: 换台声 | %.112s", A.url);

    const char *c_stop[] = { "stop", NULL };
    A.cmd(A.h, c_stop);                 /* 它的 END_FILE(STOP) 由 A.tune 分支吃掉 */
    const char *c_clr[] = { "playlist-clear", NULL };
    A.cmd(A.h, c_clr);
    const char *c_tune[] = { "loadfile", path, "append-play", NULL };
    if (A.cmd(A.h, c_tune) != 0) {
        A.tune = 0;
        start_stream();
        return;
    }
    const char *c_url[] = { "loadfile", A.url, "append", NULL };
    if (A.cmd(A.h, c_url) != 0)
        fr_logf("audio: 电台入队失败 %.120s", A.url);
}

void au_stop(void)
{
    if (!A.h)
        return;
    A.reself = 0;          /* 这次 STOP 是用户停播，必须正常落到 OFF（别被当自己顶掉） */
    const char *argv[] = { "stop", NULL };
    A.cmd(A.h, argv);
    /* 队列里还躺着电台时清掉，否则下次 resume/换台会从旧队列接着播 */
    const char *clr[] = { "playlist-clear", NULL };
    A.cmd(A.h, clr);
    A.tune = 0;
    A.tune_seen = 0;
    A.ignore_end = 0;
    set_mpv_volume((double)A.vol);
    reset_state(FR_AU_OFF);
}

/* 音量口径统一到 0..100（与系统音量脚本一致）。正常情况由系统混音负责衰减，
 * 这里保持 100 不做二次衰减；只有在系统音量读不到时才用它兜底。 */
void au_set_volume(int vol)
{
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    A.vol = vol;
    if (!A.h)
        return;
    double v = (double)vol;
    A.set_prop(A.h, "volume", MPV_FORMAT_DOUBLE, &v);
}

/* 节目名：先读流里的 ICY 元数据，拿不到才退回 media-title。
 * 不能只读 media-title：流没有元数据时 mpv 会拿文件名顶上（多是
 * index.m3u8 / stream / icecast.audio 这类），而 StreamTitle 到了之后是更新在
 * metadata 里，media-title 不一定跟着变。
 * 三个键名都试：ffmpeg 用 StreamTitle，个别实现写 icy-title / TITLE。
 * 「标题等于台名」（如 Univox 发 RADIO-UNIVOX）要到页面层才判掉——audio 层
 * 不知道当前是哪台。 */
static int read_stream_title(void)
{
    static const char *keys[] = { "metadata/by-key/StreamTitle",
                                  "metadata/by-key/icy-title",
                                  "metadata/by-key/TITLE" };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        char *s = A.get_str(A.h, keys[i]);
        if (!s)
            continue;
        int got = *s != 0;
        if (got)
            snprintf(A.title, sizeof A.title, "%s", s);
        A.mfree(s);
        if (got)
            return 1;
    }
    return 0;
}

/* 流内真实编码 / 码率（真机实测口径）：
 *   track-list/0/codec        → 解码器名 "aac" / "mp3"（AAC+ 在这里也报 aac）
 *   track-list/0/demux-bitrate → 直推流有且稳定（实测 48556），HLS 报 -10（不可用）
 *   audio-bitrate             → 单位 bit/s，HLS 也有，但是估算值、会飘
 * 起播后才有值，没起播就保持空——上屏的技术行因此只画分组路径，不编数字。
 * 单独按 1 s 节流：这三条查询比标题那几条贵，而且一段流里编码不会变。 */
static void read_stream_info(void)
{
    A.tech_at = now_ms();
    char *c = A.get_str(A.h, "track-list/0/codec");
    if (c) {
        snprintf(A.codec, sizeof A.codec, "%s", c);
        A.mfree(c);
    }

    /* 头 2 秒的估算值还没收敛（同一台 48k 的流，头一秒会读成 54k），
     * 等出声 2 s 再取，数字才落在真值附近。 */
    if (A.time < 2.0)
        return;

    int64_t demux = 0;
    if (A.get_prop(A.h, "track-list/0/demux-bitrate", MPV_FORMAT_INT64, &demux) == 0
        && demux > 0) {
        A.kbps = (int)((demux + 500) / 1000);      /* 稳定值，跟着走 */
        return;
    }
    /* HLS 没有 demux-bitrate，只剩估算值（同一段实测在 190–194 kbps 之间飘）：
     * 每秒刷新会让上屏数字一直跳，所以只取起播后第一次读到的值。 */
    if (A.kbps == 0) {
        double b = 0;
        if (A.get_prop(A.h, "audio-bitrate", MPV_FORMAT_DOUBLE, &b) == 0 && b > 0)
            A.kbps = (int)(b / 1000.0 + 0.5);
    }
}

static void read_props(void)
{
    double t = 0;
    if (A.get_prop(A.h, "time-pos", MPV_FORMAT_DOUBLE, &t) == 0 && t >= 0) {
        A.time = t;
        /* 播放位置真在往前走才算「还在出声音」——0.08 s 的余量滤掉属性精度抖动 */
        if (t > A.adv_pos + 0.08) {
            A.adv_pos = t;
            A.adv_ms = now_ms();
        }
    }

    /* mpv 自己知道「现在放不动、在等缓存」（CDN 挂住的直接信号）。
     * 只看 time-pos 的话，卡住处到 5 s 判死之间界面仍写着「播放中」，
     * 所以这一路要把状态词提前改成「缓冲中」。 */
    int flag = 0;
    if (A.get_prop(A.h, "paused-for-cache", MPV_FORMAT_FLAG, &flag) == 0) {
        if (flag && !A.cache_stall)
            A.cache_ms = now_ms();
        A.cache_stall = flag;
    }

    if (now_ms() - A.tech_at >= 1000)
        read_stream_info();

    if (read_stream_title())
        return;                       /* 拿到流内标题就不让文件名盖掉它 */

    char *title = A.get_str(A.h, "media-title");
    if (title) {
        snprintf(A.title, sizeof A.title, "%s", title);
        A.mfree(title);
    }
}

void au_tick(void)
{
    if (!A.h)
        return;

    for (int guard = 0; guard < 32; guard++) {
        mpv_event *ev = A.wait(A.h, 0);
        if (!ev || ev->event_id == MPV_EVENT_NONE)
            break;
        if (ev->event_id == MPV_EVENT_FILE_LOADED) {
            if (A.tune) {
                /* 换台声也会报 FILE_LOADED：第一次是它自己，第二次才是电台。
                 * 用「数第几条」分，不用计时猜——事件到达顺序是确定的。 */
                if (!A.tune_seen) {
                    A.tune_seen = 1;
                    continue;
                }
                A.tune = 0;
                set_mpv_volume((double)A.vol);
                fr_logf("audio: 换台声放完，接电台");
            }
            A.ignore_end = 0;
            A.loaded = 1;
            read_props();
            fr_logf("audio: 已起播 %s", A.title[0] ? A.title : "（无标题）");
        } else if (ev->event_id == MPV_EVENT_END_FILE) {
            mpv_event_end_file *ef = ev->data;
            if (!ef)
                continue;
            if (A.tune) {
                /* 换台声阶段：EOF = 放完了，电台在队列里自然接上，这里只把音量还原；
                 * STOP = 上一台/上一段被 stop 顶掉，什么都不做；ERROR = 换台声放不出来，
                 * 也什么都不做，电台照样在队列里。
                 * **不在这里 loadfile**：在事件回调里重入 mpv 会踩到「刚 loadfile 就收到
                 * END_FILE(EOF)」的假结束。 */
                if (ef->reason == MPV_END_FILE_REASON_EOF) {
                    A.tune = 0;
                    set_mpv_volume((double)A.vol);
                    fr_logf("audio: 换台声放完，接电台");
                }
                continue;
            }
            if (A.ignore_end) {
                /* 这条是换台声被顶掉时的收尾，不是电台事件 */
                A.ignore_end = 0;
                if (ef->reason != MPV_END_FILE_REASON_EOF && ef->reason != MPV_END_FILE_REASON_STOP)
                    fr_logf("audio: 换台声收尾异常 reason=%d", (int)ef->reason);
                continue;
            }
            if (ef->reason == MPV_END_FILE_REASON_ERROR) {
                /* 起播阶段报错要分两种：连不上/没内容（直播台失败绝大多数是这条）
                 * 与解不出来。混成一句「解码失败」会让人以为设备不支持这个格式。 */
                int mid = A.loaded || A.time > 0.05;
                int net = ef->error == -13 || ef->error == -16;   /* LOADING_FAILED / NOTHING_TO_PLAY */
                reset_state(FR_AU_FAILED);
                if (mid) {
                    set_fail(FR_RSN_STREAM_END, "流已断开");
                    fr_logf("audio: 播放中出错 err=%d %.120s", ef->error, A.url);
                } else if (net) {
                    set_fail(FR_RSN_URL, "地址打不开");
                    fr_logf("audio: 起播失败（连不上）err=%d %.120s", ef->error, A.url);
                } else {
                    set_fail(FR_RSN_DECODE, "解码失败");
                    fr_logf("audio: 起播失败（解不出）err=%d %.120s", ef->error, A.url);
                }
            } else if (ef->reason == MPV_END_FILE_REASON_EOF) {
                reset_state(FR_AU_FAILED);
                set_fail(FR_RSN_STREAM_END, "流已断开");
                fr_logf("audio: 流结束 %.120s", A.url);
            } else if (ef->reason == MPV_END_FILE_REASON_STOP) {
                if (A.reself) {
                    /* 我们自己下 loadfile 顶掉旧连接换来的收尾，不是用户停播：
                     * 不清状态，刚落下的那条连接还要接着连。 */
                    A.reself = 0;
                    continue;
                }
                if (A.st != FR_AU_OFF)
                    reset_state(FR_AU_OFF);
            }
        }
    }

    /* 换台声收口的兜底：正常情况下它的 EOF / 电台的 FILE_LOADED 已经把 A.tune 清掉了，
     * 走到这里说明 mpv 一声不响（换台声文件坏、事件丢了），宽限到 2 s 再收。
     * 别抢在事件前头把 A.tune 清掉——那样换台声的 EOF 会被当成「电台流断开」。 */
    if (A.tune && now_ms() >= A.tune_until + 2000) {
        A.tune = 0;
        A.ignore_end = 1;
        set_mpv_volume((double)A.vol);
        fr_logf("audio: 换台声超时收口");
    }

    if (!A.tune && (A.st == FR_AU_CONNECTING || A.st == FR_AU_PLAYING)) {
        /* 属性查询要进 mpv 的锁，每帧 4 次（time-pos + 三个标题键 + media-title）
         * 没必要；300 ms 对「连接中 Ns」和节目名刷新都够快。 */
        int64_t now = now_ms();
        if (now - A.props_at >= 300) {
            A.props_at = now;
            read_props();
            now = now_ms();             /* read_props 里刚推进过 adv_ms，别拿旧时间比 */
        }

        if (A.time > 0.05) {
            A.st = FR_AU_PLAYING;
        } else if (A.st == FR_AU_CONNECTING && now > A.deadline_ms) {
            /* 首连超时先自动重发一次，再算失败（真机实测口径）：
             * 换台几十次里有几次首连超时，但同一个地址重试就起播——这是 CDN 首连慢，
             * 不是死链。让用户自己去按 Y 重试纯属多余，还会被读成「这台不能听」。
             * 每条路只自动试一次；重发的上限比首连短一档（见 retry_deadline_for）。 */
            if (A.stalled) {
                /* 这一台本来是放着的，是「播放中断 → 自动重连」之后没再起来：
                 * 结论就是断了，别再拿「连接超时」糊过去，也别再多试一次。 */
                const char *argv[] = { "stop", NULL };
                A.cmd(A.h, argv);
                reset_state(FR_AU_FAILED);
                set_fail(FR_RSN_STREAM_END, "流已断开");
                fr_logf("audio: 断流重连失败 %.112s", A.url);
            } else if (!A.retried && reload_stream("首连超时")) {
                A.retried = 1;
            } else {
                const char *argv[] = { "stop", NULL };
                A.cmd(A.h, argv);
                reset_state(FR_AU_FAILED);
                set_fail(FR_RSN_TIMEOUT, "连接超时");
                fr_logf("audio: 连接超时（共等 %.1f s，已重发过）%.112s",
                        (double)(now_ms() - A.t0_ms) / 1000.0, A.url);
            }
        }

        /* 播放中卡死（见 STALL_MS 的注释）：这里必须落状态，否则就是「不响了还提示播放」。
         * 先自动重连一次——CDN 换了节点往往能接着放，用户不用管；
         * 这一台已经救过一次，就老实报断流，把选择权交回用户（Y 重试 / 换台）。 */
        if (A.st == FR_AU_PLAYING && now - A.adv_ms > STALL_MS) {
            if (!A.stalled && reload_stream("播放中断")) {
                A.stalled = 1;
            } else {
                const char *argv[] = { "stop", NULL };
                A.cmd(A.h, argv);
                fr_logf("audio: 播放中断（%.1f s 没往前走，已救过）%.112s",
                        (double)(now - A.adv_ms) / 1000.0, A.url);
                reset_state(FR_AU_FAILED);
                set_fail(FR_RSN_STREAM_END, "流已断开");
            }
        }
    }
}

fr_au_state au_state(void) { return A.st; }
double au_time(void)       { return A.time; }
const char *au_title(void) { return A.title; }
const char *au_reason(void){ return A.reason; }
int au_reason_kind(void){ return (int)A.rsn; }
/* 只在「真在播、且卡住超过 0.8 s」时算缓冲：暂停和连接中各有自己的词，别混。
 * 0.8 s 是滤抖动的：直播流正常换分片也会有零点几秒的 paused-for-cache，
 * 每次都改口会让状态词一闪一闪，反而更吵。 */
int au_buffering(void)
{
    return A.st == FR_AU_PLAYING && A.cache_stall && now_ms() - A.cache_ms >= 800;
}

/* 流内编码名（没读到返回空串）与码率（kbps，0 = 未知）。
 * 台单不写编码/码率，上屏的技术行只认这两个值：读不到就只画分组路径。 */
const char *au_codec_name(void) { return A.codec; }
int   au_stream_kbps(void)      { return A.kbps; }

/* 连接中已经等了多久（秒）。界面拿它做「… 连接中 3s」，慢台（跨境 HLS 常 6–9 s）
 * 才看得出还在动、不是死了。起点是这一台**开始等**的时刻，不是本次 deadline ——
 * 首连超时自动重发时秒数接着往上走（3→4→5…），不会突然跳回 0 让人以为卡住重来。 */
int au_wait_sec(void)
{
    if (A.st != FR_AU_CONNECTING || A.t0_ms <= 0)
        return 0;
    int64_t d = now_ms() - A.t0_ms;
    if (d < 0)
        d = 0;
    return (int)(d / 1000);
}
