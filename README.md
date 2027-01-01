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
- What is on now and next, and a guide for each channel
- Search for channels, movies and series
- Subtitles for movies and series, and a choice of audio tracks for these and live TV
- The next episode starts by itself
- A mini player that keeps the channel on while you use the menus
- Recently viewed channels, movies and series
- Several saved playlists and providers to switch between, each with its own favourites
- Categories, resuming films, and very large channel lists
- Volume, aspect ratio, screen size and sound delay controls, and a see-through bar if you like
- Works with the PS3 controller and the BD remote control
- Dark and light modes with eight accent colours
- Channel icons, and updates from within the app
- An information page with your network, subscription and console temperature

![The settings screen, split down the middle: dark with blue, light with orange](docs/images/themes.png)

## Install

1. Download `CellTV.pkg` from the [latest release](../../releases/latest).
2. Copy it to a FAT32 USB drive, enable HEN if you use it, then open
   **Package Manager > Install Package Files**.
3. Start CellTV from the Game column.

## Add your channels

Choose **Log in with Xtream Codes** or **Enter a playlist address**. To avoid typing, put one of these on
the top level of a USB drive and choose **Import from a USB drive**:

- `celltv.txt`, with as many providers and playlists as you like, up to 20:

      name=Home
      type=xtream
      url=http://server.example:8080
      username=me
      password=secret

      name=Free channels
      type=m3u
      url=http://server.example/list.m3u

- `playlist.m3u`, the playlist itself.

Switch between them, or rename and remove them, under **Settings > Playlists > My playlists**.

Your logins are stored unencrypted on the console, in `/dev_hdd0/game/CLTV00001/USRDIR/source.txt`.

## Limits

- Video: H.264 up to 1080p and MPEG-2. **No HEVC (H.265), 4K or 10-bit**, which the PS3 cannot decode. DRM-protected
  channels do not play.
- Sound: AAC, MP2, MP3, AC-3 and E-AC-3, played in stereo.
- Subtitles: the ones inside a file, if they are text (SRT, SSA/ASS, WebVTT and MP4 text). Not those made of pictures, as
  on Blu-rays and DVDs.
- Guide: one channel at a time, and only with an Xtream Codes login.
- No recording or catch-up *yet*.

## Buttons

| Button | Lists | Watching |
|---|---|---|
| Cross | Open, play | Pause a film; show or hide the bar on live TV; retry after an error |
| Circle | Back | Back, with live TV going on in the mini player |
| Square | Favourite | Favourite; next episode of a series |
| Triangle | Search; remove from Recently viewed | Hide or show the bar |
| Up / Down | Move | Change channel; volume in a film |
| Left / Right | Switch column | Volume; back 10 s, forward 30 s in a film |
| L1 / R1 | Page | Back to the last channel; 5 minutes in a film |
| L2 | Mini player back to full screen | Next aspect ratio |
| R2 | Close the mini player, or clear all of Recently viewed | Picture size, sound delay, audio track, subtitles and transparency |
| Start | Guide | Guide; pause a film |
| Select | Settings | Technical details |

On the BD remote control, these work as well:

| Button | Lists | Watching |
|---|---|---|
| Play, Pause, Stop | Play opens | Play, pause a film, stop |
| Prev / Next | Page | Change channel; 5 minutes in a film; Next also starts the next episode |
| Scan | Page | Back 10 s, forward 30 s in a film |
| Subtitle, Audio | | Subtitles of a film, audio track or sound delay |
| Display | | Technical details |
| Pop up menu | Settings | Hide or show the bar |
| Top menu | Settings | Stop |
| Red, Green, Yellow, Blue | Square, Triangle, L2, Start | The same |

## Reporting bugs

1. Find the logs on your PS3 in `/dev_hdd0/game/CLTV00001/USRDIR/`:
   - `log.txt`: the last time you opened CellTV
   - `log-before.txt`: the time before that
2. Remove your server's name from the file. Your password is never in it.
3. [Open an issue](../../issues/new/choose) and attach it.

---

[Changes](CHANGELOG.md) · [Building](docs/BUILDING.md) · [Testing](docs/TESTING.md) ·
[Contributing](CONTRIBUTING.md) · [Notices](NOTICE.md)

*CellTV was built with AI assistance: the code was written by Claude and tested by users.*

GNU General Public License, version 3 or later. No warranty. Not affiliated with OpenTV or Sony.
Screenshots show invented channels.

---

Brewology forum: icyreimu
