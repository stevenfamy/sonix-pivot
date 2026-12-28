# Metro music lists Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:executing-plans. Executed natively, in one session.

**Goal:** In Metro, `music` opens straight into a list with a pivot of section names, and every `medialist.c` list gets Metro rows.

**Architecture:** `medialist.c` keeps all behaviour and gains theme-dependent styling plus a flag for "this list has the pivot". A new `musicpivot.c` owns the one strip of words, which moves between the two list screens, and decides which section opens.

**Tech Stack:** C, LVGL 9, FreeType. Simulator and device builds in Docker.

**Spec:** `docs/superpowers/specs/2026-12-28-metro-lists-design.md`

## Global Constraints

- Dark, Light and SimpleDark: screenshots identical before and after.
- `ROW_HEIGHT` 100 and `ROW_GAP` 8 do not change.
- Pivot words 60px, row names 32px, second line 18px, all Selawik Light with the interface font as fallback.
- No new translation keys.

## Review Focus

- Back from a section reached by the pivot: goes to where `music` was opened from, never to another section or a stale list.
- A theme change while a list page is in the back history: rows, heading and strip all follow.
- Selecting rows, then tapping the strip: the selection stays.
- Hidden or reordered Music tiles, including all list sections hidden.
- No card or nothing indexed in Metro: the scan page still appears.

---

### Task 1: Black Metro palette

**Files:** `src/gui/shell/theme.c`, `metrohome.c/.h`, `main_menu.c`

- [ ] Add `palette_metro`: page, bar black; surface 28, pressed 51, cover 20, secondary text 153 (all grey levels); white text. Use it for `THEME_MODE_METRO` in `rebuild_active()`, and give it the accent wherever the other two get theirs.
- [ ] Remove `metrohome_style_status_bar()` and its callers.
- [ ] Metro home and settings screenshots: black, status bar black. Home otherwise unchanged.

### Task 2: Metro rows

**Files:** `src/gui/fonts/fonts.c/.h`, `src/gui/library/medialist.c`

**Produces:** `const lv_font_t *fonts_metro_row(void)` (32px, falls back to `font_ui_28`); `static void rows_style(panel_t *p)`; `static void title_fit(panel_t *p, int buttons)`, which replaces the direct `settingsrow_title_corner_slots()` calls.

- [ ] `rows_style()` sets or removes local styles by theme: transparent row, radius 0, fonts and label heights. Called after `build_panel()` and on theme refresh.
- [ ] No chevron in Metro (`row_update_selection`). The playing row's name takes the accent instead of the bar, except on a sleeve-coloured page, which keeps the bar (`row_update_playmark`).
- [ ] Screenshots of tracks, albums, artists, an album, selection, a long name, Japanese and Korean names.

### Task 3: Pivot and opening music

**Files:** create `src/gui/library/musicpivot.c/.h`; modify `medialist.c/.h`, `music.c/.h`, `morepage.c`, `libraryscan.c`, `metrotext.c/.h`, `tests/metrotext-test.c`

**Produces:**
- `int metro_pick_section(const char *saved, const char *const *ids, int count)`: index of `saved`, else 0, else -1 when `count` is 0.
- `void medialist_open_section(const char *title, library_list_t kind, bool replace)`: clears the target panel's back steps; `replace` opens without a history entry.
- `bool medialist_selecting(void)`.
- `bool musicpivot_open(bool history)`: false when the tile page should open instead.
- `void musicpivot_show(lv_obj_t *screen, gui_config_t *cfg, library_list_t kind)`, `void musicpivot_hide(lv_obj_t *screen)`, `bool musicpivot_has(library_list_t kind)`, `MUSICPIVOT_HEIGHT`.
- `void music_open(void)`, `void music_open_after_scan(void)`.

- [ ] Failing test first: saved found; saved hidden gives 0; NULL saved gives 0; no sections gives -1. Then implement.
- [ ] Strip, wired into `medialist_open_list()`: list and A–Z strip move down, heading empty, search button in the corner.
- [ ] `music` tile, More tile and end of scan go through `music_open*()`.
- [ ] Simulator walk through each Review Focus line.

### Task 4: Check and package

- [ ] Dark, Light, SimpleDark screenshots compared with the baseline: zero differing pixels.
- [ ] `tools/test-metrotext.sh`; host and target builds without new warnings.
- [ ] README and the home screenshot, if changed.
- [ ] Fresh reviewer over the whole diff; fix what matters.
- [ ] Repack `r1.upt` from `visualiser_r1.upt`.
