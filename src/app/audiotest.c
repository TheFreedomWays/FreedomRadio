#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "app.h"
#include "data/audio.h"
#include "data/usercat.h"
#include "platform/paths.h"

/* ---------- 无界面拉流测试 ----------
 *
 * 三个入口，都用 data/audio.c 的真实播放路径（不开 DRM、不出画面、mpv 静音）：
 *   --audiotest [N] [秒]        从库里随机抽 N 台连播
 *   --audiotest-url <url> [秒]  单台复核，打状态机快照
 *   --audiotest-list <文件> [秒] 按清单逐条测（用来按 codec 分类批量验"HLS/AAC+ 到底能不能播"）
 *
 * 判据（写死，避免"看着还行"）：
 *   · 起播     = time-pos 涨过 0.05 s；
 *   · 换台干净 = 单 mpv 实例下换台是 loadfile 替换，结构上不会叠音；所以这里只看
 *                "新流第一次读到的 time-pos 是否还很小（< 2 s）"。落在 2–600 s 之间
 *                标 `OK*` 表示疑似接上了上一条的进度；≥600 s 标 `OK?` 是流自己报的
 *                时长离谱（实测 FLAC 流报 1586254 s），不是叠音——UI 不读 au_time()，
 *                这类台在界面上没有异常表现；
 *   · 不卡死   = 每台在窗口内必然收敛到 PLAYING 或 FAILED，不会停在 CONNECTING。
 *
 * 静音跑：mpv 内部 volume 置 0。拉流、解码、ao 打开全走真路径，只是不出声。
 *
 * 注意：从命令通道直接跑本程序时**必须**先 export LD_LIBRARY_PATH（照 launch.sh 的
 * lib/mpv:lib/ass:lib/stubs 三段），否则 dlopen libmpv 会以 libass.so.9 缺失失败。 */

static int64_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* 固定种子的伪随机：同一个库跑两次抽到同一批台，
 * 否则"上次那台是好的"永远对不上（源会变，随机抽等于每次换题）。 */
static unsigned RS = 20261223u;
static unsigned rnd(unsigned n)
{
    RS = RS * 1103515245u + 12345u;
    return (RS >> 8) % n;
}

/* 测一台：下发 → 盯 time-pos → 收尾。三种入口共用，口径才不会跑偏。 */
typedef struct {
    int64_t firstms;    /* 第一次 time-pos > 0.05 的时刻，-1 = 窗口内没起播 */
    double tfirst;      /* 第一次读到的 time-pos 值（> 2 s 说明接上了旧流） */
    double maxt;
    fr_au_state fin;
    char why[64];
} one_res;

static one_res probe_one(const char *url, int secs)
{
    one_res r;
    memset(&r, 0, sizeof r);
    r.firstms = -1;

    /* FR_AU_TUNE=1 走手动换台那条（先调台声再起播），用来验换台声与交棒时序；
     * 平时不设，测速照旧走 au_play。 */
    const char *tn = getenv("FR_AU_TUNE");
    if (tn && atoi(tn) > 0)
        au_tune(url);
    else
        au_play(url);
    int64_t t0 = now_ms();
    while (now_ms() - t0 < (int64_t)secs * 1000) {
        au_tick();
        double t = au_time();
        if (t > 0.05 && r.firstms < 0) {
            r.firstms = now_ms() - t0;
            r.tfirst = t;
        }
        if (t > r.maxt)
            r.maxt = t;
        r.fin = au_state();
        if (r.fin == FR_AU_FAILED)
            break;
        usleep(50 * 1000);
    }
    r.fin = au_state();
    snprintf(r.why, sizeof r.why, "%s", au_reason());
    au_stop();
    au_tick();                 /* 吃掉 STOP 事件，别留给下一条 */
    return r;
}

/* 一台的判定与分类，三种入口共用 */
enum { RES_OK, RES_CARRY, RES_PENDING, RES_TIMEOUT, RES_DECODE, RES_EOF, RES_OTHER };

static int classify(const one_res *r, const char **label)
{
    if (r->fin == FR_AU_PLAYING || r->maxt > 0.5) {
        if (r->tfirst > 2.0 && r->tfirst < 600.0) { *label = "OK*"; return RES_CARRY; } /* 疑似接上一条的进度 */
        if (r->tfirst >= 600.0) { *label = "OK?"; return RES_OK; }  /* 流自己报的时长离谱，不是叠音 */
        *label = "OK";
        return RES_OK;
    }
    if (r->fin == FR_AU_CONNECTING) { *label = "PEND"; return RES_PENDING; }  /* 窗内既未起播也未判死 */
    if (strstr(r->why, "超时")) { *label = "FAIL"; return RES_TIMEOUT; }
    if (strstr(r->why, "解码")) { *label = "FAIL"; return RES_DECODE; }
    if (strstr(r->why, "断开")) { *label = "FAIL"; return RES_EOF; }
    *label = "FAIL";
    return RES_OTHER;
}

