# Sonix Pivot

A personal fork of **[Sonix Player](https://github.com/Tartarus6/sonix-player)**,
the replacement player for HiBy R1 players, built on top of
Joseph Malam's **[Sonix Visualiser](https://github.com/josephmalam/sonix-visualiser)**.

It adds **Metro**, a theme inspired by the Zune HD: big lowercase words on
black instead of tiles. Most of what Sonix and Sonix Visualiser do is still here,
see **[FEATURES.md](FEATURES.md)**. Some of it was taken out on purpose: Tidal,
Qobuz, iPod mode, the other themes and all visualisers but one
([the full list](#removed-from-sonix-and-sonix-visualiser)).

This firmware is tailored to me: how I want my player to look, and how I like to
use it. What I use gets better, and what I never use gets removed. If that suits
you too, you are welcome to it.

> [!Note]
> AI-assisted coding tools were used in developing this fork.

> [!Caution]
> **For the HiBy R1 only. Never put it on an R3 or any other player, not even
> with the file renamed.** The image has the R1's kernel, panel and touch
> drivers in it, nothing on a player checks that before it is flashed, and the
> wrong one can leave it dead. Sonix Player itself supports the R3 Pro II: get
> it from [its own page](https://github.com/Tartarus6/sonix-player).

> [!Warning]
> It is tried on one real R1, its maker's.
> Flash at your own risk: nobody here is responsible if it breaks your device.

<table>
<tr>
<td align="center" width="25%"><img src="docs/screenshots/metro-lock-screen.png" alt="Metro lock screen"><br><sub>Lock screen</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-home.png" alt="Metro home screen"><br><sub>Home</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-home-panel.png" alt="The panel left of Home: now playing, pins and what was played lately"><br><sub>Pins and played lately</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-quick-panel.png" alt="Metro quick panel"><br><sub>Quick panel</sub></td>
</tr>
<tr>
<td align="center" width="25%"><img src="docs/screenshots/metro-lists.png" alt="Metro music lists"><br><sub>Music</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-now-playing.png" alt="Metro Now Playing"><br><sub>Now Playing</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-now-playing-controls.png" alt="Metro Now Playing controls"><br><sub>Its controls</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-dj-blend.png" alt="The settings for gapless playback, DJ blend and fade"><br><sub>DJ blend</sub></td>
</tr>
<tr>
<td align="center" width="25%"><img src="docs/screenshots/metro-smart-playlist.png" alt="A smart playlist, written as a sentence"><br><sub>Smart playlist</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-downloads.png" alt="All missing artist photos in one go"><br><sub>Photos and lyrics</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-stats.png" alt="Metro stats"><br><sub>Stats</sub></td>
<td align="center" width="25%"><img src="docs/screenshots/metro-settings.png" alt="Metro settings"><br><sub>Settings</sub></td>
</tr>
</table>

## Credits

- **Sonix Player** was started by **[Jepl4r / M4ttiA](https://github.com/Jepl4r)**
  and is maintained at [Tartarus6/sonix-player](https://github.com/Tartarus6/sonix-player)
  with its community, see [Special thanks](#special-thanks-to) at the end.
- **Sonix Visualiser** by **[Joseph Malam](https://github.com/josephmalam)**
  is the base of this fork. The stats, the play counts, the four-column album grid
  and the cassette are his, with the rest listed [below](#from-sonix-visualiser).
- The Metro look takes its inspiration from **[funeOS](https://github.com/seilent/funeos)**
  by seilent: Now Playing, the lock screen, the quick panel and the page motion are
  modelled on it. No code was taken from it.
- **Fonts**: **[Selawik](https://github.com/microsoft/Selawik)** by Microsoft for
  the Metro look and the small text, [Noto Sans](https://github.com/notofonts) for
  Chinese, Thai, Arabic, Greek and Cyrillic,
  [Zen Kaku Gothic New](https://github.com/googlefonts/zen-kakugothic) for Japanese,
  [Literata](https://github.com/googlefonts/literata) for books, and
  [Caveat](https://github.com/googlefonts/caveat) for the cassette's label, all under the SIL Open Font License 1.1 (the `-OFL.txt` files beside the fonts).
  Many of the icons are from [Lucide](https://lucide.dev).
- **Game Boy**: [Gearboy](https://github.com/drhelius/Gearboy) by Ignacio Sánchez.
- **What comes from the internet**: artist photos from
  [Deezer](https://www.deezer.com) and [TheAudioDB](https://www.theaudiodb.com), album
  covers from Deezer, artists' other names from [MusicBrainz](https://musicbrainz.org),
  biographies from [Wikipedia](https://www.wikipedia.org) (CC BY-SA 4.0), found through
  MusicBrainz and [Wikidata](https://www.wikidata.org), lyrics from
  [LRCLIB](https://lrclib.net), radio stations from
  [Radio Browser](https://www.radio-browser.info), podcasts from Apple Podcasts, and
  headphone corrections from [AutoEq](https://github.com/jaakkopasanen/AutoEq).

Zune and Metro are names of Microsoft products; this project is not affiliated
with Microsoft or HiBy.

## What Sonix Pivot adds

- **Metro**, the one look of this firmware. The home screen is a
  list of large lowercase words in Selawik Light, each with a short uppercase
  subtitle:
  - **music**: its first sections
  - **stats**: this week's listening time
  - **more**: its first apps, audiobooks among them. Which words stand on Home is
    set with the arrows button in More
  - **wireless** and **settings**: the first things in them
- The playing album's art sits in a strip on the left of Home; tap it to open
  Now Playing. A radio station has a small globe there, turned to where it is.
- **The left side of Home**: pull Home to the right for what is playing, your
  **pins** and the albums **played lately**. Songs, albums, artists, playlists and
  smart playlists are pinned from their menus, up to 24. Hold a pin to take it off.
- **music** opens straight into the list you used last, with the
  sections as large words across the top: tap one to switch. They follow the
  order and visibility of your Music tiles, and **settings** is the last word.
  Lists have no cards, larger names in Selawik Light, and the playing row's
  name in the accent colour. Every page has a black background. The big
  **music** at the top is the way back to Home; swiping right works too.
- **Letters**: while a long list scrolls, a square shows the letter you are at. Tap
  it for all the letters as tiles, and tap one to go there.
- **Smart playlists** stand above your own playlists, each with a tile in the
  accent colour. One is a sentence, such as "songs in *jazz* or *soul*,
  *no favourites*, *least played* first, at most *50*": tap a coloured word to
  change it, and the number under it says
  how many songs match. One can also ask for a word in a folder's name, "in folders
  with *chinese*". They are up to date each time you open one. Four are there to
  start with, yours to change or delete.
- **Start a mix**, in the menu of a song, an album, an artist and in Now Playing, makes a
  queue of songs from the card that go with it, by genre, artist and year, and keeps
  adding to it for as long as you listen. Songs heard lately come last. It works
  offline, from the tags alone.
- **When the queue ends**, the player stops, goes on with the next album or folder, or
  goes on with similar songs, chosen as a mix is.
- **Pick an album**, in more, shows four covers from the third of the library played
  least recently. Tap one to play it, hold it to open it, or ask for **four others**.
- **DJ blend** (off at first) lets one song run into the next while both play, with
  the beats lined up when their tempos are close, also when their sample rates
  differ. It uses more CPU and battery. The quick panel can have a button for it.
- **search** has its results under three words, **tracks**, **albums** and
  **artists**, each with its count. Every text field looks the same, a white box, over
  a flat keyboard whose keys leave no gaps between them.
- **equaliser**: the presets are words across the top, with the one in use lit, also
  after a restart. The curve fills the width: drag a point, or tap it and use - and +.
  With **own equaliser for each output** (a switch on that page, off at first), the
  headphone jack, USB-C and each Bluetooth device keep their own equaliser, PEQ and MSEB.
- **more** is a list of large words, with two words across the top: **apps**, and
  **streaming** for radio and podcasts. The arrows button beside the heading puts
  everything in order, there and on Home, or hides it.
- **audiobooks** has seven words: **continue**, **library**, **authors**, **series**,
  **finished**, **bookmarks** and **settings**. Tap one or swipe between them. It
  opens on the books you are in, or on the library when there are none. Each book
  shows its author under the title, and a long title gets two lines.
- **radio** has six words: **favourites**, **recent**, **my stations**, **country**,
  **language** and **genre**. The magnifier beside the heading searches; without
  Wi-Fi the last three offer the Wi-Fi settings instead.
- **podcasts** has five: **continue**, for the episodes you are in the middle of,
  **followed**, **on the card**, **trending** and **settings**. A podcast's own page
  has **to hear**, **all** and **heard** under its cover; hold an episode to choose
  several.
  Importing an OPML file sorts its podcasts under **followed**, **found** and
  **not found** while they are looked up.
- **books** has two: **library**, covers three across with the last-read book
  first and the others by title, and **bookmarks**, every mark grouped by book.
  The menu of an open book is a black band with **chapters**, **text** and **look**.
- **chapters** lists every chapter of an audiobook, however many there are, each with
  its start and length, or its number when the book is a folder of files.
- **files** shows the way to a folder as words: tap one to go back up to it. Moving
  and copying pick their folder the same way, and never write over a file. What is
  renamed or moved there keeps its favourites, play counts, history, pins and places
  in playlists, also while it plays. So does a song renamed or moved from a computer
  over USB or from an app on the phone: the next scan, or **detect changes**, pairs the
  file that is gone with the one that is new when size, date and tags are the same and
  there is only one of each. Of copies, and of a song without tags that got another
  name, nothing is guessed.
- **dac** shows every sample rate the player offers a computer, with the one in
  use large in its place. It can be turned on again after a start that failed, a
  rate the output refuses stays on the page as an error, and turning it off never
  holds the screen up.
- **gearboy** has three words: **gb**, **gbc** and **settings**. The game played
  last comes first.
- **metronome** has a pendulum over a bar of beats, and the tempo on a dial to
  drag, like a radio's.
- **stopwatch** takes laps: up to 99, the newest first, each with its time and the
  total.
- **The Wi-Fi transfer's web page** has the same look, on a phone as on a
  computer, and the way to the folder in words. It counts the files of an upload
  and looks at the card before it says that something is done. What is renamed or
  moved there keeps its favourites and play counts, as in **files**. It asks for the
  code on the player's page before it shows anything, unless that is switched off there.
- **Lyrics search** lists the lyrics with the song's length first, then the others;
  tap one to read it before applying it.
- **downloads**, in more, fetches everything that is missing at once: the lyrics of
  every song without any, from LRCLIB, and a photo of every artist and the cover of
  every album without one, from Deezer. A cover is saved as `cover.jpg` beside the
  songs; folders with songs of several albums are left alone. One at a time, in the background, also while music plays and with the screen
  off. It waits when Wi-Fi drops, stops on a low battery, and starts again where it
  was. A song is asked about once, by its title, artist and length; one that is not
  found is left alone for a month, and so are the songs that carry their own words.
  Files already on the card are never replaced, and tracks of a CUE sheet are left out.
- **stats** is built like the music page: **week**, **month**, **year** and
  **all** are the words across the top. Tap one, or swipe left and right between
  them. Each is one page to scroll: the listening time, a chart (a square for
  every day in **year**), and your top artists, albums and tracks. Tap a section's
  title for its top 50, or a row to open it. The arrows beside the dates go to earlier
  weeks, months and years, in the full lists too; the lit word comes back to now.
- **An artist's page** has their photo behind the name and three words: **albums**,
  **tracks** and **about**. About shows what is on the card, how often and when it was
  last played, and a short biography from Wikipedia, in the player's language or in
  English. It is looked up when About is opened, with Artist photos and Wi-Fi on, and
  kept on the card. When several artists share a name and the albums do not tell which
  one it is, none is shown.
- **Battery**, in settings under power, shows the level, about how long it will last, a
  chart since the last charge, and how much of that time was playing, screen on and
  standby.
- **The side buttons** can also mark the song as a favourite, start a mix, start or end
  the sleep timer, or go to the next album, with a press or a double click, and with the
  screen dark.
- **settings** is one page with two words, **system** and **music**: tap one or
  swipe between them. Settings on Home opens *system*; the last word in Music and
  the player's menu open *music*. Every option page is drawn the same way: no
  cards or arrows, the value in grey under its name, square switches and sliders,
  and choices as words with the chosen one lit. Date and time has one
  **automatic** switch instead of two tabs.
- **wireless** has six words: **wi-fi**, **bluetooth**, **airplay**, **transfer**,
  **sonixlink** and **dlna**. Tap one or swipe between them; each shows its switch,
  and its networks or devices, right there. Holding one of their tiles in the quick
  panel opens that word.
- **AirPods** show left, right and case as rows with a thin battery bar, over the
  noise modes. The **Bluetooth receiver** has the same look.
- **First start**: a welcome in every language in turn, then the language, Wi-Fi, and
  the date and time on wheels, where a month has only the days it has.
- **Pop-ups** are blocks: menus are separate flat squares with the chosen one in
  the accent colour, and questions and notices are a band across the screen with
  square buttons.
- **The card is safe when a computer is connected.** Files still coming in over
  the Wi-Fi transfer, podcast and firmware downloads and copies in **files** are
  saved first, with a notice, and only then does the computer get the card. The
  Wi-Fi transfer is stopped before that and comes back afterwards. It used to
  keep the card in use beside the computer, which could damage the files on it.
- **The cable asks** when ADB is on: file transfer, which gives the card to the
  computer until it is ejected or unplugged, or ADB.
- **Backup and restore**, in the system settings, keeps settings, favourites, playlists,
  play counts, pins, stations, podcasts and places in books in a folder on the card. A
  restore puts back all of it or, if something is wrong with it, nothing. Passwords,
  paired devices and sign-ins are not in it.
- **Credits**: tap **sonix pivot** in About.
- **Page motion**, after funeOS: pages and Now Playing turn on their
  left edge, "music", "audiobooks", "stats", "wireless", "more" and "settings" grow
  from their place on Home into the heading of their page and shrink back, and any other Home
  word grows and fades into its page.
  Swipes still follow the finger.
- **Now Playing**: with the lyrics up, the ring in the corner goes back to the
  album art, and from there out of the player. The controls show **HI-RES** on
  a lossless file of more than 16 bits or 48 kHz, and on DSD.
- **Status bar**: one line at the right, on Now Playing as well: the clock,
  Wi-Fi and Bluetooth while they are on (faded until something is connected),
  play or pause, and the battery as a percentage with a bolt while it charges.
  The volume shows in the pop-up of the volume keys, now on every page.
- **Back**: one big ring in the top left corner, the same as on Now Playing; on
  music, audiobooks, radio, podcasts, stats, wireless, more and settings the big heading does it
  instead. Pulling down from it opens the quick panel too.
- **Lock screen**, also after funeOS (Settings > Screen > Screensaver): a large
  clock over a photo of the artist, with the cover, title, artist and album at
  the bottom and, for songs with timed lyrics, the line being sung. Without a
  photo the cover fills the screen; your own pictures work too. A radio station
  has its name and the globe there. Swipe up to unlock.
- **Quick panel** (pull down from the status bar), also after funeOS:
  the buttons chosen in Settings > Control centre as flat square tiles over the
  dimmed page, all of them at once. White is on, grey is off; tap to switch,
  hold to open its page. Gain and the sleep timers show their value, brightness
  goes in steps of 5% (hold to keep going), and a tap on the title opens Now
  Playing. Swipe up or tap an empty spot to close it.
- **Now Playing** is modelled on funeOS: the artist and album in capitals over the cover,
  the title and the next three songs under it, and rings for shuffle, repeat,
  favourite and lyrics.
  - **Tap** for play, skip, volume and the menu; they fade after 4 seconds.
  - **Swipe the cover** left for the next song, right for the previous one.
  - **Hold the cover** for the menu.
  - Swipe right anywhere else, or tap the ring, to go back.
  - **Artist photos**: a darkened photo of the artist is the background, and
    the blurred cover where there is none. An `artist.jpg` (or `.png`) beside
    the track or up to two folders above it comes first. Otherwise, with Wi-Fi
    connected, the artist's name is looked up on Deezer (no account needed) and
    the photo is kept in `.local/artists` on the card, so it is downloaded
    once. Deezer files many Japanese, Chinese and Korean artists under a Latin
    name, so for names in another script MusicBrainz (also without an account)
    is asked what else the artist is called. Only an exact name counts. In Music, settings >
    Now Playing > Artist photos turns it off, and nothing is sent.
  - **Artist photo** in the menu, for a photo that is wrong or bad: it shows
    every photo there is to choose from, and "no photo" for the blurred cover.
    They are the `artist.jpg`, Deezer's of the artist and of others with the
    same name, and up to six from [TheAudioDB](https://www.theaudiodb.com), a
    free music database, which is asked for the artist's name only when this
    page is opened. The one tapped is used from then on, also over an
    `artist.jpg`, whose file is left alone. TheAudioDB is asked with the key it
    gives everybody for testing; a firmware for the public needs one of its own.
  - **Details** has two words: song, for the tags, and file, for the format,
    size and place.

  A radio station has the same controls over a page of its own: its name in large
  words, what is on, where it is, and the world rising over the bottom edge, turned
  to it and lit by the sun of the moment. Drag it round, or tap it for the controls.
- **A settings value ends at a line break**, so the name of a file on the card can no
  longer change other settings.
- Fixes picked from upstream Sonix Player: the audiobook "PART" tag, up to 64
  MP4 freeform tags, the firmware partition size check, OTA and storage
  checks while the card is shared with a computer, the Vancouver time zone,
  better shuffle (xorshift64*), and a Dutch typo.
- **Light letters in every script**: Chinese, Cyrillic, Greek, Vietnamese and Thai
  are as thin as the Selawik Light beside them. Rare Chinese characters (outside
  GB 2312 and the first levels of Big5 and JIS), Korean and Arabic have the normal weight.
- **Thai** has its tone marks above the upper vowels, and beside the tail of ป, ฝ and ฟ.
- **Statistics in every language**: its words, and the week under it on Home, were in
  English in all of them; a few sound settings too, in six.
- **Free fonts only**: Selawik, Noto Sans and Literata in place of MiSans and
  Bookerly. Who owns Bookerly can put its four `.ttf` files in `.local/fonts` on the
  card, and books are set in it.
- **The equalisers do not distort when boosts add up**: the level is set by the highest
  point of the whole curve, not by the biggest single boost. What used to be cut off at
  full scale is a little quieter for it, MSEB pushed far the most.
- **Game Boy**: what a game saves is on the card a few seconds later and before the power
  goes, every game has a save of its own, and the screen stays on while you play. The
  power button pauses.
- **Cassette** in the song's menu: the song as a tape across the screen, its
  reels turning while it plays. It is Joseph's, and the one of his visualisers
  kept here.

### Removed from Sonix and Sonix Visualiser

- Tidal and Qobuz
- iPod mode, and the Waveform and Alternative player layouts
- The Ribbons and Pulse lines visualisers
- CoverFlow
- Flappy Bird
- The Dark, Light and SimpleDark themes with their dynamic tint
- The settings for the clock's place, the battery percentage and the status bar
  over the player, and the volume, headphone, library and SonixLink signs of the
  status bar
- Support for the R3 Pro II

Design notes: Metro home [spec](docs/superpowers/specs/2026-12-17-metro-home-design.md)
and [plan](docs/superpowers/plans/2026-12-17-metro-home.md), Metro lists
[spec](docs/superpowers/specs/2026-12-28-metro-lists-design.md) and
[plan](docs/superpowers/plans/2026-12-28-metro-lists.md), Metro Now Playing
[spec](docs/superpowers/specs/2026-12-28-metro-now-playing-design.md) and
[plan](docs/superpowers/plans/2026-12-28-metro-now-playing.md), quick panel
and page motion [spec](docs/superpowers/specs/2026-12-29-metro-motion-design.md),
stats [spec](docs/superpowers/specs/2026-12-29-metro-stats-design.md),
settings [spec](docs/superpowers/specs/2026-12-29-metro-settings-design.md).

## Install

Download `r1.upt` from the
[latest release](https://github.com/stevenfamy/sonix-pivot/releases/latest), or
build it yourself (see
[Creating the firmware image](#creating-the-firmware-image)), and install it
from the microSD card:

1. Charge the player **above 30%**.
2. Copy `r1.upt` to the **root of the microSD card** of a **HiBy R1**, and of
   no other player: the update does not check which one it is given.
3. Settings > System > Update firmware > **From SD card** (or the stock
   firmware's own update from the card).
4. It says "Upgrading...", then "Succeeded", and reboots by itself.

Once Sonix Pivot is on the player, **Via internet** on the same page finds later
releases of this repository by itself (`ota-repo` in `system-info.json`).

> **Going back to the stock firmware:** flash the original firmware from
> HiBy's website the same way.

## Building on macOS with Docker

The player needs Linux (ALSA and other Linux-only headers), so on a Mac
build it in a container. From the repository root, once:

```bash
docker build -t sonix-build -f sonix-player/tools/Dockerfile .
```

The simulator:

```bash
docker run --rm -v "$PWD":/src -w /src/sonix-player sonix-build make host -j8
```

The device binary. The first run builds the MIPS toolchain and takes a while.
glibc and the Linux headers need a case-sensitive file system, which a Mac's
disk is not, so the toolchain lives in two Docker volumes instead of the
checkout:

```bash
docker run --rm -e GNU_MIRROR=https://ftpmirror.gnu.org -v "$PWD":/src \
    -v sonix-toolchain:/src/sonix-player/rockbox-toolchain \
    -v sonix-rbdev-build:/src/sonix-player/tmp/rbdev-build \
    -w /src/sonix-player sonix-build make target -j8
```

The firmware image. Copy `sonix_player` and `sonix_launch` from `sonix-player/`
into `sonix-packer/`, put the **stock HiBy** firmware next to them as
`r1_original.upt` (see [Notes on packing](#notes-on-packing)), then:

```bash
docker run --rm --privileged -v "$PWD":/src -w /src/sonix-packer sonix-build ./sonix_firmware_packer.sh
```

The result is `sonix-packer/r1.upt`. `--privileged` is how it was run here; the
packer uses `mksquashfs -all-root`, so it may well not be needed.

The rest of the build instructions below apply as written.

---

## From Sonix Visualiser

Joseph's changes, which this fork is built on. His disclaimer: *changes in his
fork were vibe coded with Codex and tested on his HiBy R1.*

- **Stats**: listening time, charts and top artists, albums and tracks, and play
  counts in track lists ([how it is tested](sonix-player/tools/listening-stats-test.md))
- **Library**: a four-column album grid and faster thumbnails
- **Now Playing**: the cassette, the artist's name leading to the discography, a
  fade from the cover into the lyrics, larger touch areas for the sliders
- **Also his, and removed here**: the Ribbons and Pulse visualisers, iPod mode,
  CoverFlow and the SimpleDark theme

His own firmware for the HiBy R1 is on the
[Sonix Visualiser releases page](https://github.com/josephmalam/sonix-visualiser/releases).

---

## Supported player

The HiBy R1, and only that one. `system-info.json` names it, and the player
reads it at startup.

| | HiBy R1 |
|---|---|
| panel | 480x800 |
| DAC | one Cirrus Logic CS43131 |
| headphone output | 3.5 mm |
| DAC controls | digital filters, NOS |
| touch | Hynitron CST8xx, open-source driver, two fingers |
| charger | the AXP2101 PMIC |
| kernel | custom 4.4.94, see [hiby-custom-kernel](https://github.com/Jepl4r/hiby-custom-kernel) |
| double tap to wake | no |
| buttons | all on the right flank, one skip key |
| firmware image | `r1.upt` |

The player's code still has upstream's branches for the R3 Pro II (DAC, charging,
buttons). They never run on an R1, and they stay because they sit in the middle of
the sound and power code it does use. The files to make an image for an R3 are
gone on purpose.

There are two builds from one tree:

| | binary | runs on |
|---|---|---|
| **host** | `sonix_player_host` | your PC, in an SDL window |
| **target** | `sonix_player` | the device |

---

## Building for the host

The simulator draws the real interface in an SDL window, using the same source
as the device. Most work happens here.

### What you need

Compiler, make, git, and the following libraries.

**Fedora**

```bash
sudo dnf install gcc gcc-c++ make git pkgconf-pkg-config \
                 SDL2-devel freetype-devel opusfile-devel \
                 wavpack-devel alsa-lib-devel libwebp-devel
```

**Debian / Ubuntu**

```bash
sudo apt install build-essential git pkg-config \
                 libsdl2-dev libfreetype-dev libopusfile-dev \
                 libwavpack-dev libasound2-dev libwebp-dev
```

**Arch**

```bash
sudo pacman -S base-devel git sdl2 freetype2 opusfile wavpack alsa-lib libwebp
```

`opusfile` pulls in `opus` and `libogg` by itself.

### Build

```bash
make host -j$(nproc)
```

### Resources

The player reads its language files, its streaming keys and some of its gui assets
from a resource tree:

```
sonix_player_host
usr/
└── resource/
    └── sonix/
        ├── language/                    the 12 .ini files
        ├── components/
        │   ├── streaming-keys.bin       Podcast Index / Last.fm keys, sealed - see "Streaming keys" below.
        │   └── system-info.json         its device-name picks the player the simulator plays
        ├── fonts/                       the interface faces, and ebook/ with Literata for the EPUB reader
        └── gui/                         some of the .png assets the UI loads at runtime - the rest are inside the binary.
```

The easiest way to get one is to copy `usr/resource/` out of
`sonix-packer/assets/R1/` into `usr/resource/` next to `sonix_player_host`: the
language files, the fonts, the images and `system-info.json` come with it.

Without the language files the interface draws raw tags instead of words, and says so on the first line of the log. Without `streaming-keys.bin` everything works except Last.fm. The simulator also reads a plain `streaming-keys.ini` in the same folder.

Fonts are looked for in `usr/resource/sonix/fonts` first and fall back to
`assets/fonts` in the repo, so a tree without a resource folder still has text.

### Run

```bash
./sonix_player_host
```

The window is the panel of the player named in `system-info.json`: 480x800
for the R1, and 480x720 when the file is missing. The
mouse is the finger, and dragging scrolls.

`SONIX_PANEL=480x800` opens the window at a given size whatever the file says.
The rest of the model (buttons, DAC, update file) still follows the file.

The folder that stands in for the memory card is the **documents folder**,
found from the desktop's own XDG setting. Point it elsewhere with:

```bash
SONIX_SD_ROOT=/path/to/a/card ./sonix_player_host
```

Music goes in there, and so does everything the player writes: the index, the
cover cache, the playlists.

### Keyboard

The device's buttons are on the keyboard:

| key | what it does |
|---|---|
| `p` | power — a tap toggles the screen, held opens the power menu |
| `u` | volume up |
| `i` | volume down |
| `b` | the skip key: next track |
| `n` | play / pause |
| `m` | previous track (no such key on the R1) |


### Other environment variables

| variable | what it does |
|---|---|
| `SONIX_SD_ROOT` | the folder standing in for the card |
| `SONIX_PANEL` | the window size, e.g. `480x800` |
| `SONIX_CONFIG` | where the settings file lives |
| `SONIX_EBOOK_CONFIG` | the ebook reader's own settings file |
| `SONIX_LANG_DIR` | the language directory, instead of the resource tree |
| `SONIX_LOG` | write the log to a file |
| `SONIX_BATTERY_CAPACITY`, `SONIX_BATTERY_STATUS` | two files to fake a battery |
| `SONIX_POWER_SUPPLY` | a folder laid out like `/sys/class/power_supply`, to fake the gauge and the charger |
| `SONIX_NO_MOUNT`, `SONIX_NO_SYSSERVER` | leave the host's own system alone |
| `SONIX_GBDB_DIR` | where the Game Boy ROM databases are read from |
| `SONIX_AIRPODS_FAKE` | a pair of AirPods to show without any Bluetooth: model, three battery levels and the noise mode |


## Building for the device

### What you need

The host requirements above, plus `wget`, `texinfo`, `bison`, `flex` and about
2 GB of disk: the first target build compiles a MIPS cross toolchain from
source.

### Build

```bash
make target -j$(nproc)
```

The first run takes a while and does four things by itself:

1. builds the Rockbox MIPS toolchain into `rockbox-toolchain/`
2. downloads and cross-builds FreeType, static, into `freetype-target/`
3. downloads and cross-builds libogg, libopus, opusfile and libwavpack, static,
   into `audio-target/`, and builds the static WebP decoder
4. compiles and links `sonix_player`, and builds `sonix_launch` (see below)

Steps 1 to 3 happen once. Later builds go straight to step 4.

Everything the device does not already carry is linked statically, so the
result is one file to copy across with nothing to install beside it. The same
file goes into both images.

### The ABI check

The link is followed by a `readelf` pass that fails the build if the binary
asks for a glibc symbol newer than 2.22, the version the player carries.

This is not decoration. A binary that asks for a newer symbol links without a
word and then refuses to start, and the device reboots as soon as the player
exits - so the only symptom on the device is a boot loop.

### sonix_launch

A 2 KB static binary with no libc (`launcher/sonix_launch.c`). The launcher
script execs it, and it runs the player as its child and does `sleep 1; reboot`
when the player exits - what the rest of the script would do, without a shell
sitting in memory for the whole session.


## Creating the firmware image

The packer looks only next to itself:

```
sonix-packer/
├── sonix_firmware_packer.sh
├── r1_original.upt          the stock firmware of the R1, from HiBy, before v2.0
├── sonix_player             the binary from `make target`
├── sonix_launch             also from `make target`; optional
├── kernel/                  xImage-R1; optional
└── assets/
    └── R1/                  the overlay for the R1
```

It builds `r1.upt` and nothing else: it stops at a stock firmware that is not an
R1's, whatever the file is called, at HiBy's v2.0, at one whose rootfs does not
match its own md5, and at programs that were not built for the player (the
simulator's `sonix_player` has the same name). `sonix_repack.sh` does the same.

The overlay mirrors the rootfs from its root, so a file goes to the path it has
inside the folder. That is how the resource tree gets installed:

```
assets/R1/
├── etc/
│   ├── boot-logo/                   the default boot logo at the panel's size, one per accent colour
│   ├── init.d/                      the changed start scripts: boot logo, zram, the user data partition, Wi-Fi, Bluetooth
│   ├── dbus-1/                      sonix-player.conf, the D-Bus policy that lets the player talk to the Bluetooth stack
│   └── ssl/                         cert.pem, the certificate list for HTTPS
├── usr/
│   ├── bin/                         bluealsa, ntfs-3g, thttpd, wlbt-wifi, the launcher script and the Wi-Fi and AirPlay scripts
│   ├── lib/                         the bluealsa ALSA plugin, and OpenSSL, libupnp, libsndfile and fdk-aac (see "System libraries" below)
│   └── resource/
│       └── sonix/
│           ├── language/            the 12 .ini files
│           ├── components/
│           │   ├── streaming-keys.bin   Podcast Index / Last.fm keys, sealed - see "Streaming keys" below.
│           │   ├── system-info.json     required: names the player, and the packer writes to it
│           │   └── GB*-Database.dat     the Game Boy ROM databases
│           ├── fonts/               default.otf and bold.otf, then japanese, korean, thai and arabic, each with a -bold;
│           │                        light-* for what Selawik Light lacks; ebook/ holds Literata for the EPUB reader. Made by tools/fonts.py
│           └── gui/                 some of the .png assets the UI loads at runtime (the remap pictures,
│                                    the donation QR codes) - the rest are inside the binary.
└── module_driver/                   the open-source modules and the changed load scripts
```

`system-info.json` has to be there, and its `device-name` has to be `HiBy R1`.
The packer checks it, writes the build stamp into the `build_version` key, and
stops if either is wrong.

### Streaming keys

Podcasts can search Apple Podcasts, browse its top shows and stream audio from publisher RSS feeds without a key. Podcast Index remains available for builds with its keys configured.

Last.fm and the optional Podcast Index access use application keys, and they are
not in this repository: provide your own (for Last.fm, an API account from
last.fm/api). They go into the image sealed, so that unpacking
it does not hand them out as a text file.

1. Copy `sonix-player/streaming-keys.ini.example` to
   `sonix-player/streaming-keys.ini` and fill it in.
2. Seal it into both assets trees:
   ```bash
   cd sonix-player
   python3 tools/seal_streamkeys.py seal
   ```
   The first run creates `streaming-keys.key`, the key that seals them. Keep
   it: every later `seal` reuses it.
3. Build the player (`make target`). The Makefile compiles the key into it, so
   only this build opens the `streaming-keys.bin` sealed with it. A new key
   means a new build.

`streaming-keys.ini`, `streaming-keys.key` and `streaming-keys.bin` are all
ignored by git. The packer leaves out a `streaming-keys.ini` found in the
assets and says so. `python3 tools/seal_streamkeys.py open <file>` prints what
a `.bin` holds.

This keeps the keys out of plain sight, not out of reach: the key is inside
`sonix_player`, and whoever takes the binary apart can get them back.

### What it needs installed

```bash
# Debian / Ubuntu
sudo apt install p7zip-full squashfs-tools genisoimage

# Fedora
sudo dnf install p7zip squashfs-tools genisoimage
```

perl as well, which macOS and most Linux systems already have: it reads the
stock `sa_sound_hbc3000.ko` (see step 5).

### Build

```bash
./sonix_firmware_packer.sh
```
- `--strip-debug-tools` also takes out the stock debugging tools nothing in the
image uses (strace, the Bluetooth test tools, the D-Bus, GLib and ALSA command
line tools, the flash and UBI maintenance tools and the libraries only they
link): about 4.5 MB, at the cost of those tools over adb. The
list, and what is kept and why, is `STOCK_DEBUG_TOOLS` in the script. Off by
default.

It runs through without asking anything:

1. unpacks the `.upt`, joins the rootfs chunks and extracts the squashfs
2. deletes `usr/bin/hiby_player` and installs `usr/bin/sonix_player`
3. renames `hiby_player.sh` to `sonix_player.sh` and rewrites the name inside it
4. points `etc/init.d/S92_03_start_music_player` at the new launcher script
5. copies `assets/R1/` over the rootfs and installs
   `usr/bin/sonix_launch` and has the launcher script exec it (skipped with a warning
   if it is not there). Before the copy, a library in `assets/R1/usr/lib`
   takes the place of the stock one: the stock versioned file it replaces goes
   (`libupnp.so.6.3.4` for `libupnp.so.6`, and so on), the symlinks to it are
   pointed at the new file, and the stock `libntfs-3g` goes, which the new
   `ntfs-3g` has linked in. The stock Wi-Fi driver (`cywdhd`) goes too, once
   `brcmfmac` and `bcm_wlbt_power` are there to replace it
6. deletes the stock interface's own resources - `litegui`, `layout`, `str`,
   `fonts` - and the stock files nothing uses once the stock player is gone
   (`STOCK_UNUSED` in the script; see [Notes on packing](#notes-on-packing))
7. checks the `device-name` in `system-info.json` and writes the build stamp
   into it
8. repacks the squashfs (lzo), stops if it is bigger than the rootfs partition
   (47,185,920 bytes, 45 MiB) or the kernel bigger than 5,242,880 bytes, splits
   it into 512 KB chunks and rebuilds the md5 chain the recovery kernel checks
9. writes `r1.upt`

With `kernel/xImage-R1` present, that kernel replaces
the stock one: it may not be bigger than the stock kernel, and its size and md5
go into `ota_update.in`. Without it the stock kernel is carried across
untouched, size and md5 copied from the original rather than recomputed. The
kernels in `kernel/` are built from
[hiby-custom-kernel](https://github.com/Jepl4r/hiby-custom-kernel), and the
modules in `assets/R1/module_driver/` are built against them.

Most of those modules are open-source replacements for HiBy's closed ones,
from the same kit: same file names and parameters, so the stock `.sh` that
loads each one stays. A module that is not in `module_driver/` is HiBy's own,
carried across from the stock firmware.

| | |
|---|---|
| sound card | `x1600_hiby_r1_sound_card.ko` |
| DAC | `codec_cs43131.ko` |
| panel, touch | `lcd_lg35583.ko`, `cst8xx_touch.ko` (two fingers) |
| keys | `keyboard_adc_multifunc.ko` |
| LEDs | `leds_pwm_add.ko` |
| Type-C | `tcs1421_add.ko` |
| charger | the PMIC, `axp2101.ko`: the player writes the charge limit into it directly |
| the rest | `cw2015.ko` (fuel gauge), `soc_efuse.ko`, `soc_adc.ko`, `rmem_manager.ko`, `i2c_gpio_add.ko` (the DAC's I2C bus), `keyboard_gpio_add.ko` (power and track keys), `sa_sound_switch.ko`, `sa_earpods_adc.ko`, `pwm_backlight.ko`, `soc_utils.ko`, `sa_config_module.ko`, `utils.ko` (the helpers the other modules link against), `soc_gpio.ko` (`/dev/gpio`), `sa_hgl_dma.ko` (`/dev/sa_hgl_dma`), `soc_aic.ko` (the I2S controller), `soc_pwm.ko` (the PWM controller), `soc_i2c.ko` (the I2C controllers), `soc_fb.ko` (the LCD controller, `/dev/fb0`), `soc_msc.ko` (the MMC/SD controllers: the microSD slot and the Wi-Fi chip's SDIO), `axp2101.ko` (the PMIC: regulators and power off) |
| Wi-Fi | `brcmfmac.ko`, `brcmutil.ko` and `bcm_wlbt_power.ko` in place of `cywdhd.ko` |

### System libraries

`assets/R1/usr/lib` and `usr/bin` carry newer builds of libraries and
programs the stock firmware has:

| | stock | assets |
|---|---|---|
| `libssl.so.1.1`, `libcrypto.so.1.1` | OpenSSL 1.1.1f | 1.1.1w |
| `libupnp.so.6`, `libixml.so.2`, `libthreadutil.so.6` | pupnp 1.6.21 | 1.6.25 |
| `libsndfile.so.1` | 1.0.28 | 1.2.2 |
| `libfdk-aac.so.2` | 2.0.1 | 2.0.3 |
| `ntfs-3g` | 2015.3.14 | 2022.10.3, with libntfs-3g linked in |
| `thttpd` | 2.27 | 2.29 |

The sonames, paths and build options are the stock ones, so the stock
programs that use them (`wpa_supplicant`, `ntpd`, `curl`, `adbd`, `dmrd`,
`shairport`, `bluealsa`) load them unchanged. They are built by
`tools/system-libs/build.sh` from the upstream sources, against the device's
own glibc 2.22 taken from a stock rootfs, and checked with
`tools/system-libs/abicheck.py`:

```bash
# Ubuntu 24.04, or docker run -it -v "$PWD":/w ubuntu:24.04
apt install gcc-9-mipsel-linux-gnu binutils-mipsel-linux-gnu libc6-dev-mipsel-cross \
    autoconf automake libtool pkg-config make git perl python3-pyelftools zlib1g-dev
tools/system-libs/build.sh <extracted stock rootfs> out
```

`out/usr/lib` and `out/usr/bin` then go into `assets/R1/`.

### Patches

They go in **before** the repack, and the easiest way is through
the overlay - any other file need to be in the respective folder mirroring the rootfs structure.

### Notes on packing

What was learned building the first Sonix Pivot image for the R1 on a Mac
(2026-12-17).

**The packer needs stock HiBy firmware.** It finds `usr/bin/hiby_player` and
`hiby_player.sh` and swaps them for Sonix, so it stops with "the rootfs has no
usr/bin/hiby_player.sh: unexpected firmware" when given a `.upt` that is
already a Sonix image (one with `usr/bin/sonix_player` and `usr/resource/sonix`
in it). Download the stock firmware from HiBy's website and save it as
`r1_original.upt`; a Sonix or Sonix Visualiser `r1.upt` cannot be repacked.

**The packer is upstream's.** `sonix_firmware_packer.sh` comes from
Tartarus6/sonix-player `main`, with a few checks added. The older one this branch forked with built
a rootfs 475,136 bytes over the partition with the current R1 firmware: it
kept everything of the stock system except the player. Upstream's removes
what nothing uses once the stock player is gone, about 12 MB on the R1:

- the stock interface's folders: `usr/resource/litegui`, `layout`, `str`, `fonts`
- the stock player's codecs and libraries: `libwma`, `libaac`, `libmp3`,
  `libopus`, `libvorbis`, `libdsd2pcm`, `libcurl`, `libstdc++`, `libevent*`,
  `libjson-glib`, `libqrencode`, `libpcrecpp`
- `bsa_server` and `bt_enable_bsa.sh`, Broadcom's Bluetooth stack (Sonix uses
  `bluetoothd` and `bluealsa`)
- `usr/share/zoneinfo` (Sonix has its own rules, `src/system/device/tzrules.c`)
- the stock player's settings, lists and spare boot logos in `usr/resource`
  and `etc`

It was checked against this branch's binary, which is older than upstream's:
`sonix_player` links only `libc`, `libm`, `libpthread`, `libdl` and
`libasound`; what it opens with `dlopen` (`libssl`, `libcrypto`, `libz`,
`libsndfile`, `libfdk-aac`) all stays or comes from the overlay; and nothing in
`src/` names a removed file. The debugging tools stay unless
`--strip-debug-tools` is given. When the packer is next updated from upstream,
check its `STOCK_UNUSED` list against `src/` the same way.

**Repacking a known-good image.** `sonix_repack.sh` rebuilds a Sonix `.upt`
that already works on the player (for example the Sonix Visualiser release),
swapping in only `sonix_player`, `sonix_launch`, `usr/resource/sonix` and the
boot logo (its pictures and start script) from this tree, and leaving out the stock files in the packer's `STOCK_UNUSED` list
and the line `rm -rf /mnt/*` of the stock `etc/init.d/S50sys_server`;
the kernel, the other start scripts and the rest of the stock base stay byte
for byte. It refuses an image built on v2.0 stock. This is how to test a change
on the device without changing the base under it:

```bash
docker run --rm -v "$PWD":/src -w /src/sonix-packer sonix-build \
    ./sonix_repack.sh visualiser_r1.upt R1 r1.upt
```

To check the result, unpack both images and `diff -rq` the two rootfs trees:
only the swapped files and `S50sys_server` may differ, and only files from that list may be gone.

**Sizes on the R1.** The stock rootfs is 40,103,936 bytes (squashfs, lzo,
128 KiB blocks) and holds 88 MB unpacked; the stock kernel 3,731,520 bytes.
The first Sonix Pivot image: rootfs 43,286,528 bytes (3.9 MB under the
limit), kernel `kernel/xImage-R1` 2,940,992 bytes, `r1.upt` 46,647,296 bytes.
The CJK and default fonts are most of the overlay (31 MB of fonts, of which the light ones are 2.8 MB, 2.5 MB packed); Selawik,
the Metro font, is 44 KB.

**Expected warnings.** "no streaming-keys.bin": Podcast Index and
Last.fm are off in a build without keys (see Streaming keys). "no
kernel/modules.builtin-R1": every stock module is kept; harmless.

**The `.upt` format.** An ISO 9660 image (written by genisoimage; `7z x`
opens it):

```
ota_config.in                       current_version=0
ota_v0/
├── ota_update.in                   per image: img_type, img_name, img_size, img_md5
├── ota_compatibility.in            compatibility=hiby_r1_x1600_auto_rf_auto
├── ota_v0.ok                       empty
├── ota_md5_rootfs.squashfs.<md5>   the chain of chunk names
├── ota_md5_xImage.<md5>
├── rootfs.squashfs.0000.<md5> ...  512 KiB chunks
└── xImage.0000.<md5> ...
```

A chunk's name is **not** its own md5: chunk 0 carries the md5 of the whole
image and the names form a chain, so checking each chunk against its name
"fails" on the stock file too. To check an image, join the chunks and compare
with `img_md5`:

```bash
7z x r1.upt -o/tmp/r1 -y >/dev/null
cat /tmp/r1/ota_v0/rootfs.squashfs.* > /tmp/r1/rootfs.squashfs
md5sum /tmp/r1/rootfs.squashfs          # = img_md5 of the rootfs in ota_update.in
unsquashfs -s /tmp/r1/rootfs.squashfs   # compression and block size
```

**Building the toolchain on a Mac** (all of it is in the Docker commands
above; this is why):

- glibc 2.27 fails in a bind mount of the Mac's case-insensitive disk ("mv:
  stamp.oST and stamp.oS are the same file"), so `rockbox-toolchain/` and
  `tmp/rbdev-build/` live in Docker volumes.
- `rockboxdev.sh` does not resume: after a failed run, delete
  `tmp/rbdev-build` (and the toolchain) before the next, or the source patches
  are applied twice. `RBDEV_RESTART=<step>` restarts at a step (`glib`, ...)
  when the steps before it are done. The downloads in `tmp/rbdev-dl` can stay.
- mirrors.kernel.org can be very slow; `GNU_MIRROR=https://ftpmirror.gnu.org`
  picks a nearby mirror.
- The packages the toolchain needs beyond a compiler (`gawk` for glibc,
  `gtk-doc-tools` and `libglib2.0-dev-bin` for glib, `libtool-bin`, ...) are in
  `sonix-player/tools/Dockerfile`.
- WavPack 5.6.0 is only published as `.tar.xz` now; a download that fails
  leaves no empty file behind any more (an empty one broke every later run).
- The first build takes about an hour, most of it the toolchain; after that
  `make target` takes a couple of minutes.

### Flashing

1. Copy `r1.upt` to the **root of the microSD card** of a HiBy R1. Never use it
   on another player.
2. Insert the SD card into the player.
3. Start the update:
   - **from the stock firmware** - use its firmware update from the microSD
     card.
   - **from Sonix Player** - Settings > System > Update firmware > From SD
     card. *Via internet* downloads the right image from the latest release by
     itself.
4. Let it flash - it will say "Upgrading..." then "Succeeded" and reboot by itself.

> It is recommended to **charge above 30%** first. 

**What happens during the update.** "From SD card" in Sonix does not flash
anything itself: it puts the screen out, stops playback, releases the card
and reboots into HiBy's recovery system, which shows "Upgrading...", writes
the image and reboots. The image carries only the kernel and the rootfs, so
the recovery partition is never touched and a failed flash can always be
redone. The "Upgrading..." screen does not move while it writes.

**If it looks stuck.** A good update takes about a minute: "Upgrading...",
"Succeeded", reboot. One that runs for many minutes, reboots and comes back to
"Upgrading..." is a loop: the updater rejects the image or the new system does
not start, and the player keeps booting into the updater. Do not keep letting
it run. Recover it with an image known to work (a Sonix release, or the stock
firmware):

1. Put the good `.upt` on the root of the card as `r1.upt`, the only `.upt`.
2. Hold the power key for a long time (30 seconds or more).
3. Then hold **Volume Up + Power** together, for up to a minute, until the HIBY
   logo shows: that starts the updater, which flashes the card's `r1.upt`.

The player can look completely dead after a loop (no screen, no LED, nothing
on USB, even on a charger): the long presses above still bring it back. If
they do not, the X1600's USB boot mode is the last resort: hold **Next track**
while plugging in USB (it shows up as "Ingenic USB Boot Device", `A108:EAEF`),
then flash a recovery image with Ingenic's Cloner (Windows or Ubuntu), as in
[hiby_os_crack's unbrick guide](https://github.com/hiby-modding/hiby_os_crack/blob/main/guides/UNBRICKING.md).

> [!Warning]
> **Do not build from HiBy's v2.0 stock firmware**; both packing scripts refuse it. The first Sonix Pivot image
> (2026-12-17) was packed from the R1 firmware on HiBy's website at the time,
> which is v2.0 (it carries `ota_v0/ota_compatibility.in`, which older
> firmware and the Sonix releases do not). v2.0 came with a new bootloader and
> possibly hardware changes, and Sonix's kernel and start scripts predate it.
> The image looped in the updater for half an hour and left the player looking
> dead until the Volume Up + Power recovery above. Pack from the stock
> firmware the Sonix releases are built from.

**Recovery from a failed flash:** If something goes wrong, you can always restore by flashing the original stock firmware from HiBy's website using the same procedure.


## Generated files

A few files in the tree are produced by a script and committed, so an ordinary
build needs no Python at all. Re-run the script only when its input changes.

| generated | from | script |
|---|---|---|
| `src/gui/shell/icons.c`, `icons.h` | `assets/icons/*.svg`, `*.png` | `tools/svg_to_lvgl.py` |
| `src/system/net/webpage.h` | `web/index.html`, `web/icons`, `web/img` | `tools/web_to_c.py` |
| `src/system/device/tzrules.c` | the system's tzdata (`/usr/share/zoneinfo`) | `tools/tz_rules.py` |
| `ZAP_POINTS` in `src/system/device/chargescreen.c` | `assets/icons/zap-device-off.svg` | `tools/charge_zap.py` prints the table, to paste in |
| `src/system/input/jpdict_data.c`, `jpdict_data.h` | the default dictionary of `lv_ime_jp_lite.c` | `tools/gen_jpdict.py` |

```bash
pip install cairosvg pillow
python3 tools/svg_to_lvgl.py

python3 tools/web_to_c.py

python3 tools/tz_rules.py > src/system/device/tzrules.c

python3 tools/charge_zap.py

python3 tools/gen_jpdict.py path/to/lv_ime_jp_lite.c
```

The Japanese dictionary is the default one of `lv_ime_jp_lite.c`
(https://github.com/fukuen/lvgl, a fork of LVGL with the Japanese IME added), which
includes SKK-JISYO.S (https://github.com/skk-dev). The notices at the top of
`lv_ime_jp_lite.c`, which give both under the GNU General Public License version 3,
are copied into `jpdict_data.c` as they are, and the script records the exact
upstream there.


## Source code tree

```
sonix-player/
│
├── .github/                         the issue forms, and the workflow that checks bug reports for a log
│
├── sonix-packer/
│   ├── assets/
│   │   └── R1/                      the R1 overlay
│   │       ├── etc/                 boot logos (480x800), start scripts, D-Bus policy, cert.pem
│   │       ├── module_driver/       the open-source modules, cst8xx_touch.ko among them; cst8xx_touch.sh for two fingers
│   │       └── usr/                 bluealsa 4.3.1, resources required by Sonix Player
│   │                                
│   ├── kernel/                      xImage-R1, from hiby-custom-kernel
│   └── sonix_firmware_packer.sh     
│
│
├── sonix-player/                    
│   ├── assets/                      
│   │   ├── gui/                     some of the .png assets the UI loads at runtime - the rest are inside the binary.
│   │   ├── fonts/                   the faces: default, bold, Japanese, Korean (Hangul from Pretendard, OFL), Thai, Arabic, light-*
│   │   └── icons/                   177 SVGs and PNGs, baked into src/gui/shell/icons.c
│   │   
│   │
│   ├── launcher/                    sonix_launch.c: runs the player, reboots when it exits
│   │
│   ├── rockboxdev/                  builds the MIPS cross toolchain, first `make target` only
│   │   ├── toolchain-patches/       three patches gcc and binutils needed on a modern host
│   │   └── rockboxdev.sh
│   │
│   ├── src/
│   │   ├── gb/                      Gearboy, upstream with one small change
│   │   │   ├── core/                78 files: the emulator itself
│   │   │   └── miniz/               reads a ROM straight out of a .zip
│   │   │
│   │   ├── gui/                     
│   │   │   ├── audio/               EQ, PEQ, AutoEq, MSEB, the DAC page and the metronome
│   │   │   ├── bluetooth/           pairing, codec, AirPods, receiver mode
│   │   │   ├── ebook/               EPUB reader: pages, shelf, bar, bookmarks, themes
│   │   │   ├── fonts/               the lv_font_t objects FreeType fills in at startup
│   │   │   ├── gearboy/             game list, screen and button pad
│   │   │   ├── library/             browser, media lists, playlists, search, audiobooks, library scan,
│   │   │   │                        file manager, picture and text viewer
│   │   │   ├── nowplaying/          player screen, cover art, cassette, queue, chapters,
│   │   │   │                        lyrics search
│   │   │   ├── settings/            20 pages, one file each
│   │   │   ├── shell/               39 files: theme, screen switcher, status bar, control centre,
│   │   │   │                        keyboard, popups, toasts, settings rows, first start, icons.c
│   │   │   ├── streaming/           podcast and radio pages, OPML import
│   │   │   └── wireless/            Wi-Fi, file transfer, AirPlay, DLNA, SonixLink
│   │   │
│   │   ├── system/                  
│   │   │   ├── audio/               ALSA, volume, filter chain, USB audio, headset
│   │   │   ├── bluetooth/           the whole stack, run by the player and not by the firmware
│   │   │   ├── core/                config, language, logging, paths, utils
│   │   │   ├── db/                  SQLite
│   │   │   ├── decode/              one file per format, plus the dispatcher and CUE handling
│   │   │   ├── device/              power, screen, buttons, USB, storage, ADB, firmware and online
│   │   │   │                        updates, LED, clock and time zones, boot logo, charging screen
│   │   │   ├── ebook/               EPUB parsing: zip, XML, XHTML, CSS, OPF, arenas
│   │   │   ├── gearboy/             the emulator's glue: input, ROM database, save states
│   │   │   ├── image/               JPEG and PNG decoder
│   │   │   ├── input/               key mapping, keyboard layouts, Japanese kana and kanji input
│   │   │   ├── lastfm/              scrobbling
│   │   │   ├── library/             index, tag reading, cover art, playlists, audiobooks, lyrics and
│   │   │   │                        LRCLIB, artist photos and biographies, downloading all that is missing, play counts
│   │   │   ├── net/                 HTTP, TLS, HLS, mDNS, transfer page
│   │   │   ├── playback/            queue, mixes, play history, device state, audiobooks, sleep timers
│   │   │   ├── remote/              AirPlay, DLNA, SonixLink
│   │   │   └── streaming/           radio and podcast clients, downloads, OPML, caches
│   │   │
│   │   └── main.c                   entry point: display, input, and the startup order
│   │
│   ├── tools/                       generators, seal_streamkeys.py, the multitouch patches for the stock
│   │                                touch drivers, and system-libs/, the build of the system libraries
│   │                                in the assets
│   │
│   ├── web/                         Wi-Fi transfer page, source of src/system/net/webpage.h
│   │   ├── icons/                   26 Lucide glyphs, inlined as <symbol>
│   │   ├── img/                     favicon-web.png
│   │   └── index.html               the template
│   │
│   ├── generate_compile_commands.py 
│   ├── lv_conf.h                    
│   └── Makefile                     
│
├── FEATURES.md                      
├── LICENSE                          
├── PATCHES.md                       
└── README.md
```



## Special thanks to:
[@Tartarus6](https://github.com/Tartarus6)

[@noisetta](https://github.com/noisetta)

[@endgame47](https://github.com/endgame47)

[@hkhrithik007](https://github.com/hkhrithik007)

and all the members of this fantastic community!!
