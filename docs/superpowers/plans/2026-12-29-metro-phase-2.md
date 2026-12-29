# Metro phase 2: Metro only, and the lock screen, status bar, back ring, Home and Last.fm

Status: approved on 2026-12-29 but for Last.fm, which waits. Design and plan in one.

**Goal:** the seven changes Steven asked for on 2026-12-29, after two photos of
funeOS on his R1 (its lock screen and its Now Playing). The two removals, his 6 and
7, come first: everything after them is then built and checked once, not per theme.

**Rules for all of it**

- One commit per part, in the order below. One `r1.upt` at the end.
- No new setting.
- After parts 1 and 2, every Metro screen is pixel-identical to the build before,
  but for the settings pages and the cassette's way in. What is removed must not
  change what stays.

## 1. Only the cassette (his 7)

- Ribbons, Lines and their options go: sharp and soft ribbons, anti-alias,
  sparks, tunnel, speed and music response.
- The entry in the song's menu is called Cassette and opens it straight away. Its
  gear keeps the two options that are the cassette's: blurred cover, and hiding
  the label's text.
- With them goes what listened to the music for them (`visualiser_audio.c`, the
  hooks in `audio.c`, the paced display mode in `main.c`). The cassette never
  used it: its reels follow the song's position.
- A device that had Ribbons or Lines chosen opens the cassette.

Files: `nowplaying/visualiser.c`, `trackmenu.c`, `audio/visualiser_audio.*`,
`audio.c`, `main.c`, `power.c/.h`, `tools/test-visualiser-audio.sh` and its test.

## 2. Only Metro (his 6)

Gone: the Dark, Light and SimpleDark palettes, the tile Home, the round-button quick
panel, the old list rows, SimpleDark's second icon set, the light pictures.
A device on any other theme starts in Metro.

Settings that go, because they choose between looks that are gone or do nothing with
the new status bar:

| Page | Setting | Why |
|---|---|---|
| Appearance | Theme | one left |
| Appearance | Clock position | the bar's order is fixed |
| Appearance | Battery percentage | always the number, no drawing |
| Appearance | Status bar always on | the bar is always on in Now Playing |
| Appearance | Dynamic tint | black takes no tint; only cards would change |
| Now Playing | Arrangement: Waveform and Alternative | Metro's page replaces them |

Settings that stay, because they still do something: accent colour, text size,
rounded corners, boot logo, cover accent, artist photos, and everything about
sound, library, playback and power.

- Live radio keeps the plain player page with the globe. Metro's page was never
  drawn for it, so that one arrangement stays in the code, for radio only.
- More, Wireless, Streaming and the other tile pages stay as they are in Metro
  today.
- The words of removed settings leave the 12 language files of both players.
- README and FEATURES: Metro is the look, not one of four. Pictures of ribbons and
  lines go. Every credit to Joseph Malam and Tartarus6 stays, for
  work that is removed as well.

Files: `shell/theme.c/.h`, `main_menu.c`, `gridpage.c`, `quickpanel.c`, `topbar.c`,
`metrohome.c`, `pageflip.c`, `icons.c/.h`, `library/medialist.c`, `musicpivot.c`,
`streaming/radiopage.c`, `nowplaying/player.c`, `audio/waveform.*`,
`settings/appearance.c`, `musicsettings.c`, `musictiles.c`, `remap.c`.

## 3. Status bar (his 3)

Now: volume, headphones, play sign, library check and SonixLink on the left, clock
in the middle, Bluetooth, Wi-Fi, percentage and a battery drawing on the right.

Then, all at the right edge, white, nothing on the left:

    4:40  wifi  bluetooth  play/pause  74%

- Wi-Fi and Bluetooth only while switched on, faded until connected, as now.
  Play or pause only with something loaded. AirPlay keeps its own sign there.
- While charging, a small bolt before the percentage.
- Gone: volume (the volume keys still bring up the figure), headphone sign, library
  check, SonixLink logo, the battery drawing.
- Now Playing shows this same bar in place of its own clock, sign and battery, so
  Wi-Fi and Bluetooth appear there too. The small back ring made for "Status bar
  always on" goes.
- Pulling the bar down still opens the quick panel, anywhere along it.

Files: `shell/topbar.c`, `nowplaying/player.c` (drop `zune_status` and what `bar_always` does to
`zune_places()`).

## 4. Back ring on every page (his 4)

Now Playing already has funeOS's ring at funeOS's size (134px, cut by the top
left corner). Every other page has a small chevron. They get the same ring.

- It fits because part 3 empties the left of the bar. The ring reaches 107px
  down and 120px across, so page contents stay where they are and only titles
  move about 45px right.
- One shared button (`switcher.c`) draws it everywhere, so pages do not change
  one by one. Titles made by `settingsrow_title()` move in one place; pages that
  place their own title are found and checked one at a time.
- Not on Home, and not on the music page: its big heading is the way back.
- A pull down that starts on the ring still opens the quick panel. The
  page-turn picture and the swipe back carry the ring with the page.

Files: `shell/switcher.c`, `shell/settingsrow.c`, `shell/pageflip.c`, then pages
with a title of their own (`medialist.c`, `browser.c`, `search.c`, `radiopage.c`,
`podcastpage.c`, `wifisettings.c`, `btsettings.c` and the like).

