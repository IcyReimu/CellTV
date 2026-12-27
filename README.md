<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/logo-dark.png">
    <img src="docs/images/logo-light.png" alt="CellTV" width="300">
  </picture>
</p>

<p align="center">
  An IPTV player for the PlayStation 3 with custom firmware or HEN, based on
  <a href="https://github.com/opentvproject/opentv">OpenTV</a>.
</p>

<p align="center">
  <a href="../../releases/latest"><b>Download the latest release</b></a>
</p>

![The channel list](docs/images/browse.png)

CellTV contains no channels. You add your own provider or playlist; use only sources you are entitled to.

## Features

- Xtream Codes logins (live TV, films, series, now/next) and M3U playlists
- Favourites, categories, resuming films, and very large channel lists
- Aspect ratio, screen size and sound delay controls
- Dark and light modes with eight accent colours
- Optional channel icons, and updates from within the app

![One screen in three looks: dark with blue, light with green, dark with orange](docs/images/themes.png)

## Limits

- Video: H.264 up to 1080p and MPEG-2. **No HEVC (H.265), 4K or 10-bit**, which the PS3 cannot decode.
- Sound: AAC, MP2, MP3, AC-3 and E-AC-3, played in stereo.
- No TV guide, recording, catch-up, subtitles, audio track choice or DRM.

## Install

1. Download `CellTV.pkg` from the [latest release](../../releases/latest).
2. PS3: copy it to a FAT32 USB drive, enable HEN if you use it, then open
   **Package Manager > Install Package Files**.
   RPCS3: **File > Install Packages/Raps/Edats**.
3. Start CellTV from the Game column.

## Add your channels

Choose **Log in with Xtream Codes** or **Enter a playlist address**. To avoid typing, put one of these on
the top level of a USB drive and choose **Import from a USB drive**:

- `celltv.txt`, for example:

      type=xtream
      url=http://server.example:8080
      username=me
      password=secret

  or, for a playlist address:

      type=m3u
      url=http://server.example/list.m3u

- `playlist.m3u`, the playlist itself.

Your login is stored unencrypted on the console, in `/dev_hdd0/game/CLTV00001/USRDIR/source.txt`.

## Buttons

| Button | Lists | Watching |
|---|---|---|
| Cross | Open, play | Pause a film; show or hide the bar on live TV; retry after an error |
| Circle | Back | Stop |
| Square | Favourite | Favourite |
| Triangle | | Hide or show the bar |
| Up / Down | Move | Change channel |
| Left / Right | Switch column | Back 10 s, forward 30 s in a film |
| L1 / R1 | Page | Change channel; 5 minutes in a film |
| L2 | | Next aspect ratio |
| R2 | | Picture size and sound delay |
| Select | | Technical details |

## Problems

The log is `/dev_hdd0/game/CLTV00001/USRDIR/log.txt` (the previous one is `log-before.txt`); in RPCS3, look
under its own `dev_hdd0` folder. Attach it to [an issue](../../issues/new/choose). It never holds your
password, but remove your server's name first.

---

[Changes](CHANGELOG.md) · [Building](docs/BUILDING.md) · [Testing](docs/TESTING.md) ·
[Contributing](CONTRIBUTING.md) · [Notices](NOTICE.md)

GNU General Public License, version 3 or later. No warranty. Not affiliated with OpenTV or Sony.
Screenshots show invented channels.
