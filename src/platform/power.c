#define _GNU_SOURCE
#include "power.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#include "paths.h"

/* 跑一个命令，最多等 ms 毫秒。返回值：
 *    0 = 正常退出且退出码 0
 *   -1 = fork 失败 / 退出码非 0
 *    1 = 超时没退（关机命令常常把活交给 init 后自己还挂着，这时不能算失败）
 * 为什么带参数：shutdown 必须 `-h now`，而 poweroff 不带参数。 */
static int try_exec(const char *path, char *const argv[], int ms)
{
    pid_t p = fork();
    if (p < 0)
        return -1;
    if (p == 0) {
        execv(path, argv);
        _exit(127);
    }
    for (int i = 0; i < ms / 100; i++) {
        int st = 0;
        pid_t r = waitpid(p, &st, WNOHANG);
        if (r == p)
            return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -1;
        usleep(100000);
    }
    return 1;
}

int fr_power_off(void)
{
    fr_logf("power: 软关机开始（sync ×2）");
    sync();
    sync();

    /* ① 首选**系统自己的有序关机入口**：`shutdown -h now`。
     *    它让 init 走完整关机序列——先发 SIGTERM 停 bananad 和各个 app（我们也在这时候被收掉）、
     *    再 sync、umount `/data`（exFAT，脏盘的代价就是下次开机丢收藏 / 花索引），最后才停机。
     *    这就是「系统的软关机」。
     * ② `poweroff` 只是让 init 直接跳到停机那一步，顺序比 shutdown 粗，所以降为兜底。
     * ③ 任何情况都不做 `reboot(RB_POWER_OFF)` 裸 syscall：那是未 umount 的硬掉电。 */
    static const char *sh[] = { "/sbin/shutdown", "/bin/shutdown",
                                "/usr/sbin/shutdown", "/usr/bin/shutdown" };
    for (unsigned i = 0; i < sizeof sh / sizeof sh[0]; i++) {
        if (access(sh[i], X_OK) != 0)
            continue;
        char *av[] = { (char *)sh[i], (char *)"-h", (char *)"now", NULL };
        fr_logf("power: 调 %s -h now（系统关机序列）", sh[i]);
        int rc = try_exec(sh[i], av, 8000);
        if (rc == 0 || rc == 1) {
            if (rc == 1)
                fr_logf("power: %s 8 s 未返回，认为关机已交给 init", sh[i]);
            return 0;
        }
        fr_logf("power: %s 没成，退到 poweroff", sh[i]);
    }

    static const char *cands[] = {
        "/sbin/poweroff", "/bin/poweroff",
        "/usr/sbin/poweroff", "/usr/bin/poweroff",
    };
    for (unsigned i = 0; i < sizeof cands / sizeof cands[0]; i++) {
        if (access(cands[i], X_OK) != 0)
            continue;
        fr_logf("power: 调 %s", cands[i]);
        char *av[] = { (char *)cands[i], NULL };
        int rc = try_exec(cands[i], av, 8000);
        if (rc == 0 || rc == 1) {
            if (rc == 1)
                fr_logf("power: %s 8 s 未返回，认为关机已交给 init", cands[i]);
            return 0;
        }
        fr_logf("power: %s 没成（或没返回 0）", cands[i]);
    }

    fr_logf("power: 找不到可用的关机入口（shutdown / poweroff 全失败），软关机失败");
    return -1;
}
