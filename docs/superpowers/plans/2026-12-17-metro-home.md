# Metro Home Screen Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A fourth theme, Metro, whose home screen is a Zune HD–style list of large lowercase words with uppercase subtitles and a now-playing strip.

**Architecture:** `THEME_MODE_METRO` uses the dark palette. A new `metrohome.c` builds the word list on `main_menu_screen` beside the existing grid; `main_menu.c` feeds both from one entry array and shows exactly one, by theme. Pure string formatting lives in a separate LVGL-free `metrotext.c` so it can be unit-tested on macOS.

**Tech Stack:** C, LVGL 9.6 (FreeType fonts), pthreads; tests are standalone C programs run by `tools/test-*.sh`.

**Spec:** `docs/superpowers/specs/2026-12-17-metro-home-design.md`

All paths below are relative to `sonix-player/` (the source folder inside the repo) unless they start with `../`.

## Global Constraints

- Branch `visualiser`. No changes to how Dark / Light / SimpleDark or any submenu grid look or behave.
- `THEME_MODE_METRO` is appended after `THEME_MODE_SIMPLE_DARK` (saved `[ui] theme` values 0–2 keep their meaning).
- Metro uses the dark palette; home list background is pure black.
- Font: Selawik Light (OFL), shipped as `selawik-light.ttf` + `selawik-OFL.txt`; glyphs it lacks fall back to the default face.
- Home words ~64px, lowercase of the translated label; subtitles ~18px, uppercase.
- No code copied from FuneOS.
- Only `library_stats_read()` off the UI thread (it is a heavy query); every LVGL call on the UI thread.
- No Claude/AI attribution in commits.

## Review Focus

1. **Language with non-Latin labels (Chinese, Japanese, Russian)** — words still draw (fallback face), nothing is blank; lowercase leaves non-ASCII bytes untouched. Pinned by `metro_lower` test in Task 1.
2. **Large text size on** (Appearance → Text size) — six words overflow 800px; the list must scroll, not clip. Pinned by the manual check in Task 3.
3. **No track loaded / track with no artwork** — strip hidden, no crash on NULL `player_cover_image()`. Pinned by Task 4 manual check.
4. **Switching theme Metro ↔ others while on Appearance, then going Home** — the right view shows, the other is hidden; SimpleDark grid still has its gaps/icons. Pinned by Task 2/3 manual checks.
5. **No stats yet / SD card swapped** — stats subtitle shows `0M / WEEK`, never garbage; a result from a previous card session is dropped. Pinned by `metro_listening_text(0, …)` test in Task 1 and the session check in Task 4.

## Verification limits

This Mac has no `sdl2-config`, `pkg-config` or ALSA, so `make host` / `make target` cannot run here. Task 1's test runs locally. Tasks 2–4 are compiled with `make target -j$(nproc)` (or `make host`) on Steven's Linux build machine and checked on the R1; the executor states this in each task report instead of claiming a build passed.

---

### Task 1: Metro text helpers

**Files:**
- Create: `src/gui/shell/metrotext.h`, `src/gui/shell/metrotext.c` (no LVGL include)
- Create: `tests/metrotext-test.c`, `tools/test-metrotext.sh`

**Interfaces:**
- Produces:
  - `void metro_lower(const char *in, char *out, size_t size);` ASCII A–Z lowered, every other byte copied unchanged, always NUL-terminated, truncates to `size-1`.
  - `void metro_upper(const char *in, char *out, size_t size);` same, a–z raised.
  - `void metro_join_upper(const char *const *words, int count, char *out, size_t size);` uppercased words joined by one space; truncates safely.
  - `void metro_listening_text(double seconds, const char *week_word, char *out, size_t size);` `"<H>H <M>M / <WEEK>"` when hours > 0, else `"<M>M / <WEEK>"`; minutes floor; negative treated as 0; `week_word` uppercased.

- [ ] **Step 1: Write the failing test** `tests/metrotext-test.c` (`#include "src/gui/shell/metrotext.c"`, `assert` + `strcmp`):

