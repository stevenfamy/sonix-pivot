# Metro music lists — design (short)

Branch: `metro-home`. Follows `2026-12-17-metro-home-design.md`.

## Why

The home screen has the Zune HD look; tapping `music` drops back to the tile
page and the grey card lists. This carries the look into the pages used most.

## Goals

- In Metro, `music` opens straight into a list, with the section names as a
  pivot across the top. Tapping a name changes the list.
- Every list drawn by `medialist.c` gets Metro rows: black, no cards, large
  light names. That includes the lists opened from them (an artist's albums, an
  album's tracks) and playlists' contents.
- Metro becomes black on every page, so going from home to a list to Settings
  does not switch between black and grey.

## Non-goals

- Now Playing, page transitions.
- Restyling the Playlists page, the folder browser, Cover Flow, Search or
  Settings beyond the black background they get from the palette.
- Remembering a scroll position per section. As today, each list screen
  remembers only the last list it showed.

## Anti-goals

- Any change to how Dark, Light or SimpleDark look or behave.
- Losing anything the lists do now: A–Z strip, long-press selection, sorting,
  the ⋮ menu, reordering a playlist, the album grid, covers, swipe gestures.

## Approaches

- **A. Pivot, straight to the list (picked by Steven).** One tap to a list, the
  real Zune layout. More work: the lists live on two screens (names and tracks)
  that have to act as one page.
- B. A page of large words like home, then the list. Less work, but keeps the
  extra tap.

For how the rows change:

- **Restyle `medialist.c`'s existing rows by theme (picked).** The behaviour
  under the anti-goals stays because it is the same code.
- A separate Metro list. Rejected: it would have to repeat about 6,000 lines of
  behaviour.

## Design

### Palette

- `theme.c` gets a Metro palette: the dark one with a black page and status bar
  and near-black cards. The home screen's own black status bar override goes,
  since the bar is already black.

### Opening music

- `music_open()` replaces direct switches to `music_screen` (the `music` tile on
  home and More, and the end of a library scan).
- In Metro it opens the section used last, saved in the config by its tile id.
  If that one is now hidden, it opens the first visible section that is a list.
- It still shows the tile page in the other themes, and in Metro when there is
  no card, nothing is indexed (the scan button lives there), or no list section
  is visible.

### Pivot

- New `src/gui/library/musicpivot.c/.h`: a strip of lowercase words, Selawik
  Light 60px, under the row with the back chevron and corner buttons. The current
  section is white and scrolled to the left edge; the others are grey.
- Words are the visible Music tiles in the user's own order. All tracks, albums,
  artists, album artists, genres, years, favourites and most played change the
  list in place. Playlists, browse and Cover Flow open their pages, and back
  returns to the pivot.
- `settings` is the last word and opens music settings. Search is a corner
  button. Both are on the tile page today, which Metro no longer shows.
- The strip shows only on those eight top-level lists. A list opened from one
  shows its name as the heading, in Selawik Light 32px, cut with dots.
- Changing section is not a step: back from any section goes where `music` was
  opened from. It uses the lists' existing "replace" path (`open_replacing`,
  `switch_screen_no_history`), and clears the target screen's own back steps.
- Sections change by tapping a word; the strip slides under a finger. A swipe on
  the list still opens the player or goes back.
- While rows are being selected, taps on the strip do nothing, so a selection is
  not lost by accident.

### Rows (Metro only)

- Transparent, no rounded card; pressed shows a dark grey fill.
- Name in Selawik Light 32px, second line 18px grey. Letters Selawik lacks fall
  back to the interface font, as on home.
- No chevron on name rows. Track rows keep the ⋮ button.
- The playing row's name is in the accent colour, in place of the accent bar.
- Row height and spacing stay at 100 + 8px, so all the scroll, A–Z and drag
  positions stay valid.
- The album view with the large cover keeps its sleeve-coloured page; its rows
  become transparent like the rest.
- About five and a half rows show under the pivot, against just over six today.

## Left to the builder

Exact spacing and greys, how far the list and A–Z strip move down for the pivot,
and how the two screens share one strip.

## Testing

- A small unit test for choosing the section to open: saved, saved but hidden,
  none visible.
- Simulator screenshots with a made-up library: each kind of list in Metro.
- The same pages in Dark, Light and SimpleDark, compared before and after; they
  should match exactly.
- On the R1: scrolling smoothness, back from each section, selection, A–Z strip,
  a playlist reorder, and names in Japanese or Korean.
