# Metro home screen — design (short)

Branch: `visualiser` (Joseph's sonix-visualiser, in `stevenfamy/sonix-player`).

## Why

Steven likes the Zune HD look (as in [FuneOS](https://github.com/seilent/funeos))
but wants to keep Sonix as the core, mainly for features like the listening
stats. First step: the home screen only.

## Goals

- A fourth theme, **Metro**, in Settings → Appearance (Dark / Light / SimpleDark / Metro).
- In Metro, the home screen is a list of large lowercase words on black, each
  with a small uppercase subtitle, instead of the 2×3 card grid.
- Same items as today: the up-to-4 home tiles chosen in Settings, then `more`
  and `settings`. Tapping a word does what tapping its tile does now.
- Current album art in a strip on the left; tapping it opens Now Playing.
- Font: Selawik (open-source Segoe look-alike, OFL), light weight for the
  words. Labels Selawik can't draw (CJK, Thai, …) fall back to the default face.

## Non-goals

- The music hub (ALBUMS / ARTISTS pivot), submenus, Now Playing, status bar
  restyle. Later, separately.
- Copying FuneOS code (custom C++ renderer, different from LVGL). Look only.

## Anti-goals

- Any change to how Dark / Light / SimpleDark or the submenu grids look or behave.

## Approaches

- **A. Separate Metro view on the home screen (picked).** New file builds the
  word list beside the existing grid on `main_menu_screen`; only one is
  visible, by theme. Both are fed from the same entry list in
  `main_menu_refresh_apps()`. Grid code untouched.
- B. Word-list mode inside `gridpage.c`. Rejected: that code draws every grid
  (Music, More, …), so they'd all change or need special cases, and its
  centred icon+caption tiles don't fit left-aligned words.
- Metro as a separate "home layout" setting instead of a theme: rejected
  (Claude's call) because the later hub should switch with the whole theme.

## Design

- `THEME_MODE_METRO` added to `theme_mode_t`; uses the dark palette.
  Appearance gets a fourth choice. Persisted like the other modes.
- New `src/gui/shell/metrohome.c/.h`: builds the list on the home screen, takes
  the same `grid_entry_t` array, registers a theme refresh callback to show
  itself / hide the grid (and the reverse) when the mode changes.
- Words ~64px Selawik Light, lowercase of the translated label; subtitles
  ~16px uppercase. Fits 6 items on the R1's 480×800 without scrolling; the
  list still scrolls if a larger text size makes it overflow.
- Subtitles:
  - music → names of the first enabled Music tiles (`music_tile_order`)
  - stats → this week's listening time (`library_stats_read(STATS_WEEK, …)`,
    read on a background thread, refreshed when the home screen is shown)
  - more → names of the first enabled More tiles (`app_tile_order`)
  - others → static text or none
- Left strip: `player_cover_image()` thumbnail, updated via
  `player_cover_revision()`; hidden when nothing is loaded.
- Font: `selawik-light.ttf` (+ OFL text) added to the device font folder,
  opened lazily like the stopwatch font, with the default face as fallback.

## Left to the builder

Exact sizes, spacing and left-strip width; which non-music items get a live
subtitle; how Now Playing is opened (whatever the existing player sheet uses).

## Testing

The host simulator links ALSA, so it likely won't build on macOS; check on
the R1. Switch themes back and forth and confirm the other three are unchanged.