## 5. Audiobooks into "more" (his 5)

- Home becomes music, stats, wireless, more, settings, all at the large size.
  Audiobooks is a tile in More.
- Once, on the first start of this version, for an order already saved on the
  device too. After that, More > rearrange can bring it back and it stays.

Files: `shell/morepage.c` (`default_home`), `shell/tileorder.c`.

## 6. Lock screen (his 2)

This replaces the look of today's screensaver. It shows when Settings has
Screensaver on, as now, and a swipe up still unlocks.

    +--------------------------+
    |                    4:38  |   Selawik Light, about 110px
    |                          |
    |   the artist's photo,    |
    |   full screen, not       |
    |   darkened               |
    |                          |
    |  And I wanna feel you .. |   the line being sung
    |  [cover]  Starry Eyes    |   title, large
    |           The Weeknd     |   artist
    |           Dawn FM        |   album
    +--------------------------+

- **Lyrics are possible.** The player already reads a song's lyrics as it starts
  and knows which line is being sung. The line shows for timed lyrics (`.lrc`, or
  timed ones inside the file). No lyrics, or untimed ones: no line, and nothing
  else moves.
- **Background:** the artist's photo from the same places as Now Playing (your
  own, the kept one, Deezer), at full brightness, with a dark fade behind the
  text at the bottom. No photo: the cover, filling the screen. No cover: black.
  With "Artist photos" off: the cover.
- With the screensaver set to Pictures, your picture is the background and the
  rest is the same.
- Nothing playing: photo or picture and clock only. Radio and podcasts: station or
  show in the same places, no lyric.
- The photo is 768 KB. It is made as the screen goes dark and given back on
  unlocking, as the Pictures option does now. No memory: the cover.
- The lyric line is looked at four times a second, only while the lock screen is lit
  and the song has timed words. Nothing runs with the screen dark.

Files: `settings/screensaver.c`, `nowplaying/artistphoto.c/.h` (a second, undimmed
request that does not cancel the player's), `nowplaying/cover.c` (undimmed fill),
`nowplaying/player.c/.h` (`bool player_lyric_now(char *out, size_t size)`),
`fonts/fonts.c` (clock size).

## 7. Last.fm (his 1) -- ON HOLD

Steven put this on hold on 2026-12-29: Last.fm now asks for a paid Pro subscription to
create and use an API key (seen on last.fm/api/account/create that day). Not built in
this phase; what follows is kept for when it is picked up again. The code and its
settings row stay as they are.

It was never removed: the code is in this repository and running, but it needs
an API key and our build has none, so its page says "Unavailable". Our version also
wants the Last.fm password typed on the player. Upstream (Tartarus6) replaced
that in December with a QR code: scan it, approve on the phone, press Done.

- Bring over upstream's QR sign-in (merge `0e1a683`). Tried in a scratch copy:
  the engine merges cleanly, two settings files need a small fix by hand.
- Keep our own play counting, which the stats page uses. Upstream's newer play
  counting and ListenBrainz stay out.
- Its new words go into our 12 languages, for both players.
- Plays without Wi-Fi wait on the card and are sent later, as now.
- README: how to add the key, and the last mentions of Tidal and Qobuz go.

**Needed from Steven:** Last.fm Pro and an API account at last.fm/api/account/create. The key
and secret go into `sonix-player/streaming-keys.ini`, which git ignores; he
types them in himself. `tools/seal_streamkeys.py` then seals them into the image.
Everything else can be built and tested first.

## Checks

- Test first for what has logic: the one-time Home move and which lyric line shows.
- Simulator: every page with the ring, long titles, 480x720, six languages; the
  lock screen with photo, cover only, nothing, Pictures, radio, podcast, long
  names, Japanese, timed, untimed and no lyrics, and a song change while locked.
- Status bar with Wi-Fi and Bluetooth on, off and connecting, charging, AirPlay.
- Last.fm against a pretend server in the simulator: code shown, approved, refused,
  expired, no Wi-Fi, plays kept and sent.
- After parts 1 and 2: Metro screens identical to the build before them, and a start
  with each old theme, arrangement and visualiser saved in the settings file.
- Radio, podcasts, books and AirPlay in the player once the other arrangements are out.
- Random taps on the memory-checked build. A fresh review of the whole change.
- R1 build and `r1.upt`. On the device: ring size under a thumb, the lock screen
  photo on waking, one real scrobble.

## Most likely to go wrong

- The player's arrangements share pieces: taking two out breaks the one for radio, or
  Metro's own, which is built on Alternative's blurred background.
- A setting saved by an older version, for something that is gone.
- A page that places its own title runs under the ring.
- Waking before the photo is ready: the cover shows first, and nothing jumps.
- A song change while locked frees a picture still on screen.
- The ring and the bar's pull-down share the same corner.
- An order of Home tiles Steven made himself is lost by the one-time move.

## Not included, worth a thought

SimpleDark's one-colour icons would suit Metro's black pages better than the coloured
tiles More shows now. They go with the theme as asked. Using them in More instead
is a small change, if Steven wants it.
