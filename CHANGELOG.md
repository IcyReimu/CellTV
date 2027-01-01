# Changes

## 0.8.5

Happy New Year! This one brings audio tracks, the next episode by itself, and a button for the last channel.

- **Audio tracks:** if a channel, film or episode has more than one, you can choose another language or a commentary with
  the picture and sound controls, on R2. CellTV remembers the language.
- **Next episode:** at the end of an episode the next one starts after ten seconds. Cross starts it at once, Circle goes
  back to the list. Square skips to the next episode at any time. You can turn this off under Settings > Playback, which is
  also where the mini player's setting is now.
- **Last channel:** R1 or L1 goes back to the channel you watched before, and again to return. Up and Down still change the
  channel.
- **Fixed:** the technical part of a long error message could be cut off.

## 0.8.0

A mini player that keeps the channel on while you use the menus.

- **Mini player:** go back from a channel and it carries on in a small picture, with sound, while you look through the
  lists, the guide or the settings. L2 brings it back to full screen and R2 closes it. You can turn it off under
  Settings > Appearance.
- **Information:** a new page in the settings with your network, internet connection, IP address, subscription, console
  temperature, free space and more.
- **Better error messages:** below each one is now a line with the technical reason. If another try may help, CellTV
  does that by itself, up to three times. If your login was refused, Select takes you straight to your playlist.
- **Free channels:** playlists such as those for Pluto TV hold passes that run out, often after a day, and CellTV says so
  now. Changing channels quickly no longer ends in "No picture or sound found", or in sound without a picture.

## 0.7.1

A see-through bar, and a volume for the menu's sounds.

- **Transparency:** lets the picture shine through the bar at the bottom while you watch. It is with the picture and sound
  controls, on R2.
- **Menu sounds:** these have a volume of their own now, under Settings > Sound.

## 0.7.0

Volume control, remote controls, and free channels that play through their ad breaks.

- **Volume:** Left and Right on live TV, Up and Down in movies and series. Advanced volume, under Settings > Sound, counts in
  decibels and goes up to +12 dB for channels that are too quiet.
- **Remote controls:** CellTV works with the PS3's BD remote control. This is new, so please report buttons that do nothing.
- **Fixed:** free channels such as Pluto TV no longer freeze or go silent when an ad break begins or ends.
- **Fixed:** a channel that is interrupted for a moment connects again by itself instead of stopping with an error.

## 0.6.0

Search, subtitles, a TV guide, and a list of what you viewed recently.

- **Search:** Triangle finds channels, movies and series by name.
- **TV guide:** the lists show what is on now and next on the channel you stop on. Start opens its schedule, also while
  watching. Needs an Xtream Codes login.
- **Subtitles** for movies and series, under R2 while watching. Only text subtitles that are inside the file.
- **Recently viewed:** the last 50 channels, movies and series you watched, for each playlist. Triangle removes one, R2
  clears all.

## 0.5.0

Save several playlists and providers and switch between them. Settings are sorted into pages.

- Save up to 20 providers and playlists, each with a name, under **Settings > Playlists**. Switch to another one,
  or rename, change and remove them. Adding one no longer replaces the one you have.
- Every playlist has its own favourites, and remembers where you stopped films and the sound delay of its channels.
- Settings has pages: Playlists, Appearance, Screen and Updates. Channel icons and animations are under
  Appearance.
- With more than one playlist, the name of the one in use is shown next to the title.
- `celltv.txt` on a USB drive can hold several playlists. A playlist copied from a drive can be copied again
  without losing its favourites.
- Quiet sounds in the menus. Turn them off under **Settings > Appearance**. They never play while you watch.
- The columns you have already chosen from are slightly greyed out, so it is clearer where you are.
- Select opens Settings from anywhere in the menus.
- Channel icons are on by default. If you already use CellTV, your setting stays as it is.
- **TV shape** is now called **Aspect ratio**.
- What you had in 0.4.0 stays, as your first playlist.

## 0.4.0

Aspect ratios on L2, zoom, a screen size for TVs that cut off the edges, a sound delay, light mode, accent colours and a clock.

- L2 switches the aspect ratio while watching: Original, Fill, Stretch, 14:9, Zoom, Wide, 16:9 and 4:3. Its name
  appears at the top for a few seconds. Those that would look the same on this channel and television are skipped.
- R2 opens a panel for the picture and the sound: any width and height from 50 to 200%, and sound up to 3 seconds
  earlier or later. CellTV remembers the delay for each channel.
- **Screen size** in Settings makes all of CellTV smaller, for televisions that cut off the edges. On 4:3 and
  standard-definition screens it starts at 90%.
