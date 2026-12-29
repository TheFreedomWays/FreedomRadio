# Freedom Radio

A web radio for **BananaOS** on the Anbernic RG DS and RG DS Plus. Two panels: the station list on the
bottom one, what is playing on the top one. Every size is worked out from the panel's real resolution at
start-up, so one build fills the 640×480 of the RG DS and the 1024×768 of the Plus. Made by louie.

| Top screen | Bottom screen | Settings |
|---|---|---|
| ![playing](store/apps/freedom-radio/screen-play.png) | ![stations](store/apps/freedom-radio/screen-list.png) | ![settings](store/apps/freedom-radio/screen-menu.png) |
| ![playing, English](store/apps/freedom-radio/screen-play-en.png) | ![stations, English](store/apps/freedom-radio/screen-list-en.png) | ![settings, English](store/apps/freedom-radio/screen-menu-en.png) |

The interface switches between 中文 and English in Settings; the station names come from the list itself.

Four palettes ship with it — Tundra, Night, Deep Sea, Graphite — and every page follows the one picked in
Settings. The same top screen in all four:

![four palettes, English](assets/themes-en.png)

## What it is

- **The list is a phone book.** Continents, countries and provinces, up to five levels deep. Inside a group
  numbers come first, then Latin names, then Chinese.
- **The top screen tells you what is on.** The station, the group's path, the song title the stream itself
  carries, the codec and bitrate read from the stream, and a 20-step volume scale. Nothing is invented: when
  the stream has no title, the line shows a dash.
- **It says so when a stream dies.** A stream that stalls turns into "buffering" within a second, and the
  watchdog reconnects once by itself; a second stall becomes "disconnected". The list stays usable all along.
- **Favourites and Recently played** sit beside the stations.
- **A tick between stations**, the sound of a dial, plays before the new stream and can be switched off.
- **The settings stay on the card** and survive updates.

## What it needs

BananaOS 0.8.1 or newer, on either handheld. The app links libc, libdl and libm and nothing else: freetype
and libmpv are opened at run time, and both come with the system, as does the font it draws with. Nothing
to install beside the folder itself.

## Install

### From the App Store

The entry for `freedom-radio` sits in BananaOS's own catalogue — `store/catalog.json` in the BananaLinux
repository, where it is proposed as a pull request rather than kept here. Once it is in, open the Store,
find **Freedom Radio**, install; its tile appears on the home row.

### By hand

Copy the release's `FreedomRadio` folder to `/data/store/apps/freedom-radio` on the card, and its
`FreedomRadio.sh` tile to `/data/store/tiles`. Restart the menu once.

## Keys

| Key | What it does |
|---|---|
| D-pad / either stick | move in the list, change a setting |
| A | play the highlighted station (a group row: go in) |
| B | back |
| X | turn both panels off; any key wakes them, the audio keeps playing |
| Y | pause / resume; a station that failed: try it again |
| L / R | previous / next station |
| START | settings |
| long SELECT | add the station to Favourites / take it out |
| long A on **Exit to menu** | leave to the menu |
| long HOME | leave to the menu |

Long presses are all 600 ms.

## Settings

Timer (exit to the menu, up to 120 minutes) · Timer (power off, 5 s countdown, hold B to cancel) ·
Screen off after · Volume · Theme · Language (中文 / English) · Tick between stations · Exit to menu.
Left/right changes a value and A confirms; B closes.

## Stations

`data/stations/*.json` is the only data source: an array of `{"name", "url", "group"}`. `group` is an array
of the levels, `name` and `url` are required, nothing else is read — the codec and bitrate come from the
stream. The order in the file is the order on screen. Up to five levels (a deeper one is joined into the
fifth with `·`), 64 files, 60000 stations, 4096 groups, a group name of 48 bytes, a station name of 256 and a
URL of 8192. To try your own list, drop a `.json` in `data/stations` and reopen the app. A list you put there
is replaced when a new version is installed, so keep your own copy elsewhere if you want it to survive an update.

The release ships 570 addresses in seven files; every one of them traces to a broadcaster (see NOTICE.md).
A list of 40000 stations reads in about 190 ms on the handheld, which is the size the limits above are
aimed at.

```json
{
  "stations": [
    { "name": "CNR-1 中国之声", "url": "https://ngcdn001.cnr.cn/live/zgzs/index.m3u8", "group": ["中国", "国家台"] },
    { "name": "BBC World Service", "url": "https://stream.live.vc.bbcmedia.co.uk/bbc_world_service", "group": ["欧洲", "英国"] }
  ]
}
```