int fr_audiotest(int n, int secs)
{
    fr_log_open();
    const char *dir = fr_data_dir();
    char path[512], logp[512];
    snprintf(path, sizeof path, "%s/stations", dir);
    /* 日志名带参数：要跑多轮（20 台粗筛 / 200 台压）时互不覆盖，事后能直接对 */
    snprintf(logp, sizeof logp, "%s/audiotest-%dx%d.log", dir, n, secs);

    fr_usercat u;
    if (uc_load(path, &u) != 0) {
        printf("audiotest: %s 下读不到电台表\n", path);
        return 1;
    }

    FILE *L = fopen(logp, "w");
    if (!L) {
        printf("audiotest: 写不开 %s\n", logp);
        uc_free(&u);
        return 1;
    }
    printf("audiotest: %d 台 × %d s → %s\n", n, secs, logp);
    fprintf(L, "# audiotest  台数=%d  每台=%ds  库内=%d 台\n", n, secs, u.nitem);
    fflush(L);

    if (n > u.nitem)
        n = u.nitem;
    if (n <= 0)
        n = 1;
    int *pick = (int *)malloc(sizeof(int) * (size_t)n);
    unsigned char *used = (unsigned char *)calloc((size_t)u.nitem, 1);
    int got = 0;
    for (int guard = 0; got < n && guard < n * 400; guard++) {
        int i = (int)rnd((unsigned)u.nitem);
        if (used[i])
            continue;
        used[i] = 1;
        pick[got++] = i;
    }
    free(used);

    if (au_init(0) != 0) {           /* 0 = 静音，真拉流不出声 */
        fprintf(L, "# au_init 失败（libmpv 没起来），测不了\n");
        fclose(L);
        free(pick);
        uc_free(&u);
        return 1;
    }

    int cnt[7] = { 0 };
    for (int k = 0; k < got; k++) {
        const fr_uc_item *it = uc_item(&u, pick[k]);
        if (!it)
            continue;
        char grp[256];
        grp[0] = 0;
        uc_path_of(&u, pick[k], grp, sizeof grp);

        one_res r = probe_one(it->url, secs);
        const char *lb = "?";
        int c = classify(&r, &lb);
        cnt[c]++;

        if (c == RES_OK || c == RES_CARRY) {
            fprintf(L, "[%2d] %-4s 起播 %5lldms  已播 %4.1fs%s\n", k + 1, lb,
                    (long long)r.firstms, r.maxt,
                    c == RES_CARRY ? "  !时间轴接续" : "");
        } else {
            fprintf(L, "[%2d] %-4s %s\n", k + 1, lb, r.why[0] ? r.why : "（窗内未起播）");
        }
        fprintf(L, "     组 %s  |  %s\n", grp[0] ? grp : "(根层)", it->name);
        fprintf(L, "     %s\n", it->url);
        fflush(L);
    }

    fprintf(L, "\n# 汇总 %d 台：起播 %d（其中时间轴接续 %d）／未起播(窗内) %d"
               "／判死 %d（超时 %d、解码 %d、流断开 %d、其它 %d）\n",
            got, cnt[RES_OK] + cnt[RES_CARRY], cnt[RES_CARRY], cnt[RES_PENDING],
            cnt[RES_TIMEOUT] + cnt[RES_DECODE] + cnt[RES_EOF] + cnt[RES_OTHER],
            cnt[RES_TIMEOUT], cnt[RES_DECODE], cnt[RES_EOF], cnt[RES_OTHER]);
    fflush(L);
    printf("audiotest: 起播 %d / 未起播 %d / 判死 %d（共 %d 台）\n",
           cnt[RES_OK] + cnt[RES_CARRY], cnt[RES_PENDING],
           cnt[RES_TIMEOUT] + cnt[RES_DECODE] + cnt[RES_EOF] + cnt[RES_OTHER], got);

    fclose(L);
    au_shutdown();
    free(pick);
    uc_free(&u);
    return 0;
}

/* ---------- 单台复核 ---------- */

