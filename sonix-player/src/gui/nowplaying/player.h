#ifndef PLAYER_H
#define PLAYER_H

#include "src/gui/nowplaying/cover.h"
#include "src/gui/shell/gui.h"
#include "src/system/playback/device_state.h"
#include "src/system/library/library.h"
#include "src/system/streaming/podcast.h" // podcast_feed_t

#include "lvgl/lvgl.h"

extern lv_obj_t *player_screen;

void player_init(gui_config_t *cfg);

// Start playing the given file and switch its now-playing info in the UI.
// Does not bring the player up; call player_sheet_open() separately.
void player_play_file(const char *filepath);

// Starts a mix (mix.h) with another song than the one playing, and goes to it.
void player_start_mix(library_filter_t filter, const char *value, const char *name);

// Re-reads the loaded track and repaints the now-playing UI. For callers
// that set up playback through device_state directly (queue jumps, list
// playback).
void player_refresh_now_playing(void);

// Redraws only the artist line, after "Use track artist" has been switched.
void player_refresh_artist(void);

// Reads the lyrics of `path` again, once an .lrc has been saved beside it, and
// brings their page in when it is the file playing.
void player_lyrics_reload(const char *path);

// Puts the page of words away and shows the sleeve. False when it was not up.
bool player_lyrics_close(void);

// Reapplies the lyric display preference to the loaded lines.
void player_lyrics_refresh_text(void);

// The "4/12" under the progress bar: the place in the queue as the screen shows
// it (the deal's order under shuffle) and the length. False, with both zero,
// where the screen shows nothing -- one track, a book, DLNA, a stream.
bool player_queue_position(int *position, int *count);

// Whether the page takes the sleeve's colour as its accent. Off by default;
// saved in the config.
bool player_cover_accent(void);
void player_cover_accent_set(bool on);

// Whether the Metro page has the artist's photo behind it, looked up on Deezer
// when it is not on the card (artistphoto.h). On by default; saved in the config.
bool player_artist_photos(void);
void player_artist_photos_set(bool on);

// The output the music was going to has just been unplugged -- a jack pulled
// out, a USB-C DAC removed, headphones that walked out of range. Pauses, so
// that taking the headphones off does not cost three tracks of an album, and
// so that nothing is left playing into a socket with nothing in it.
//
// Does nothing unless something is actually playing. `what` names the output
// for the log and is not shown to anyone. Callers decide whether the output
// that went away was the one in use; this only acts on the decision.
void player_output_unplugged(const char *what);

// ---------------------------------------------------------------------------
// The player as a sheet
//
// The player is not a page you navigate to but a panel that lives just off the
// right edge of the screen and is pulled across with a finger: drag left on
// the Music page and it slides in, drag right and it goes back. That only
// works if it can be drawn on top of whatever is behind it, so it is an object
// on the top layer rather than an LVGL screen.
// ---------------------------------------------------------------------------

// The hardware transport keys, dispatched here from the button threads.
void player_key_play_pause(void);
void player_key_next(void);
void player_key_prev(void);
// The other jobs a button can be given (keymap.h). Each does nothing where it
// has no meaning, and says what it did only with the screen on.
void player_key_favourite(void);
void player_key_mix(void);
void player_key_sleep(void);
void player_key_next_album(void);

// The player's on-screen transport. Prev/next jump by seconds on a book or
// podcast, and change tracks otherwise.
void player_screen_play_pause(void);
void player_screen_prev(void);
void player_screen_next(void);

// The feed of the episode being played, for the control centre's star button.
// Returns true and fills id/feed when a podcast is playing.
bool player_current_podcast_feed(long long *id_out, podcast_feed_t *feed_out);

bool player_sheet_is_open(void);

// True while the gesture in progress has been claimed as a sideways drag. The
// tap handlers on the pages behind check this so that swiping the player in
// across a button does not also press it.
bool player_sheet_drag_active(void);
void player_sheet_open(bool animate);
void player_sheet_close(bool animate);

// Makes `obj` a place the sheet can be dragged from. `opening` picks the
// direction: true for a surface behind the sheet (drag left to bring it in),
// false for the sheet itself (drag right to push it away).
void player_sheet_attach_drag(lv_obj_t *obj, bool opening);

// For a page with a sideways gesture of its own, from its press handler: this
// press is not going to pull the sheet.
void player_sheet_drag_drop(void);

// Boot-time "Remember track": loads the remembered track, paused at position.
void player_restore_track(const char *filepath, double position);

// The boot-time restore of a queue that was a library list: the handle takes
// the place of the list of paths, so next/prev work from the first press
// instead of landing back on the remembered track. Takes ownership of `ix`.
void player_restore_index(library_index_t *ix, int start_index, const char *const *extra, const int *extra_slots,
						  int extra_count, const char *filepath, double position);

// The same for a queue saved as a plain list of paths. `custom` restores the
// queue's own custom flag, which the list of paths on its own cannot carry.
void player_restore_list(const char *const *list, int count, int start_index, bool custom, const char *filepath,
						 double position);

// Whose photo goes with what is playing; "" for nobody's: a radio, a book, or
// the setting off.
const char *player_photo_artist(const device_state_t *state);

// Another photo has been chosen for an artist: the one up is looked for again.
void player_photo_changed(void);

// With Wi-Fi off, asks to switch it on, under `title` and with `note` saying what
// for, and calls `run` once it is connected, if the same track is still playing.
// False, having done nothing, when Wi-Fi is on or cannot be had.
bool player_offer_wifi(const char *title, const char *note, void (*run)(void));

// The words being sung now, "" in a pause. False, with none, when the song has
// no timed ones.
bool player_lyric_now(char *out, size_t size);

// The loaded track's artwork, already decoded and scaled by the player. NULL when
// the track has no artwork (or its decode has not landed yet). Borrowed, not
// owned -- the player frees these at the next track change, so nothing may
// keep them across one.
const lv_image_dsc_t *player_cover_image(void);
// A cover was put in `folder`: shown when what is loaded is from there and has none.
void player_cover_added(const char *folder);
unsigned player_cover_revision(void);
// Render the cassette sticker from the current cover, including its clipped corners.
bool player_cassette_label(int w, int h, bool blur, cover_image_t *out);

// Registers a callback run immediately before that artwork is freed, so
// whoever borrowed it can drop its references first. One at a time; NULL
// clears it.
void player_set_cover_release_cb(void (*cb)(void));

// The size the player draws the cover at. A page that shows the
// same cover asks for it at this size, so the player's table of covers serves
// both (coverloader_request_shared). 0 x 0 before the player is built.
void player_cover_box(int *w, int *h);
void player_prefetch_album_cover(const char *path);
// Lets a selected track use work from the album header's matching artwork.
void player_stage_album_cover(const char *track_path, const char *album_path);

// The cover the player shows now, scaled to a square of `size`, with its
// colour; `id` is the picture's cover_source_id(), 0 while not known yet.
// False with no cover up, or one still on its way.
bool player_cover_copy(int size, cover_image_t *out, uint64_t *id);

// The level on the page itself, where the Metro page has its controls up. False
// where it has not, and the volume bar is to show it.
bool player_shows_volume(int percent);


#endif
