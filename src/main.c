/* Freedom Radio —— RG DS 版入口。
 *
 * 真正的活在各层里：
 *   app/      页面、交互、主循环（app.c / pages.c / actions.c / rows.c）
 *   ui/       位图、字体、主题
 *   data/     stations 电台表、收藏、最近、播放（libmpv）
 *   platform/ DRM 双屏、evdev 按键、背光、指示灯、路径与日志
 * 这里只留入口，方便定位「程序从哪起来」。
 *
 * 不开界面也能验（见 app/selftest.c）：
 *   freedom-radio --selftest [play]   数据 + 收藏 + 出声
 *   freedom-radio --shot <dir>        两块屏渲成 PPM
 *   freedom-radio --keys [秒]          把每个输入设备的键码与实时按键打出来
 *   freedom-radio --stations          只看电台表：扫 data/stations 下的 *.json 打树
 *   freedom-radio --audiotest [N] [秒] 静音连播 N 台，拉流状态逐台记进 audiotest.log */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app/app.h"

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--shot"))
        return fr_shot(argv[2]);
    if (argc > 2 && !strcmp(argv[1], "--bootshot"))
        return fr_bootshot(argv[2]);
    if (argc > 2 && !strcmp(argv[1], "--film"))
        return fr_film(argv[2]);
    if (argc > 1 && !strcmp(argv[1], "--keys"))
        return fr_keys_dump(argc > 2 ? atoi(argv[2]) : 20);
    if (argc > 1 && !strcmp(argv[1], "--selftest"))
        return fr_selftest(argc > 2 && !strcmp(argv[2], "play"));
    if (argc > 1 && !strcmp(argv[1], "--stations"))
        return fr_stations_dump();
    if (argc > 1 && !strcmp(argv[1], "--audiotest"))
        return fr_audiotest(argc > 2 ? atoi(argv[2]) : 20, argc > 3 ? atoi(argv[3]) : 10);
    if (argc > 2 && !strcmp(argv[1], "--audiotest-url"))
        return fr_audiotest_url(argv[2], argc > 3 ? atoi(argv[3]) : 12);
    if (argc > 2 && !strcmp(argv[1], "--audiotest-list"))
        return fr_audiotest_list(argv[2], argc > 3 ? atoi(argv[3]) : 12);
    return fr_app_run();
}