int fr_audiotest_url(const char *url, int secs)
{
    fr_log_open();
    printf("audiotest-url: %s（%d s）\n", url, secs);
    if (au_init(0) != 0) {
        printf("au_init 失败（libmpv 没起来）\n");
        return 1;
    }
    const char *tn = getenv("FR_AU_TUNE");
    if (tn && atoi(tn) > 0)
        au_tune(url);
    else
        au_play(url);
    int64_t t0 = now_ms();
    int64_t first = -1;
    double maxt = 0;
    while (now_ms() - t0 < (int64_t)secs * 1000) {
        au_tick();
        double t = au_time();
        if (t > 0.05 && first < 0)
            first = now_ms() - t0;
        if (t > maxt)
            maxt = t;
        printf("  %5lldms state=%d time=%.2f cache=%d reason=%s\n", (long long)(now_ms() - t0),
               (int)au_state(), t, au_buffering(), au_reason());
        fflush(stdout);
        if (au_state() == FR_AU_FAILED)
            break;
        usleep(500 * 1000);
    }
    printf("结果: %s（起播 %lldms，已播 %.1fs）流内 %s / %d kbps\n",
           maxt > 0.5 ? "起播成功"
                      : (au_state() == FR_AU_FAILED ? "失败" : "观察窗内未起播"),
           (long long)(first < 0 ? -1 : first), maxt,
           au_codec_name()[0] ? au_codec_name() : "（读不到）", au_stream_kbps());
    au_stop();
    au_tick();
    au_shutdown();
    return 0;
}

/* ---------- 按清单批量测 ----------
 * 每行一个 url（`#` 开头与空行跳过）。用途：按 codec 分类抽样，
 * 直接回答「HLS / AAC+ 这类"有格式"的源到底能不能播」，而不是靠感觉。 */
int fr_audiotest_list(const char *file, int secs)
{
    fr_log_open();
    FILE *f = fopen(file, "r");
    if (!f) {
        printf("audiotest-list: 读不开 %s\n", file);
        return 1;
    }
    char logp[512];
    snprintf(logp, sizeof logp, "%s/audiotest-list-%ds.log", fr_data_dir(), secs);
    FILE *L = fopen(logp, "w");
    if (!L) {
        printf("audiotest-list: 写不开 %s\n", logp);
        fclose(f);
        return 1;
    }
    printf("audiotest-list: %s × %d s → %s\n", file, secs, logp);
    fprintf(L, "# audiotest-list  清单=%s  每台=%ds  起播上限=%lld ms\n", file, secs,
            (long long)au_connect_ms());
    fflush(L);

    if (au_init(0) != 0) {
        fprintf(L, "# au_init 失败，测不了\n");
        fclose(L);
        fclose(f);
        return 1;
    }

    char line[2048];
    int k = 0, cnt[7] = { 0 };
    while (fgets(line, sizeof line, f)) {
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r'))
            line[--len] = 0;
        if (!len || line[0] == '#')
            continue;
        k++;
        one_res r = probe_one(line, secs);
        const char *lb = "?";
        int c = classify(&r, &lb);
        cnt[c]++;
        if (c == RES_OK || c == RES_CARRY)
            fprintf(L, "[%2d] %-4s 起播 %5lldms  已播 %4.1fs  %s\n", k, lb,
                    (long long)r.firstms, r.maxt, line);
        else
            fprintf(L, "[%2d] %-4s %-12s %s\n", k, lb,
                    r.why[0] ? r.why : "窗内未起播", line);
        fflush(L);
    }
    fprintf(L, "\n# 汇总 %d 条：起播 %d（接续 %d）／未起播(窗内) %d／判死 %d"
               "（超时 %d、解码 %d、流断开 %d、其它 %d）\n",
            k, cnt[RES_OK] + cnt[RES_CARRY], cnt[RES_CARRY], cnt[RES_PENDING],
            cnt[RES_TIMEOUT] + cnt[RES_DECODE] + cnt[RES_EOF] + cnt[RES_OTHER],
            cnt[RES_TIMEOUT], cnt[RES_DECODE], cnt[RES_EOF], cnt[RES_OTHER]);
    fflush(L);
    printf("audiotest-list: 起播 %d / 未起播 %d / 判死 %d（共 %d 条）\n",
           cnt[RES_OK] + cnt[RES_CARRY], cnt[RES_PENDING],
           cnt[RES_TIMEOUT] + cnt[RES_DECODE] + cnt[RES_EOF] + cnt[RES_OTHER], k);

    fclose(L);
    fclose(f);
    au_shutdown();
    return 0;
}