```c
char b[64];
metro_lower("Music", b, sizeof b);              assert(!strcmp(b, "music"));
metro_lower("Album-Interpreten", b, sizeof b);  assert(!strcmp(b, "album-interpreten"));
metro_lower("音乐", b, sizeof b);                assert(!strcmp(b, "音乐"));
metro_upper("Wi-Fi", b, sizeof b);              assert(!strcmp(b, "WI-FI"));
const char *w[] = {"All tracks", "Albums", "Artists"};
metro_join_upper(w, 3, b, sizeof b);            assert(!strcmp(b, "ALL TRACKS ALBUMS ARTISTS"));
metro_join_upper(w, 0, b, sizeof b);            assert(!strcmp(b, ""));
char s[8]; metro_join_upper(w, 3, s, sizeof s); assert(!strcmp(s, "ALL TRA"));
metro_listening_text(0, "Week", b, sizeof b);     assert(!strcmp(b, "0M / WEEK"));
metro_listening_text(59, "Week", b, sizeof b);    assert(!strcmp(b, "0M / WEEK"));
metro_listening_text(-5, "Week", b, sizeof b);    assert(!strcmp(b, "0M / WEEK"));
metro_listening_text(3600, "Week", b, sizeof b);  assert(!strcmp(b, "1H 0M / WEEK"));
metro_listening_text(45600, "Week", b, sizeof b); assert(!strcmp(b, "12H 40M / WEEK"));
puts("metrotext ok");
```

`tools/test-metrotext.sh`: `set -eu`, `cd "$(dirname "$0")/.."`, temp dir with trap, `${CC:-cc} -Wall -Wextra -I. tests/metrotext-test.c -o "$dir/test" && "$dir/test"`.

- [ ] **Step 2: Run** `sh tools/test-metrotext.sh` — expected: compile FAIL (metrotext.c missing).
- [ ] **Step 3: Implement** the four functions in `metrotext.c` per Interfaces (`snprintf` for the time text; `// ponytail: ASCII-only case mapping, accented capitals stay as-is` above `metro_lower`).
- [ ] **Step 4: Run** `sh tools/test-metrotext.sh` — expected: `metrotext ok`.
- [ ] **Step 5: Commit** `git add src/gui/shell/metrotext.* tests/metrotext-test.c tools/test-metrotext.sh && git commit -m "Add Metro text helpers"`

### Task 2: Metro theme mode, Appearance choice and Selawik font

**Files:**
- Modify: `src/gui/shell/theme.h` (enum), `src/gui/settings/appearance.c:218-220`
- Modify: `src/gui/fonts/fonts.h`, `src/gui/fonts/fonts.c` (next to `fonts_cassette_label`)
- Add: `selawik-light.ttf` + `selawik-OFL.txt` into `assets/fonts/`, `../sonix-packer/assets/R1/usr/resource/sonix/fonts/`, `../sonix-packer/assets/R3PII/usr/resource/sonix/fonts/`

**Interfaces:**
- Produces:
  - `THEME_MODE_METRO` in `theme_mode_t`, before `THEME_MODE_COUNT`.
  - `const lv_font_t *fonts_metro(bool title);` title → Selawik Light 64px, fallback chain `&font_ui_48`; subtitle → Selawik Light 18px, fallback `&font_ui_18`. Opened once, lazily (pattern of `fonts_cassette_label`: `static bool tried`, `FACE_FILES("selawik-light")`). Returns the fallback font itself when the file is missing.

- [ ] **Step 1: Get the font.** Ask Steven before downloading: Selawik release from `https://github.com/microsoft/Selawik` (light face `selawkl.ttf` and `LICENSE.txt`/OFL text). Put the download in its own empty scratch folder, check the licence is SIL OFL 1.1, copy as `selawik-light.ttf` and `selawik-OFL.txt` into the three font folders above.
- [ ] **Step 2: Add the enum value and** `theme_buttons[THEME_MODE_METRO] = make_choice(row, "Metro", THEME_MODE_METRO);` after the SimpleDark line (literal label, same as "SimpleDark"; `refresh_buttons` iterates all modes, so the button must exist).
- [ ] **Step 3: Implement `fonts_metro`** per Interfaces; declare it in `fonts.h` beside `fonts_cassette_label`.
- [ ] **Step 4: Verify.** `grep -n "THEME_MODE_METRO" src -r` shows enum + appearance; on the Linux machine `make target` builds clean. On the R1: Appearance shows four theme pills, picking Metro highlights it, survives reboot, and Dark/Light/SimpleDark still look as before (home is still the grid until Task 3 — expected).
- [ ] **Step 5: Commit** `git add -A src/gui assets/fonts ../sonix-packer/assets && git commit -m "Add Metro theme mode and Selawik font"`

### Task 3: Metro home view

**Files:**
- Create: `src/gui/shell/metrohome.h`, `src/gui/shell/metrohome.c`
- Modify: `src/gui/shell/main_menu.c`

**Interfaces:**
- Consumes: `fonts_metro()`, `THEME_MODE_METRO` (Task 2); `metro_lower`, `metro_join_upper` (Task 1); `grid_entry_t`, `switch_screen_cb`, `music_tile_order`, `app_tile_order`, `tile_order_count/at`, `tr()`.
- Produces:
  - `lv_obj_t *metrohome_build(lv_obj_t *screen, gui_config_t *cfg);` full-width container below `cfg->top_bar_height`, black bg, vertical flex column, scrollable vertically only, hidden by default.
  - `void metrohome_set_entries(lv_obj_t *view, const grid_entry_t *entries, int count);` cleans and rebuilds one row per entry.
  - `void metrohome_set_subtitle(lv_obj_t *view, const char *label_tag, const char *text);` sets the subtitle of the row whose entry label is `label_tag` (used by Task 4).

