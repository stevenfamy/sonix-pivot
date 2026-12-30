# Metro settings

Status: approved (design B, chosen from three drawings)

## Why

Settings is the last big part of the player that still looks like the old
one: rounded grey cards, chevrons, round switches and sliders, a small title.
Home, music, Stats, Now Playing, the lock screen and the panel are all flat
black pages with light type.

## What it is

**One settings page, two words.** The heading "settings" is the way back, as
on the music page and Stats. Under it stand *system* and *music*; a swipe or a
tap changes between them. Settings on Home opens *system*; the word at the end
of the music strip, and the player's menu, open *music*. Going back leads to
wherever the page was opened from, whichever word is showing.

- **system**: plain names, each with a small grey line saying what is inside
  or how it is set. No groups.
- **music**: one scrolling list in its six groups, the group names in the
  accent colour. A row that leads to something that can be off says "on" or
  "off" under its name (it was a green chevron).

**Flat rows everywhere.** `settingsrow.c` draws the rows of some 77 pages, so
the look changes there once:

- no card, no chevron; the name in 32 px light type, 24 px when it is too long
  for one line, wrapping if it still is;
- the value under the name in grey, not beside it; values and notes in 24 px
  light type, 26 px with large text;
- a square outlined switch with a bar for a knob, filled with the accent when
  on, and "on" or "off" under the name;
- a thin square slider with a bar for a knob;
- choices are words, the chosen one lit, instead of pills;
- in a list of choices, a white tick on the one in use;
- names and titles in lowercase. Names that are somebody's own (a preset, a
  network, a file) are left as they are.

Option pages keep the back ring and get their title in the same light type.
Pages under Settings that drew a card of their own use the shared row shell.

## Approaches

- A, groups as words (*personal, controls, device*): short lists, but two
  separate settings pages and six words to swipe through for music.
- **B, system and music as the two words: chosen.** One place for both.
- C, only the rows change: least work, but the pages keep the small title.

## Calls made while building

- The two words stay two screens. Every place that opens, refreshes or guards
  one of them keeps working, and changing the word swaps the screen without
  touching the history.
- The swipe is the one from Stats, moved to `pivothead.c` for both.
- Lowercase and languages: a language change finds a label's tag from its
  text. Labels lowered here carry a mark, and `lang.c` matches those without
  regard to case.
- The lines under the system names are built from words that are already
  translated; no new tags.
- Lowercase covers the alphabets of every language on the player: Latin with
  its accents, Czech and Polish letters, and Cyrillic. The capital of a unit
  (500mA) stays.
- Date and time: the two tabs became one switch, *automatic*, with the wheels
  under it, dimmed while it is on.
- Lists outside settings that draw their own cards (podcasts, audiobooks,
  files) are not part of this.

## Pop-ups

Added on request after the settings: menus, questions and notices in the same
look. `dialog.c` holds it, and every pop-up is built from it.

- A menu is a column of separate flat blocks in the grey of the quick panel's
  tiles, a small gap between them, light lowercase text. Where the menu is a
  choice, the chosen block is filled in the accent colour; no ticks.
- A question or a notice is a flat band across the full width over the dimmed
  page: a light lowercase title, grey text, all at the left, and square buttons
  sharing the width, the one that goes ahead in the accent colour.
- The volume bar, the power-off sliders, the ebook reader's menu, the game menu,
  text fields and buttons on full pages (scan, first start, podcasts) lost their
  rounded corners with it. The keys of the keyboard keep their colours.

## Wireless

Added on request after the pop-ups, from a mockup: the page of six tiles, each
leading to a page of its own, became one page like the settings.

- The heading "wireless" is the way back, and wi-fi, bluetooth, airplay,
  transfer, sonixlink and dlna are the words under it. `wireless.c` holds the
  heading; each word keeps its own screen and file.
- Buttons stand beside the heading: search on wi-fi; search, receiver and audio
  options on bluetooth. So the heading is smaller than that of the settings, and
  the same size on all six.
- A network or device is its name with its state in grey under it, the one in use
  in the accent colour. The large pictures on airplay, sonixlink and dlna are gone.
- While files are being shared, changing the word asks first, as going back does,
  since leaving transfer stops it.
- Pages further in (password, network details, bluetooth audio) keep the ring.
- Holding a saved network or a paired device opened its menu and, on letting go,
  connected to it too. It only opens the menu now.

## More

A list of large words (48px, eight of them on the R1 without scrolling) in place of
the tiles, picked over flat tiles with white icons. Two words across the top: apps,
and streaming for radio and podcasts, which takes the place of the Streaming page
and of its entry; an order saved with that entry is read without it. A word with
nothing under it is left out. From Home it opens on the first word, back from an
app on the one it was left on. The arrows button stays beside the heading.

The page for the order, here and for Music, lost its coloured pictures and has lower
rows. The pictures nothing else used are out of the firmware (0.8 MB).

