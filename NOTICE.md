# Station data: where it comes from, and what to do about it

Freedom Radio stores **URLs only**. It does not store, cache, record, re-encode or relay any audio: when a
station is played, the player connects to the broadcaster's own server and nothing passes through this
project. The names and addresses are a catalogue of what is publicly listenable, kept so the list is usable
on the handheld without a computer.

## Where the addresses come from

| Source | What it gives | Terms |
|---|---|---|
| Broadcasters' own sites and CDNs | CNR, CRI, CGTN, the provincial stations, BRTV, and public broadcasters abroad (BBC, ABC, NPR and others) | Public live streams, linked as published; the audio and the marks belong to the broadcaster |
| [radio-browser.info](https://www.radio-browser.info) | the international part of the list | A community database whose station entries are contributed for public use |

## What is deliberately not included

Addresses taken from **aggregator apps' private interfaces** are not shipped. A stream served to a
vendor's own app under that vendor's own terms is not re-published here, harvested or otherwise. This is
why the Chinese section is smaller than the rest: the provincial stations that only exist inside those apps
are left out, and the ones with a stream of their own are kept.

Four more kinds of entry are left out as well, because they are the ones a complaint would land on:

- **a bare IP address** as the host: no operator to name, nothing to check;
- **hosting and relay services that traffic in copies of other people's streams**;
- **anything whose name reads as adult or gambling**;
- **a private domain serving a single station**: a domain that carries one stream only is a private
  server, and the stream behind it is not something a catalogue can vouch for. A domain that carries
  several stations belongs to a broadcaster or a hosting platform, and stays.

What is left is **570 addresses**: every one of them can be traced to a broadcaster, either because the
stream sits on the broadcaster's own site or CDN or because the entry names a public broadcaster. Everything
else was taken out, including the thousands of small private stations a community database lists: they may
well play, but a catalogue can vouch for none of them, and that is the whole point of this file.

Advocacy and missionary services are not listed either, whatever their technical quality — this package
ships with a handheld sold in China, and a radio app is not the place for them.

The consequence is a shorter list with uneven coverage: Europe and China carry most of it, South America and
Africa only a handful, because the public broadcasters there stream through services whose host says nothing
about who is behind it. Expanding it means adding broadcasters one at a time from their own published
streams.

## If something should not be here

The streams belong to the broadcasters; this project claims nothing over them. If you hold the rights to a
station and want its name and address out of the list, open an issue at
<https://github.com/TheFreedomWays/FreedomRadio/issues> (or write to the address on that account) with the station
name, and the entry is removed from the next release — no argument needed. The same applies if a
broadcaster's terms change.

## Making your own list

`README.md` describes the file format: `{"name", "url", "group"}`, the order in the file being the order on
screen. A list you build yourself lives in `data/stations` on the card; installing a new version replaces
that folder, so keep your own copy elsewhere.

---

中文：本项目只保存电台的名称与流地址，不存储、不缓存、不转播任何音频；播放时由播放器直接连电台
自己的服务器。聚合 App 的私有接口地址不收录、不随包分发。若版权方要求删除某条，提出即删。
台单格式见 README。