## What is in the repository

| Path | What it is |
|---|---|
| `src/` | the C source: `platform/`, `data/`, `ui/`, `app/` |
| `data/stations/example.json` | a list to start from; your own lists live on the card |
| `data/sfx/station-switch.wav` | the tick between stations |
| `assets/icon-256.png` | the 256 px menu icon |
| `deploy/` | the menu tile script, its tile icon and the `gamelist.xml` snippet |
| `build/`, `tools/` | the two build steps (`build.sh`, `build.ps1`) and the host-side tests |
| `store/` | the screenshots the Store entry points at |

## Build

Two steps, nothing else needed — zig from `pip install ziglang`, and freetype headers (2.14.3, the series the
device ships). No aarch64 library of either freetype or mpv is required.

```sh
tools/fetch-deps.sh     # freetype headers only, nothing is compiled
build/build.sh          # -> build/out/freedom-radio
```

Links only libc, libdl and libm; libfreetype and libmpv are `dlopen`ed on the device at run time.
`tools/fetch-deps.ps1` and `build/build.ps1` are the same two steps on Windows, and
`build/build.sh 2.41` takes a glibc version other than 2.41.

The host-side tests build with the system compiler, no cross toolchain involved:

```sh
cc -std=c11 -O2 -Isrc -o store-test src/data/store.c src/data/json.c tools/test-store.c && ./store-test
```

`tools/ci-test.sh` runs exactly that, so a CI can call the script instead of repeating the command.

Building the `v1.0.0` tag with those two steps gives the 137,744-byte binary that ships in the release,
byte for byte; the release copy only has its debug sections dropped, the code itself is untouched.

## When a station does not play

The list holds addresses only, so a station that never sounds is usually the address itself: any of them
can go away without notice. Every start, disconnect and reconnect goes into `data/freedom-radio.log` in
the app's folder, with the address and the reason, so a report can quote a line instead of describing a
symptom.

## Licence and station data