- **TV shape** in Settings, in case the PS3 does not know the shape of your television.
- **Appearance** in Settings: dark mode, light mode, or both by the time of day, and eight accent colours. The logo
  in CellTV takes on the colour.
- The date and the time are at the top right of the menus and in the bar while you watch. CellTV uses the time
  zone and the way of writing them that are set on the PS3.
- Settings explains what each entry does.
- The bar at the bottom shows only the buttons that do something where you are: the main one and Back on the
  left, the others on the right. They fade when they change. L2 and R2 no longer switch sections; Left or Circle
  takes you back to them.
- The logo next to the title.
- Preparing the sound for the speakers takes less than half the computing time. Some tidying of the code.

## 0.3.2

Plays DASH channels (.mpd), and more channels with inserted advertisements. Reloading keeps the icons.

- Plays channels sent as DASH, with one picture and one sound: the best picture that the PS3 can decode, and
  the first language. Copy-protected ones still do not play, and CellTV says so.
- Channels whose playlists use addresses with `../` now play. Before, the server answered with error 400.
- If a server breaks off a secure connection right at the start, CellTV tries once more.
- **Reload channels** downloads the icons again, but keeps showing the old ones until the new ones are there.

## 0.3.1

More free channels play: those behind forwarding addresses, and those with separate sound. Icons load further ahead.

- Channels whose address forwards to another server now play. Before, CellTV looked for the pieces of the
  channel on the first server and said "No picture or sound found in this stream".
- Channels that offer several versions with separate sound start faster: CellTV picks one version, instead of
  opening all of them.
- Picture and sound stay together when the time in a channel jumps, for instance around advertisements.
- Channels sent in pieces of MP4 no longer use more and more memory while you watch.
- Channels sent as DASH: CellTV looks for the same channel as HLS on that server.
- Says why a channel does not play: not offered in your country, DASH only, or a web page instead of a channel.
- Icons: loads three pages ahead instead of one, waits longer for slow servers, and no longer starts over when
  you scroll. If a server does not answer, CellTV asks again every few seconds.
- Keeps the log of the time before as `log-before.txt`, and writes down which server a problem came from.

## 0.3.0

Channel icons (off by default, see Settings), and faster lists, channel changes and https.

- Icons: switch them on with **Channel icons** in Settings. CellTV loads the icons of the rows on the
  screen and the next few, once the list stands still, and nothing while something plays. They are shrunk
  once and kept on the hard drive (32 MB at most), so later they appear at once. **Reload channels**
  loads them again.
- Lists load two to three times as fast and need a third less memory (measured in the simulator, not on a
  console), and opening Favourites takes a fraction of the time.
- Connections and https sessions are used again, so channel changes skip most of the work of connecting.
  Channels sent in short pieces (HLS) no longer connect anew for every piece.
- Changing channels never waits for the programme information of the channel before.
- Passing by a section no longer starts loading it, and the update check waits for the channel list.
- Emoji in channel names no longer make the console read three of its font files.
- Fixes a rare crash while watching: video data was handed between threads without protection.
- Fixes the network failing after hundreds of channel changes on a console: memory that its network
  library keeps for each thread was never given back.
- Quitting closes the decoder and the connection first.
- Trying again after an error, in a film from a playlist, no longer changes what Square adds to the
  favourites.

## 0.2.1

Fixes leftovers of the playback bar in the black strips of widescreen films.

- First version published on GitHub. The README explains how to install it and add your channels.

## 0.2.0

Controller icons, animations, a playback bar that hides itself, and updates from within CellTV.

- The bar at the bottom goes away after 5 seconds, also with the details switched on. Triangle hides
  or shows it at once.
- Real controller icons in all button hints.
- Animations: lists scroll and the highlight slides, sections and screens fade in, the bar glides over
  the picture. They can be switched off in Settings.
- Updates: CellTV looks for a new version when it starts and installs it when you choose to. The
  check at start can be switched off.
- The highlight no longer jumps into a section by itself when its list has loaded.
- The details line no longer shows the previous channel's format after an error.

## 0.1.4

Fixes video freezing a few seconds into a channel, slow channel changes, and a crash.

- The crash happened when a channel started with incomplete video.
- Memory for the video decoder is reserved once.

## 0.1.3

Logs in with Xtream Codes by itself when a provider refuses the playlist download (often error 884).

## 0.1.2

Fixes a crash at start.

- The sound thread ran before the player was ready.
- Plain time stamps for the video decoder; the details line shows the real picture size.

## 0.1.1

Fixes the on-screen keyboard not opening and https addresses not working.

- Fixes overlapping messages on the first screen.

## 0.1.0

First version.
