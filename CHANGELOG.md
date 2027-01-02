# Changelog

## 1.0.1 — 2027-01-02

- Compatibility with BananaOS 0.8.3: the bundled media apps moved from the read-only root
  `/usr/share/banana/media/` to the writable `/data/store/apps/`. The launcher and the
  runtime loader now look for `libmpv` in both locations, preferring the new one, so audio
  works again after the 0.8.3 upgrade.

## 1.0.0 — 2026-12-27

First release.

- Two panels on one code path: the list on the bottom screen, what is playing on the top one. Every size is
  derived from the panel's real resolution at start-up, so the same build fills 640×480 and 1024×768.
- The station list is a phone book up to five levels deep; the order on screen is the order in the file, and
  inside a group numbers come first, then Latin names, then Chinese.
- The top panel shows the station, the group path, the title the stream itself carries, and the codec and
  bitrate read from the stream. A value that is not there is drawn as a dash, never guessed.
- A stream that stalls turns into "buffering" within a second. The watchdog reconnects once by itself; a
  second stall is reported as disconnected. The list stays usable throughout — failed stations do not block
  changing station or opening the settings.
- Favourites (hold SELECT) and Recently played sit beside the stations.
- A tick between stations, played in the same queue as the stream so it does not delay it; it can be
  switched off.
- Settings: exit timer, power-off timer (5 s countdown, hold B to cancel), screen-off delay, volume, four
  themes, 中文 / English, the tick, exit to menu.
- MIT licence. The station list is addresses only; where they come from and what is deliberately left out
  is in [NOTICE.md](NOTICE.md).

The binary in this release has been started from the menu on an RG DS with BananaOS 0.8.1: both panels come
up, the tick hands over to the stream. Building the tag's source gives the same binary, byte for byte. Not
yet checked: an install through the Store itself, which needs the catalogue entry merged first.
