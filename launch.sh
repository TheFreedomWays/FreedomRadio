#!/bin/sh
# Freedom Radio 启动器：由 /usr/libexec/banana/run-store-app 在"菜单已让出显示/输入/声卡"之后执行。
# 与 qmunana / manganana / bilinana 同一套约定：
#   1) 有些固件把面板停到低功耗态，用 /run/banana/panel-off 记下背光路径，启动时恢复；
#   2) app 的私人数据只写自己的 data/，不碰只读根；
#   3) 退出必须回菜单，由 run-store-app 收尾。
set -u
SELF_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$SELF_DIR" || exit 1

BL=$(cat /run/banana/panel-off 2>/dev/null)
if [ -n "${BL:-}" ] && [ -w "$BL/bl_power" ]; then
    echo 0 > "$BL/bl_power" 2>/dev/null
    rm -f /run/banana/panel-off
fi

export FREEDOM_RADIO_HOME="$SELF_DIR"
mkdir -p "$SELF_DIR/data/stations"

# 播放器：运行时 dlopen 邻 App 自带的 libmpv（本 app 不打包解码器）。
# libmpv 的依赖（libav*、libass、libplacebo、librockchip_mpp）散在同级 lib/mpv、
# lib/ass、lib/stubs 三个目录里，必须用 LD_LIBRARY_PATH 指到，否则
# dlopen 会以 "libass.so.9: cannot open shared object file" 失败。
# 0.8.3 起媒体 App 落在可写分区 /data/store/apps/；旧固件在只读根
# /usr/share/banana/media/，两套位置都探测，新位置优先。
MPVROOT=""
for d in /data/store/apps/bilinana /data/store/apps/qmunana \
         /usr/share/banana/media/bilinana /usr/share/banana/media/qmunana; do
    if [ -f "$d/lib/mpv/libmpv.so.2" ]; then
        MPVROOT="$d"
        break
    fi
done
if [ -n "$MPVROOT" ]; then
    export LD_LIBRARY_PATH="$MPVROOT/lib/mpv:$MPVROOT/lib/ass:$MPVROOT/lib/stubs:${LD_LIBRARY_PATH:-}"
else
    echo "launch: 没找到 libmpv（将只能显示界面，不能出声）"
fi

# 日志走 app 自己的目录；run-store-app 已经把 stdout 交给我们
exec "$SELF_DIR/bin/freedom-radio" >> "$SELF_DIR/freedom-radio.log" 2>&1
