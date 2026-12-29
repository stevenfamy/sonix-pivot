# Metro Now Playing — design (short)

Branch: `metro-home`. Follows `2026-12-28-metro-lists-design.md`.

## Why

Home and the music lists have the Zune look; Now Playing, the page seen most,
still has the standard Sonix one.

## Goals

- In Metro, Now Playing looks like funeOS's, the closest thing to the Zune HD on
  this hardware ([its screenshot](https://github.com/seilent/funeos/blob/main/media/nowplaying.png)).
- Everything the page does now still works, in the same or an obvious place.

## Non-goals

- Lyrics text style, the visualisers, Cover Flow, the ⋮ menu's own look, the
  queue and details pages.
- Live radio. It keeps today's page with the globe.
- Animated entrances. They can come later.

## Anti-goals

- Any change to Dark, Light or SimpleDark.
- More work for the processor while music plays with nothing moving on screen.

## Approaches

Look. The first version was drawn from memory: an oversized artist name off
the top edge and plain buttons at the bottom. Steven tried it and found it unlike a Zune.
The second was drawn from funeOS's own screenshots:

- **A. Like funeOS (picked by Steven).** Play, skip and volume appear on a tap.
  One more tap to pause, and by far the closest look.
- B. The same with play and skip always at the bottom. Fewer upcoming songs,
  the other buttons beside the cover, less like the original.

Building it:

- **A fourth arrangement in `player.c` that moves the existing pieces
  (picked).** Waveform and Alternative already work like this, so seeking,
  lyrics, books and podcasts keep their code.
- A separate Metro player page. Rejected: it would repeat most of 5,900 lines.

## When it shows

Metro theme with the arrangement set to Standard, for anything but live radio.
Waveform and Alternative still show when chosen, so there is no new setting.
Switching theme or arrangement changes the page straight away.

## The page (480x800, status bar hidden)

From top to bottom:

1. **Back**: an arrow in a thick white ring, cut by the top left corner.
   **Clock, play or pause sign, battery** on the right.
2. **Artist** in bold, then **album**, both in capitals, 44px Selawik, the album
   a little dimmer. A tap on the artist opens it, as now. Too long scrolls.
3. **Cover**, about 320px, left edge level with the list rows (29px), sharp
   corners. **Lyrics** in a ring beside its foot, dim when the song has none.
4. **Progress**: a thin white line exactly as wide as the cover, no knob until
   touched. Under its ends: time played, and time left as "-1:50".
5. **Song title**, 44px Selawik in its own upper and lower case.
6. **The next three songs**, small and faded. A tap opens the queue.
7. **Shuffle, repeat, heart** in white rings. Dim is off.

Behind it all is the artist's photo, darkened, as on funeOS; the blurred cover
the Alternative arrangement uses until it is found or where there is none; black
when there is no cover either. The photo is, in this order: `artist.jpg`,
`.jpeg` or `.png` beside the track or in the two folders above it; the one kept
in `.local/artists`; with Wi-Fi up, Deezer's, asked for by the artist's name
alone and only taken when the name is the same (case, accents, signs and a
leading "the" aside). Deezer files many artists under a Latin name (周杰倫 is
"Jay Chou"), so for one in another script and with no match MusicBrainz is asked
for the artist's other names, and Deezer's same answer is read again with those.
MusicBrainz is often busy: it is tried for about half a minute, not longer than
the song is on, and otherwise again with the next song.
That Deezer has none is remembered for 30 days. Music only,
not podcasts, audiobooks or streams. On by default, off in music > settings >
Now Playing.

**A tap on the cover, or on any empty place,** darkens the page and brings the
controls out from the middle to all of the screen, as funeOS does (Steven's photos
and video of it on his R1): play or pause in a large ring, previous and next
beside it, plus above with the volume in large figures next to it, minus below.
At the foot: format, queue position, artist, title and the ⋮ menu. They go 4
seconds after the last touch, or on a tap beside them. Holding plus or minus
repeats, and the volume keys change the figures while they are up.

**Swiping the cover** changes song, also as in funeOS: left for the next, right
for the one before, the sleeve going out and the new one coming in. So the page
is put away with the ring, or by swiping right anywhere but on the cover. On
podcasts and audiobooks, where next is a jump in seconds, the cover puts the
page away as everywhere else.

**Holding the cover** opens the ⋮ menu straight away.

Shuffle and repeat are two buttons over the same five modes the single button
cycles elsewhere: shuffle turns shuffling on and off and leaves repeating as it
is; repeat goes off, all, one, or off and all while shuffling.

## Choosing the artist photo

Asked for because the photo is sometimes wrong or bad. Asking Deezer again brings
the same picture, since it has one of each artist, so the menu's "artist photo"
opens a page to choose on: two columns of small pictures, the one in use framed
in the accent, "no photo" last. In order: the user's own, Deezer's of the best
known artist of that name, TheAudioDB's, and Deezer's of the namesakes.
TheAudioDB is asked under the name Deezer has, which finds those tagged in
Japanese or Chinese.

A tap downloads the picture, sees that it can be decoded, keeps it as the
artist's photo and goes back to the player. What was chosen is kept beside it, as
`.choice`, and comes before everything else, the user's own included; choosing
the user's own takes the choice away again. With Wi-Fi off the page offers to
switch it on, as the lyrics do.

## Details

A page with two words like the settings, in place of one long card: song (title,
artist, album, album artist, genre, year, track, disc) and file (format, bitrate,
ReplayGain, size, place on the card). Names in grey over their values, which are
as the file has them. Picked over one long page with the cover on top.

## Special cases

- **No cover:** the same square with the note, book or microphone icon.
- **No artist or album:** that line is left empty and nothing else moves. An
  album named like its artist is not written twice.
- **Japanese, Korean and other letters Selawik lacks:** the normal interface
  font at about the same size.
- **Lyrics:** the lyrics ring, or swiping left beside the cover, brings the words
  in over everything but the back ring and the bottom row. Swipe right to return.
  A tap on a timed line plays from there, as now.
- **Podcast:** show name as the artist; speed in shuffle's place, no repeat; the
  heart follows the show; second-jump buttons as now; ⋮ opens the episodes.
- **Audiobook:** author as the artist, speed, no heart and no next songs;
  chapters under ⋮.
- **Status bar always on:** the ring is smaller and whole, below the bar, the
  page's own clock and battery go, and the cover shrinks to make room.
- **Cover accent option:** colours the progress line, as in Standard.

## Left to the builder

Exact positions and sizes within the above, and which arrangement code is
shared with Alternative.

## Checks

- Simulator screenshots: song, long names, Japanese, no cover, podcast,
  audiobook, radio, lyrics in and out, status bar on, theme and arrangement
  switched while open.
- Dark, Light and SimpleDark, in all three arrangements, pixel-identical to
  before.
- R1 build, fresh review, then `r1.upt` for a test on the device.
