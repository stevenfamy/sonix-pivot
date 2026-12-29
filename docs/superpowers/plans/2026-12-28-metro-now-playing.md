# Metro Now Playing Implementation Plan

**Goal:** a funeOS-style Now Playing page in Metro with the layout set to Standard.

**Architecture:** a variant of the Studio ("Alternative") arrangement in `player.c`. `layout_studio_now` is true for it as well, so the blurred full-screen background, the cover decoded at the drawn size and the lyrics slide are shared; `layout_zune_now` picks its own geometry, type and controls. Shared widgets are moved, never copied. The controls block (`player_menu`) is hidden, and the page has three layers of its own: `zune_page` (goes aside for the lyrics), `zune_foot` (stays) and `zune_ctl` (the controls that come up on a tap).

**Spec:** `docs/superpowers/specs/2026-12-28-metro-now-playing-design.md`

## Constraints

- Dark, Light, SimpleDark: pixel-identical in all three arrangements.
- Every style put on a shared widget is taken off again when the arrangement goes.
- No new setting. One new translation key, `player_volume`.

## Tasks

1. **Text and fonts.** `metro_lower` / `metro_upper` map accented Latin-1 letters and never split one. `fonts_metro_name/caption/number()`: Selawik Regular and Bold 44px, Bold 22px, Light 150px.
2. **Shuffle and repeat apart.** `playlist_mode_shuffle_toggled()` and `playlist_mode_repeat_next()` over the five modes, test first.
3. **The page.** `zune_places()`, `zune_place()`, `zune_put()`, `zune_take_back()`; next songs, clock, play state and battery refreshed only when they change; the ring replaces the shared chevron (`back_btn_player_draws_own()`).
4. **The controls.** `zune_ctl_show()`, a 4 second timer, `input_volume_step()`, and `player_shows_volume()` so the volume bar stays away while the figures are up.
5. **Cover swipe.** `zune_swipe_cb()`; presses that start on the cover are kept from the page and lyrics drags.
6. **Checks.** As in the spec.

## Review focus

- The artist label holds capitals here: tapping it must look up the real name.
- Switching theme, arrangement or the status bar with a track loaded.
- A track change song -> podcast -> book -> radio -> song, with lyrics or controls up.
- No track loaded, no cover, no artist, no album; a queue of one.