The code is MIT (see [LICENSE](LICENSE)). The streams belong to the broadcasters: the app stores URLs only,
plays them directly and keeps nothing. Where the addresses come from, what is deliberately left out
(aggregator apps' private streams) and how to have an entry removed: [NOTICE.md](NOTICE.md). Any station can
go away at any time, the list being only addresses.

---

# Freedom Radio（中文）

运行在 Anbernic RG DS / RG DS Plus 上的 **BananaOS** 网络收音机，两块屏分工：下屏是电台列表，上屏是正在播什么。
所有尺寸都在启动时按屏幕的真实分辨率算，同一份二进制在 RG DS 的 640×480 和 Plus 的 1024×768 上都是满的。作者 louie。

界面语言在设置里切换（中文 / English），上面两行截图就是同一台机器的一中一英；台名本身来自台单，不随语言变。

随包四套配色——苔原、夜视、深海、石墨；设置里选哪套，整屏都跟着走。同一块上屏，四种配色：

![四套配色](assets/themes-zh.png)

## 是什么

- **列表就是一本电话簿。** 大洲、国家、省，最多五级；组内先数字、再拉丁字母、最后中文。
- **上屏告诉你现在在放什么。** 台名、分组路径、流里自带的曲目名、从流里读出的编码与码率，以及 20 格的音量刻度。
  读不到就画一道横线，不编数字。
- **断流会当场改口。** 卡住一秒内变成「缓冲中」，看门狗自己重连一次；再断就是「已断开」。这期间列表一直能用、能换台。
- **收藏与最近播放** 与电台并列在 tab 里。
- **换台有一声「调台」的咔嗒**，排在新流前面播，设置里可以关掉。
- **设置存在卡上**，升级不丢。

## 需要什么

BananaOS 0.8.1 或更新，两台机器都行。只链 libc、libdl、libm，freetype 与 libmpv 都是运行时打开的，
系统自带，画字用的字体也是。除了这个文件夹本身，没有别的要装。

## 安装

### 从商店装

条目在 BananaOS 自己的目录里——BananaLinux 仓库的 `store/catalog.json`，以 pull request 提交，不放在本仓库。
合并之后打开商店找到 **Freedom Radio** 装上，图标会出现在菜单里。

### 手动装

把 Release 里的 `FreedomRadio` 文件夹拷到卡上的 `/data/store/apps/freedom-radio`，再把 `FreedomRadio.sh`
拷到 `/data/store/tiles`，重启一次菜单。

## 按键

| 按键 | 作用 |
|---|---|
| 十字键 / 左右摇杆 | 列表里移动、改设置 |
| A | 播放选中的台（停在组行上是进入该组） |
| B | 返回 |
| X | 两块屏息屏；任意键唤醒，声音不停 |
| Y | 暂停 / 继续；起播失败的台：重试 |
| L / R | 上一台 / 下一台 |
| START | 设置 |
| 长按 SELECT | 收藏当前台 / 取消收藏 |
| 在「退出回菜单」上长按 A | 回主菜单 |
| 长按 HOME | 回主菜单 |

长按一律 600 ms。

## 设置

定时退出（到点回菜单，最长 120 分钟） · 定时关机（5 秒倒计时，长按 B 取消） · 无操作息屏 · 音量 · 主题 ·
语言（中文 / English） · 换台声 · 退出回菜单。左右改值、A 确认、B 关闭。

## 台单

`data/stations/*.json` 是唯一数据源：一个 `{"name", "url", "group"}` 数组。`group` 是层级数组，`name` 与 `url` 必填，
其余字段不读——编码和码率由 app 从流里自己读。文件里的先后就是在屏上的先后。最多五级（更深的用 `·` 并进第五段）、
64 个文件、6 万台、4096 组，组名 48 字节、台名 256、链接 8192。想试自己的台单，丢一个 `.json` 进 `data/stations` 再进一次 app。
装新版本会把这个目录整个换掉，想留着自己那份请另存一份。

发布包随带 570 台，分七个文件；每一台都能追到广播机构（见 NOTICE.md）。
4 万台的台单在机器上读约 190 ms，上面那些上限就是按这个量级定的。

```json
{
  "stations": [
    { "name": "CNR-1 中国之声", "url": "https://ngcdn001.cnr.cn/live/zgzs/index.m3u8", "group": ["中国", "国家台"] },
    { "name": "BBC World Service", "url": "https://stream.live.vc.bbcmedia.co.uk/bbc_world_service", "group": ["欧洲", "英国"] }
  ]
}
```

## 仓库里有什么

| 路径 | 是什么 |
|---|---|
| `src/` | C 源码：`platform/`、`data/`、`ui/`、`app/` |
| `data/stations/example.json` | 一份起手的台单；自己的台单放在卡上 |
| `data/sfx/station-switch.wav` | 换台那一声 |
| `assets/icon-256.png` | 256 px 菜单图标 |
| `deploy/` | 菜单入口脚本、tile 图标、`gamelist.xml` 片段 |
| `build/`、`tools/` | 两步编译（`build.sh` / `build.ps1`）与宿主机测试 |
| `store/` | 商店条目引用的截图 |

## 编译

两步，别的都不用——`pip install ziglang` 的 zig，加一份 freetype 头文件（2.14.3，与设备同系列）。
freetype 与 mpv 都不需要 aarch64 库。

```sh
tools/fetch-deps.sh     # 只取 freetype 头文件，不编译
build/build.sh          # -> build/out/freedom-radio
```

只链 libc / libdl / libm；libfreetype 与 libmpv 都是设备上运行时 `dlopen`。Windows 上同样的两步是
`tools/fetch-deps.ps1` 与 `build/build.ps1`；`build/build.sh 2.41` 可以指定别的 glibc 版本。

宿主机测试用系统编译器编，不碰交叉工具链：

```sh
cc -std=c11 -O2 -Isrc -o store-test src/data/store.c src/data/json.c tools/test-store.c && ./store-test
```

`tools/ci-test.sh` 就是这条命令，CI 直接调脚本即可，不必另抄一遍。

用上面两步编译 `v1.0.0` 这个 tag，得到的就是发布包里那 137,744 字节的二进制，逐字节相同；
发布件只是把调试段去掉了，代码本身没动。

## 放不出声的时候

台单里只有地址，一台从头到尾没声基本就是地址本身的问题——任何一条都可能随时失效。每一次起播、断开、
重连都写进 app 目录下的 `data/freedom-radio.log`，带地址和原因，报问题时抄一行比描述现象有用。

## 许可与电台数据

代码是 MIT（见 [LICENSE](LICENSE)）。流属于各家电台：app 只存地址、直接播放、什么都不留。地址从哪来、故意不收哪些
（聚合 App 的私有流）、以及怎么要求删掉一条：[NOTICE.md](NOTICE.md)。台单只是地址，任何一台随时可能失效。