## Audiobooks

One page with seven words (continue, library, authors, series, finished, bookmarks,
settings) in place of four tiles, three corner buttons and five pages; picked over a
start page with the last book large. It opens on continue when a book is begun, else
on the library, and coming back from a book's page it is as it was left.

- Rows are Music's: cover, title, a grey line under it, the playing book in the
  accent colour. The line is the author, which the index had and no list showed; it is
  left out on an author's own page. A title too long for one line goes to the smaller
  type on two, since the books of a series often differ only at the end.
- There is one set of book rows. It moves between the page and the page of one author
  or series, and so do the options, between the page and a plain screen of their own.
- Holding the audiobook sleep timer in the quick panel opens that plain screen, not
  the settings word: the page may be what is under the player, or what to go back to.
- Without a card, or before the first scan, every word but settings says so. The
  panel for it, shared with Music, got the flat button.
- The pictures nothing else used are out of the firmware (0.2 MB).

## Radio and podcasts

Two pages with words in place of tabs, tiles and lists on lists; picked with "continue"
as a word of Podcasts over a block above every list.

- Radio: favourites, recent, my stations, country, language, genre. It opens on the
  favourites, else on the recent ones, else on country. The last three need the
  network and say so without it, with a way to the wi-fi settings.
- Podcasts: continue, followed, on the card, trending, settings. It opens on continue
  when an episode is begun. The episode in the player has the first row, in the accent
  colour, and a tap on it opens the player; it has no pause button of its own.
- What a search finds is on a page of its own, under what was searched for.
- One podcast's page keeps its cover and counts, with to hear, all and heard as words.
  Swiping changes them on the episodes only.
- The badges on the covers (downloaded, or copied in) are gone.
- The flat rows of Audiobooks, Radio and Podcasts are one piece, `metrolist.c`, with
  the thin bar for how far an episode has been heard.
- An answer from the network is only taken by the list that asked last: words change
  faster than it comes.
- The pictures nothing else used are out of the firmware.

## A station playing

The radio's Now Playing, Home and the lock screen; picked as "horizon" over a page like
a song's and one with the whole globe in the middle.

- Name, song, "place · live · format", and under them the top of a large globe coming up
  over the bottom edge. The format is left out where the line would scroll for it.
- One page with a song's: a station hides the sleeve, bar, clocks and songs to come, and
  the controls are the same ones. The red badge, the white disc and the grey block are gone.
- The station's logo is gone, and it is no longer downloaded: a station starts without
  waiting for it.
- The country or the pin stays amber: in the accent's blue it was lost in the sea.
- Home has a small globe where a song has its cover, and a tap on it opens the player.
- The lock screen has the same globe under the clock. A picture from the card stays.
- Only the part of the globe that shows is drawn. The night side is lighter than it was.

## Books, files, lyrics search and podcast import

The last four pages with the old cards, each picked from two or three pictures.

- **Books**: covers three across, with the words library and bookmarks. The book read
  last comes first, its name in the accent colour. All the marks are one list grouped by
  book. Covers well off the screen are let go, so a full shelf holds at most 18.
- **Files**: the folders on the way down are the words, with the whole path small under
  them. Choosing where to move or copy to is the same page and list in another mode.
  Copying, moving and deleting (`filetree.c`) run on a thread and never follow a link or
  write over anything; a copy cut short is removed. Every job is refused unless both ends
  are under the card's root. The page asks the job how far it is instead of being told, so
  the band cannot be left up.
- **Lyrics search**: "same length" and "other lengths", and then the words of the one
  tapped with an apply button. The same length means within 2 seconds, as LRCLIB has it.
- **Podcast import**: followed, found and not found. The page is its own report; following
  while the lookup still runs is fine, the rest can be followed after.

## DAC, Gearboy, metronome, stopwatch, transfer page and the player

- **DAC**: every rate offered, the one in use large in its place. One worker thread does
  the starting and stopping; the page only records what is wanted, so it never waits. A
  refused rate stays on the page as an error and is tried again every 5 seconds.
- **Gearboy**: gb, gbc and settings. A scan runs on a thread, and the list is drawn again
  the moment its result is taken over, wherever the page is: the rows point into it.
- **Metronome**: a pendulum over the beats, and a dial to drag for the tempo.
- **Stopwatch**: laps, up to 99. The digits have cells of their own, so they do not shift.
- **Transfer page**: `web/index.html`, made into `webpage.h` by `tools/web_to_c.py`. The
  firmware's own CGI programs run `rm` and `mv` through a shell and escape only a part of
  what it reads, so the page escapes the rest before it sends a name.
- **Lyrics**: the ring goes back to the album art first.
- **HI-RES**: a lossless file above 16 bits or above 48 kHz, and DSD. The bitrate has no
  say in it. The words are ours, not the Hi-Res Audio logo, which is a trademark.