Row: a button-like `lv_obj` (no bg), with a word label (`fonts_metro(true)`, `metro_lower(tr(entry->label))`, `theme_style_text`, long mode clip) and a subtitle label (`fonts_metro(false)`, `theme_style_text_dim`). Left padding leaves a 96px strip for Task 4. Click: `switch_screen_cb` with `*entry->target`, else `entry->action()`; ignore the click when `player_sheet_drag_active() || switcher_back_drag_active()` (same guard as `gridpage.c` `action_cb`). Entries with neither are shown dimmed and do nothing.

Static subtitles on build: `music` → `metro_join_upper` of `tr()` labels of `music_tile_order` `TILE_VISIBLE` entries; `more` → same for `app_tile_order` `TILE_VISIBLE`; everything else empty (Task 4 fills `stats`).

`main_menu.c`: build `metro = metrohome_build(main_menu_screen, cfg)` after the grid; in `main_menu_refresh_apps()` also call `metrohome_set_entries(metro, entries, count)`; add `static void main_menu_apply_style(void)` that hides the grid and shows `metro` when `theme_get_mode() == THEME_MODE_METRO`, the reverse otherwise; call it at the end of `main_menu_init` and register it with `theme_register_refresh`. The music/more subtitles are recomputed in `metrohome.c` on every `LV_EVENT_SCREEN_LOADED` of the home screen, so Music/More tile changes show up the next time Home is opened.

- [ ] **Step 1: Implement** `metrohome.c/.h` per Interfaces.
- [ ] **Step 2: Wire** `main_menu.c` per above.
- [ ] **Step 3: Verify** on the Linux machine `make target` builds clean. On the R1 in Metro: six words (four home tiles + more + settings), lowercase, subtitles under music and more; each word opens what its tile opened; turn on Large text — the list scrolls to reach `settings`; switch to Chinese — words draw (fallback). Switch to SimpleDark — grid back with its gaps and icons, Metro list gone. Change home tiles in Settings — Metro list follows.
- [ ] **Step 4: Commit** `git add src/gui/shell/metrohome.* src/gui/shell/main_menu.c && git commit -m "Add Metro home screen"`

### Task 4: Live stats subtitle and now-playing strip

**Files:**
- Modify: `src/gui/shell/metrohome.c`

**Interfaces:**
- Consumes: `metro_listening_text` (Task 1); `library_stats_read`, `library_stats_session`, `STATS_WEEK`; `player_cover_image`, `player_cover_revision`, `player_set_cover_release_cb`, `player_sheet_open(true)`; `metrohome_set_subtitle` (Task 3).

Stats: on `LV_EVENT_SCREEN_LOADED` of `main_menu_screen` while in Metro, start one detached low-priority pthread (`thread_be_low_priority`) that heap-allocates a `listening_stats_t`, calls `library_stats_read(STATS_WEEK, time(NULL), …)`, and hands `seconds` + `session` back under a mutex (pattern of `statspage.c` `worker`/`tick`, lines ~575–615). A 500ms `lv_timer` picks it up on the UI thread; drop it if `session != library_stats_session()`; otherwise `metro_listening_text(seconds, tr("stats_week"), …)` → `metrohome_set_subtitle(view, "stats", …)`. Never more than one read in flight. `// ponytail: reads the full stats struct for one number; add a seconds-only query if it shows up in profiling`.

Strip: an `lv_image` 80×80 at x=8 on the first row's line, showing `player_cover_image()` scaled to fit; refreshed from the same timer when `player_cover_revision()` changes; hidden when the image is NULL; cleared in the cover-release callback before the image is freed. Tap → `player_sheet_open(true)`.

- [ ] **Step 1: Implement** the stats read + timer per above.
- [ ] **Step 2: Implement** the strip per above.
- [ ] **Step 3: Verify** on the Linux machine `make target` builds clean. On the R1 in Metro: stats subtitle shows this week's time (e.g. `12H 40M / WEEK`) and updates after listening and returning home; fresh card with no stats shows `0M / WEEK`. No track loaded → no strip; play an album → its art appears; tap → Now Playing opens; track without art → strip hidden. Leave the R1 on the home screen 10 minutes — no slowdown.
- [ ] **Step 4: Commit** `git add src/gui/shell/metrohome.c && git commit -m "Metro home: live stats and now-playing strip"`
