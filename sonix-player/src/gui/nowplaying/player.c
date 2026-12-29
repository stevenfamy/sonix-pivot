#include "player.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "src/gui/library/browser.h"
#include "src/gui/library/audiobookextras.h"
#include "src/gui/nowplaying/chapters.h"
#include "src/gui/nowplaying/artistphoto.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/nowplaying/lyricsearch.h"
#include "src/gui/library/medialist.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/pageflip.h"
#include "src/gui/shell/clocklabel.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/quickpanel.h"
#include "src/gui/shell/scrolltext.h"
#include "src/gui/nowplaying/trackmenu.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/shell/topbar.h"
#include "src/system/device/power.h"
#include "src/system/device/system.h"
#include "src/system/playback/sleeptimer.h"
#include "src/system/gearboy/gearboy.h"
#include "src/system/streaming/radio.h"
#include "src/gui/streaming/radio_globe.h"
#include "src/system/audio/audio.h"
#include "src/system/audio/readahead.h"
#include "src/system/playback/audiobook.h"
#include "src/system/playback/device_state.h"
#include "src/system/remote/airplay.h"
#include "src/system/remote/dlna.h"
#include "src/system/bluetooth/btreceiver.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/library/library.h"
#include "src/system/library/lrclib.h"
#include "src/system/library/lyrics.h"
#include "src/system/device/led.h"
#include "src/system/playback/playlist.h"
#include "src/system/streaming/podcast.h"
#include "src/system/streaming/podcastcache.h"
#include "src/system/streaming/podcastsubs.h"
#include "src/system/streaming/podcaststate.h"
#include "src/system/core/utils.h"
#include "src/system/net/wifi.h"

#include "lvgl/src/core/lv_obj_event_private.h"
#include "lvgl/lvgl.h"

lv_obj_t *player_screen;

static lv_obj_t *player_menu;
static lv_obj_t *play_btn;
static lv_obj_t *play_btn_icon;
static lv_obj_t *song_title_label;
static lv_obj_t *song_artist_label;
static lv_obj_t *format_label; // e.g. "16/44.1 FLAC", placed by the current layout
static lv_obj_t *fav_btn_obj;  // the button it sits on, hidden on a book
static lv_obj_t *controls_row; // the radio page's transport
static lv_obj_t *radio_favicon_box, *radio_favicon;
static cover_image_t radio_favicon_pixels;
static char radio_favicon_path[256];
static bool radio_favicon_pending;

#define RADIO_FAVICON_SIZE 52

static lv_obj_t *fav_btn_icon; // the star above it
static lv_obj_t *zune_shuffle; // the Metro page's: shuffling has a button of its own there

static void update_fav_button(void);
static void update_speed_button(void);
static void update_format_label(const device_state_t *state);
static void update_repeat_button(void);
static void zune_ring_light(lv_obj_t *btn, bool on);
static void more_open(void);
static void update_progress(void);
static void zune_ctl_show(bool on);
static bool zune_on_sleeve(void);
static void zune_next_sync(void);

// The colour the chrome on this page is drawn in: the theme's accent, or the
// sleeve's own when the setting asks for it.
static lv_color_t chrome_accent(void);
static lv_color_t play_glyph_color(void);
static lv_obj_t *progress_slider;
static lv_obj_t *elapsed_label; // start of the track, under the left end of the bar
static lv_obj_t *remaining_label; // end of the track, under the right end
// Where this track sits in the queue, between the two clocks: the row under the
// bar had an empty middle and the question -- how much of this is left -- is the
// same one the clocks answer.
static lv_obj_t *queue_position_label;
static lv_obj_t *repeat_btn_icon;
static lv_obj_t *prev_icon; // static so the over-cover recolor can reach them
static lv_obj_t *next_icon;
static lv_timer_t *progress_slider_timer;

// Runs only while a sleep timer is counting, which is the only time there is
// anything to ask. Paused otherwise, so an option nobody switched on does not
// wake the main loop once a second all night.
static lv_timer_t *sleep_timer;

// Where playback was when the poll last asked, and when that was. The tick is
// lv_tick_get()'s, which is the same clock the timer is driven by.
static lv_timer_t *smooth_timer;
static bool sheet_open; // the player panel is the page on show

static double progress_anchor_secs;
static uint32_t progress_anchor_tick;
static bool progress_running;

// The smoothing runs only while there is a bar moving on a sheet that can be
// seen: sixteen wake-ups a second for a panel that is closed or dark are pure
// drain. Asked again by every poll, which is how it comes back after a wake,
// and at every opening and closing of the sheet.
static void smooth_timer_sync(void) {
	if (!smooth_timer) {
		return;
	}
	if (progress_running && sheet_open && power_screen_is_on()) {
		lv_timer_resume(smooth_timer);
	} else {
		lv_timer_pause(smooth_timer);
	}
}

// How often the UI reconciles itself against the playback thread. It polls
// slowly rather than not at all while stopped: the audio thread can report
// STOPPED for a moment in the middle of a track change, and a UI that stopped
// polling on that reading would stay frozen until the next touch.
#define POLL_PERIOD_PLAYING_MS 500
#define POLL_PERIOD_IDLE_MS 2000

// How far past their 56 px the buttons at the two ends of the transport row
// take a tap. Upwards and downwards the 84 px row still clips it; sideways the
// previous and next buttons start about 50 px further in, so 20 reaches
// neither.
#define CORNER_BTN_EXT_CLICK 20

// How often the progress display is carried forward between polls.
//
// The poll asks the playback thread where it is, and half a second is as often
// as that is worth asking. But half a second is also how long the bar and the
// shape of the track stood still before jumping, and a bar that moves twice a
// second reads as a bar that is broken.
//
// So the position between polls is worked out from the clock instead of being
// asked for -- playback runs in real time, so the arithmetic is exact -- and
// the drawing happens only when it would actually differ by a pixel. On a
// four-minute track that is about twice a second for each of the two, out of
// sixteen chances; the rest of the ticks cost a subtraction and a comparison.
#define SMOOTH_PERIOD_MS 60

// How many fast polls to keep running after playback stops, so the queue gets
// its chance to start the next track before the timer relaxes.
#define POLLS_FAST_AFTER_STOP 4

static int polls_since_stop = POLLS_FAST_AFTER_STOP;

// Height the controls block needs for its two lines of text, the bar, the
// clocks and the buttons. Only used as a floor on screens too short to fit a
// full-width square cover on top of it.
#define PLAYER_MENU_MIN_HEIGHT 210

// The controls block as the R3 Pro II has it, 720 - 480. A taller panel (the
// R1's 800) spreads what it has over the rows rather than leaving it empty
// above and below them: a fifth to each end and a fifth to each of the three
// gaps between the four rows.
#define PLAYER_MENU_REF_HEIGHT 240
#define PLAYER_MENU_PAD_VER 10
#define PLAYER_MENU_GAP 12

// Album art: an image on top of a placeholder panel. The panel is always
// there, so the layout doesn't jump between a track that has a cover and one
// that doesn't -- the image is simply hidden in the latter case.
static lv_obj_t *cover_panel;
static lv_obj_t *cover_placeholder_icon;

// Live mode (internet radio). A stream is not a track: it cannot be paused,
// skipped or seeked, and it has no position and no length. Rather than leave
// controls on screen that would do nothing, the ones that make no sense are
// hidden and the play button becomes a stop button. These are kept so
// apply_live_mode() can reach them.
static lv_obj_t *prev_btn_obj;
static lv_obj_t *next_btn_obj;
static lv_obj_t *more_btn_obj;
static lv_obj_t *more_btn_icon; // ellipsis on a track, chapters on a book
static lv_obj_t *repeat_btn_obj;
static lv_obj_t *speed_btn_obj;	 // stands in the repeat button's place on a book
static lv_obj_t *song_info_row;
static lv_obj_t *below_slider_obj; // the two clocks under the bar
static lv_obj_t *live_spacer;		// their height on the radio page
// How far the four source marks keep from the corner of the artwork they
// share. One number, because they replace each other in that corner and a
// difference between them would read as the mark jumping.
#define BADGE_INSET 14

static lv_obj_t *live_badge;	   // live indicator, top right over the artwork
static lv_obj_t *podcast_badge;	   // the podcast mark, in the same corner
static bool live_mode;
static bool live_transport_hidden; // prev/next taken away on a stream
static bool live_custom_nav;	   // on a station from a list, where they change station

// Audiobook mode. A book is one long file, not a queue of songs: previous and
// next have nothing to move to, and what a listener wants from those two
// buttons is to go back ten seconds because they missed a sentence. So the
// transport becomes a pair of ten-second jumps, the overflow menu becomes the
// chapter list, and the star and the repeat mode -- both of which belong to
// the music library and its queue -- go away rather than sit there doing
// something invisible to a book.
static bool audiobook_mode;
// A podcast is not an audiobook, but the two skip buttons are the same. See
// apply_audiobook_mode(): the rest of the book dressing -- chapters, speed,
// book icon -- stays with books only.
static bool podcast_mode;
static bool audiobook_has_chapters;		 // whether the loaded book is marked up
static int audiobook_skip_shown_back;	 // the two jump sizes the buttons are drawn
static int audiobook_skip_shown_forward; // for, so changing the setting repaints
static bool audiobook_mode_valid;   // false until the first apply, so it paints once

static cover_image_t current_cover;	   // the pixels zune_cover points at
static cover_image_t cover_preview;	   // interim artwork while the full pair is loading
static char staged_track_path[512];
static char staged_album_path[512];
static cover_image_t preview_reflection;
static lv_opa_t preview_opacity = LV_OPA_COVER;
static cover_image_t current_backdrop; // blurred copy behind the whole screen
static int cover_box_h;				   // of the panel with the globe

// ---------------------------------------------------------------------------
// The two pages
//
// A radio station has a globe and, under it, a block with its name, the star,
// the format and the transport. Everything else -- tracks, books, episodes,
// what a phone sends -- has the Zune page, further down.
//
// One set of widgets for what is on both, moved between parents: the title, the
// star and the transport all have behaviour behind them, and a second copy of
// each would be a second place for that behaviour to be wrong.
// ---------------------------------------------------------------------------

// The progress bar: a thin track, and a knob that is a white ring around a
// smaller circle of the accent colour. The ring is a wide white border over an
// accent-coloured body rather than a second object, so it costs nothing and
// follows the knob on its own.
#define PROGRESS_TRACK_HEIGHT 10 // as thick as every other slider
#define PROGRESS_KNOB_GROW 9	 // how far the knob grows past the track
#define PROGRESS_KNOB_RING 5
#define PROGRESS_EXT_CLICK 16

#define FAV_BTN_W 48
#define FAV_BTN_H 44

// What the sleeve's colour becomes as a mark: album_tone is stretched to full
// strength (cover_tone_stretched), a light behind a record. The hue is kept and
// the rest pinned, so that it reads over a dark blurred sleeve and every album
// looks like the same player.
#define COVER_MARK_SAT 72 // per cent of the distance from grey kept
#define COVER_MARK_LUMA 196 // and where it sits on 0..255

// The Zune page is up, and not the radio's.
static bool zune_on;

static uint32_t album_tone; // the sleeve's colour, 0 when there is no sleeve
// The setting that has the page wear the sleeve's colour as its accent.
static bool cover_accent;

static lv_obj_t *song_text_obj; // the title and artist, wherever they live now
static lv_obj_t *song_side_obj; // the star and the format, likewise
static void align_title_with_star(void);
static int page_w, page_h; // the whole screen

static double current_total_length = 0; // cached from the last device_state snapshot, so slider math works between polls
static char progress_label_text[32];

// The stretch of the file the progress bar and its two clocks stand for. The
// whole file, except on a book with chapters when Audiobooks -> Show duration
// is set to the chapter: then only the chapter being listened to, so the bar
// starts empty at every chapter and the right clock is the chapter's length.
// `view_length` is 0 while the length of the file is not known.
static double view_start;
static double view_length;

// True while the controls sit on a loaded cover's dark backdrop. The play
// button wears its white disc there (it has to stand out against artwork);
// on the plain no-cover panel it is flat, like prev and next.
static bool chrome_over_cover;

// While a station connects, stop, previous and next are greyed out and do
// nothing: the connection is on its way, and pulling it down or starting the
// next one in the middle of it is a tap that only makes the wait longer. The
// side keys and the control centre ask radio_is_connecting() themselves.
static bool connecting_shown;

static void apply_connecting(void) {
	bool connecting = radio_is_connecting();
	if (connecting == connecting_shown) {
		return;
	}
	connecting_shown = connecting;
	lv_obj_t *const buttons[] = {play_btn, prev_btn_obj, next_btn_obj};
	for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
		if (!buttons[i]) {
			continue;
		}
		if (connecting) {
			lv_obj_add_state(buttons[i], LV_STATE_DISABLED);
		} else {
			lv_obj_remove_state(buttons[i], LV_STATE_DISABLED);
		}
	}
}

// Switches the transport between a track and a live stream. Cheap and
// idempotent: called from every now-playing refresh, and does nothing at all
// unless the mode actually changed.
static void apply_live_mode(bool live) {
	// Keep previous and next when the station belongs to a list.
	bool custom_nav = live && radio_can_step();
	bool transport_hidden = live && !custom_nav;

	if (live == live_mode && transport_hidden == live_transport_hidden && custom_nav == live_custom_nav) {
		return;
	}
	live_mode = live;
	live_transport_hidden = transport_hidden;
	live_custom_nav = custom_nav;

	// A stream has no queue to look at, no length to scrub and no repeat mode
	// that means anything: those are on the Zune page only. The space the list
	// position would take is kept with a list, so the transport stays at the same
	// height.
	lv_obj_set_hidden(live_spacer, !custom_nav);

	lv_obj_t *const transport[] = {prev_btn_obj, next_btn_obj};
	for (size_t i = 0; i < sizeof(transport) / sizeof(transport[0]); i++) {
		if (!transport[i]) {
			continue;
		}
		if (transport_hidden) {
			lv_obj_set_hidden(transport[i], true);
		} else {
			lv_obj_set_hidden(transport[i], false);
		}
	}

	if (live_badge) {
		if (live) {
			lv_obj_set_hidden(live_badge, false);
			lv_obj_move_foreground(live_badge);
		} else {
			lv_obj_set_hidden(live_badge, true);
		}
	}
	// The marks share one corner and can never go there together: a live
	// stream is not a podcast episode.
	if (podcast_badge && live) {
		lv_obj_set_hidden(podcast_badge, true);
	}

	if (!live) {
		radio_globe_hide();
		if (song_info_row) lv_obj_set_style_translate_y(song_info_row, 0, 0);
	}
}

// Dresses the player for a book or for a track. Cheap and idempotent, like
// apply_live_mode(): called from every now-playing refresh and from the poll,
// and does nothing at all unless the answer changed.
static void apply_audiobook_mode(bool book, bool podcast) {
	// Whether this book is marked up decides what the chapter button does, not
	// whether it is there. A folder book's files are its chapters.
	bool chapters = book && (audiobook_chapter_count() > 0 || audiobook_part_count() > 1);

	// Books and podcasts both get the second-jump buttons, but not the same
	// pair of sizes: a book's forward jump steps over a pause, a podcast's
	// over a half-minute sponsor read. They are two separate settings on two
	// separate pages (podcast settings, and Audiobooks -> change controls).
	//
	// Speed carries over too, as a setting of its own. Nothing else does: a
	// podcast has no chapters, is not a single file, and sits in a real queue
	// of episodes. Chapters and the book icon stay with books.
	bool skips = book || podcast;
	int back = podcast && !book ? podcast_skip_back() : audiobook_skip_back();
	int forward = podcast && !book ? podcast_skip_forward() : audiobook_skip_forward();

	if (audiobook_mode_valid && book == audiobook_mode && podcast == podcast_mode &&
		chapters == audiobook_has_chapters && back == audiobook_skip_shown_back &&
		forward == audiobook_skip_shown_forward) {
		return;
	}
	audiobook_mode = book;
	podcast_mode = podcast;
	audiobook_has_chapters = chapters;
	audiobook_skip_shown_back = back;
	audiobook_skip_shown_forward = forward;
	audiobook_mode_valid = true;

	if (prev_icon) {
		lv_image_set_src(prev_icon, !skips ? (zune_on ? &icon_ring_prev : &icon_skip_back)
									: back == AUDIOBOOK_SKIP_HUGE ? &icon_prev_60
									: back == AUDIOBOOK_SKIP_LONG ? &icon_prev_30
																  : &icon_prev_10);
	}
	if (next_icon) {
		lv_image_set_src(next_icon, !skips ? (zune_on ? &icon_ring_next : &icon_skip_forward)
									: forward == AUDIOBOOK_SKIP_HUGE ? &icon_next_60
									: forward == AUDIOBOOK_SKIP_LONG ? &icon_next_30
																	 : &icon_next_10);
	}
	// A book has a menu of its own behind the usual glyph: chapters,
	// bookmarks, summary. On a podcast the same button goes straight to the
	// episodes, the only thing wanted from it, rather than to a menu whose one
	// useful entry would always be picked.
	if (more_btn_icon) {
		lv_image_set_src(more_btn_icon, podcast && !book ? &icon_podcast_episodes : &icon_ellipsis_vertical);
	}

	// The star and the repeat mode are about the music library and its queue.
	// On a book they are not merely useless: starring would write a row into
	// the music favourites for a file the music library does not index, and
	// the repeat mode would silently change what happens to the queue the book
	// interrupted.
	//
	// On a podcast the star stays but means something else: it follows the
	// podcast, putting it under the subscribed feeds -- the same promise the
	// star makes everywhere, "find this again without searching". Repeat still
	// goes: a queue of episodes is not an album, and looping the last twenty
	// instalments is nothing anybody asks for.
	if (fav_btn_obj) {
		if (book) {
			lv_obj_set_hidden(fav_btn_obj, true);
		} else {
			lv_obj_set_hidden(fav_btn_obj, false);
		}
	}
	if (repeat_btn_obj) lv_obj_set_hidden(repeat_btn_obj, book || podcast);
	if (zune_shuffle) lv_obj_set_hidden(zune_shuffle, book || podcast);

	if (speed_btn_obj) {
		if (book || podcast) {
			lv_obj_set_hidden(speed_btn_obj, false);
			update_speed_button();
		} else {
			lv_obj_set_hidden(speed_btn_obj, true);
		}
	}

	// A book with no artwork gets the book and an episode the microphone, not
	// a musical note -- each the glyph its own page uses, drawn at the size
	// this one is, which is why the podcast row's 40 px copy is not the one
	// named here. Only touched when a station is not up: live mode owns this
	// icon while it is on.
	if (!live_mode) {
		const lv_image_dsc_t *mark = book ? &icon_book_headphones : podcast ? &icon_podcast_cover : &icon_music_note;
		lv_image_set_src(cover_placeholder_icon, mark);
	}
}

// ---------------------------------------------------------------------------
// Stopping on its own: at the end of a chapter, or after a while
//
// Both live here, in the poll that already runs twice a second, because both
// are questions about where playback has got to -- and neither wants a timer
// of its own that could fire while the book is paused, or after it has been
// swapped for a song.
// ---------------------------------------------------------------------------

// Where the chapter being listened to ends, or 0 when the book has no chapters
// or is on its last one. Worked out per poll rather than remembered, so a jump
// to another chapter is picked up without anything having to be told.
static double current_chapter_end(double position) {
	int index = audiobook_chapter_at(position);
	if (index < 0) {
		return 0;
	}
	double start = 0;
	if (!audiobook_chapter(index + 1, NULL, 0, &start)) {
		return 0; // the last chapter ends where the file does
	}
	return start;
}

static void pause_book_at(double seconds) {
	device_state_seek(seconds);
	if (audio_get_status() == AUDIO_STATUS_PLAYING) {
		audiobook_suppress_rewind_once();
		device_state_toggle_play_pause();
	}
	// Written through: stopping on purpose is exactly the moment somebody puts
	// the player down.
	audiobook_note_position(seconds, 0, true);
}

// Runs on every poll while a book is loaded.
//
// Only the chapter boundary: the sleep timers live in sleeptimer.c, where all
// three behave the same way.
static bool audiobook_auto_stop(const device_state_t *state) {
	if (state->status != AUDIO_STATUS_PLAYING || !audiobook_stop_at_chapter_end()) {
		return false;
	}
	double end = current_chapter_end(state->progress_current_secs);
	if (end > 0 && state->progress_current_secs >= end - 0.5) {
		pause_book_at(end);
		return true;
	}
	return false;
}

// The jump both the on-screen buttons and the side keys make. Clamped at both
// ends: asking for -10 s in the first second means the beginning, and running
// off the end of the file would stop the book instead of moving in it.
static void audiobook_seek_by(double delta, const device_state_t *state) {
	double target = state->progress_current_secs + delta;
	if (target < 0) {
		target = 0;
	}
	double length = state->progress_total_secs > 0 ? state->progress_total_secs : current_total_length;
	if (length > 1.0 && target > length - 1.0) {
		target = length - 1.0;
	}

	device_state_seek(target);
	// Written through immediately: a jump is a deliberate move, and the ten
	// second throttle would lose it if the player were switched off next.
	audiobook_note_position(target, length, true);
}

// Applies a playback status to the play/pause button and the progress timer.
// Called both optimistically (right after a button press, before the audio
// thread has caught up) and from update_progress() every poll, which is what
// keeps the UI from going stale if the track stops on its own.
// Which sleep timer, if any, owns what is playing.
//
// Books and podcasts have their own because they are listened to differently: a
// stretch that is right for falling asleep to music is not the one somebody
// chose for a chapter, and a podcast timer set at bedtime should not be counting
// down over an album the next morning. Everything else the transport plays --
// the card -- is one thing and gets one timer.
//
// Three sources are none of them, and for the same reason: they do not go
// through the player's transport at all. The radio, the Game Boy and the
// Bluetooth receiver push their sound out through the external path, and there
// is no pause to give them -- stopping a station is a disconnection, stopping
// the emulator is stopping the game, and stopping the receiver is silence in a
// room where somebody else's phone is still playing. Only the radio ever
// reports playing here; the other two are written down so that it stays true if
// they ever start to.
static sleeptimer_kind_t sleeptimer_kind_playing(void) {
	if (radio_is_active() || gearboy_running() || btreceiver_is_active()) {
		return SLEEPTIMER_COUNT;
	}
	if (audiobook_is_playing()) {
		return SLEEPTIMER_AUDIOBOOK;
	}
	char path[512];
	audio_get_current_file(path, sizeof(path));
	if (podcastcache_is_episode(path)) {
		return SLEEPTIMER_PODCAST;
	}
	return SLEEPTIMER_MUSIC;
}

static void apply_playback_status(audio_status_t status) {
	bool playing = (status == AUDIO_STATUS_PLAYING);

	// On a live stream there is no pause -- stopping and starting again does
	// not resume, it reconnects -- so the button says stop while it is on.
	// Stopped, it goes back to play: the station stays loaded, and pressing
	// it opens a fresh connection to the same one.
	lv_image_set_src(play_btn_icon,
					 live_mode ? (playing ? &icon_stop : &icon_play)
							   : (playing ? &icon_ring_pause : &icon_ring_play));
	lv_obj_set_style_image_recolor(play_btn_icon, play_glyph_color(), 0);
	lv_obj_set_style_image_recolor_opa(play_btn_icon, LV_OPA_COVER, 0);

	// Keep polling either way, just less often when nothing is playing. The
	// timer must never be paused here: a track change is briefly reported as
	// STOPPED, and a timer paused on that reading leaves nothing running to
	// correct the progress bar and the play/pause icon.
	//
	// Dropping straight to the slow period on STOPPED is wrong too: the end of
	// a track is reported as STOPPED and the queue only advances on the next
	// poll, so the gap between two tracks would become the slow period, seconds
	// of silence reading as a player that stopped instead of going on. Stay on
	// the fast period for a moment after playback stops, which is exactly the
	// window the handover needs.
	if (playing) {
		polls_since_stop = 0;
	} else if (polls_since_stop < POLLS_FAST_AFTER_STOP) {
		polls_since_stop++;
	}

	bool settling = polls_since_stop < POLLS_FAST_AFTER_STOP;
	lv_timer_set_period(progress_slider_timer, (playing || settling) ? POLL_PERIOD_PLAYING_MS : POLL_PERIOD_IDLE_MS);
	lv_timer_resume(progress_slider_timer);

	// The status bar shows the same state, and told here rather than left to
	// wait for its own five-second poll.
	topbar_refresh_playback();

	// Every route into and out of playing comes through here -- the button, the
	// side keys, the end of a track, a remote, the poll putting the screen back
	// in step with the engine -- so it is the one place the sleep timers can be
	// told without being told twice. It is also the one place that knows what
	// is playing well enough to say which of the three it belongs to.
	sleeptimer_note_playing(playing ? sleeptimer_kind_playing() : SLEEPTIMER_COUNT);
	if (sleep_timer) {
		if (sleeptimer_any_running()) {
			lv_timer_resume(sleep_timer);
		} else {
			lv_timer_pause(sleep_timer);
		}
	}
}

// "3/24": which track of the queue is playing.
//
// It reads the queue itself, so it says the same thing whatever filled it --
// tracks off the card or a podcast's episodes.
//
// The number is the track's place in the LIST, not in the dealt order: under
// shuffle those are two different things, and the list is the one that means
// something. Counting the deal gives a number that climbs by one at every
// track, which reads as a position in an album but is not one, since the
// tracks are picked at random from all over the card. Outside shuffle the two
// orders are the same array and the reading is identical.
//
// Blank rather than "1/1" when there is nothing to be lost in: a single track,
// a book (one long file), a stream (no queue at all), or playback that belongs
// to a phone over DLNA.
bool player_queue_position(int *position, int *count) {
	*position = 0;
	*count = 0;
	if (live_mode) return false;
	int total = playlist_count();
	int index = playlist_current_index();
	if (total <= 1 || index < 0 || audiobook_mode || dlna_owns_playback()) {
		return false;
	}
	*position = (int)playlist_current_entry() + 1;
	*count = total;
	return true;
}

static void update_queue_position(void) {
	if (!queue_position_label) {
		return;
	}

	if (live_mode) {
		lv_label_set_text(queue_position_label, "");
		return;
	}

	int count = playlist_count();
	int index = playlist_current_index();
	bool worth_saying = count > 1 && index >= 0 && !audiobook_mode && !dlna_owns_playback();

	if (!worth_saying) {
		lv_label_set_text(queue_position_label, "");
		return;
	}
	lv_label_set_text_fmt(queue_position_label, "%d/%d", (int)playlist_current_entry() + 1, count);
}

// Works out view_start and view_length for playback at `position` in a file
// `total` seconds long. Asked on every poll rather than at a chapter change:
// a seek, a skip or the book simply playing on moves into another chapter, and
// nothing has to be told.
static void view_update(double position, double total) {
	view_start = 0;
	view_length = total > 0 ? total : 0;
	if (view_length <= 0 || !audiobook_mode || !audiobook_has_chapters || !audiobook_duration_per_chapter()) {
		return;
	}
	int index = audiobook_chapter_at(position);
	double start = 0;
	if (index < 0 || !audiobook_chapter(index, NULL, 0, &start)) {
		return;
	}
	double end = total;
	if (!audiobook_chapter(index + 1, NULL, 0, &end) || end > total) {
		end = total; // the last chapter ends where the file does
	}
	if (start < 0 || end - start < 1.0) {
		return; // a mark with nothing after it: the whole file is the better answer
	}
	view_start = start;
	view_length = end - start;
}

// Where `position` sits along the bar, 0 to 1000, the slider's range.
static int view_value(double position) {
	if (view_length <= 0) {
		return 0;
	}
	double fraction = (position - view_start) / view_length;
	if (fraction < 0) {
		fraction = 0;
	}
	if (fraction > 1) {
		fraction = 1;
	}
	return (int)(fraction * 1000);
}

// The other way round: the second of the file that slider value `value` is.
static double view_seconds(int value) { return view_start + view_length * value / 1000.0; }

// The right clock with `shown` seconds played: what is left.
static void write_right_clock(double shown) {
	bool left = view_length > 0;
	progress_label_text[0] = '-';
	// Of whole seconds, as the left clock counts them: the two add up.
	double secs = left ? (double)((long)view_length - (long)shown) : view_length;
	formatDoubleSeconds(secs < 0 ? 0 : secs, progress_label_text + left, sizeof(progress_label_text) - left);
	lv_label_set_text(remaining_label, progress_label_text);
}

// Writes the two clocks that sit under the ends of the progress bar: elapsed
// on the left, what is left on the right -- both of the file, or both of the
// chapter (see view_start).
static void set_progress_label(double current_secs, double total_secs) {
	view_update(current_secs, total_secs);
	double shown = 0;
	if (view_length > 0) {
		lv_slider_set_value(progress_slider, view_value(current_secs), LV_ANIM_OFF);
		shown = current_secs - view_start;
		if (shown < 0) {
			shown = 0;
		}
	}

	formatDoubleSeconds(shown, progress_label_text, sizeof(progress_label_text));
	lv_label_set_text(elapsed_label, progress_label_text);
	write_right_clock(shown);

	// Written from here because this is the one place that runs on every poll
	// and on every track change, which is exactly when the answer can move.
	update_queue_position();
}

// True while a decode is in flight at the worker.
static bool cover_request_outstanding;

// What the artwork on screen IS, as cover_source_id() reports it, so the next
// track can be asked "the same picture?" before anything is thrown away. 0 when
// it is not known -- the answer has not come back yet, or there is no artwork.
static uint64_t cover_shown_id;
static unsigned cover_revision;

// The id of the picture now being decoded, when it was already known before the
// decode was asked for. Saves hashing the same file twice.
static uint64_t cover_incoming_id;

// Hashing never happens on this thread: it reads the picture out of the file,
// which is the work the loader exists to keep off the interface. So there is a
// question outstanding, and two reasons to have asked it.
static enum {
	COVER_ID_IDLE,
	COVER_ID_NEW_TRACK, // is the next track's picture the one already up?
	COVER_ID_MEASURE,   // what is the picture that just went up?
} cover_id_state;

// How often the loader's answers are looked for while one is outstanding. The
// progress poll comes round only every half second (two seconds when paused),
// and a track change asks twice -- what the picture is, then the picture -- so
// waiting for it added up to a second, or four, on top of the work itself.
// This timer runs only while a question is out and stops itself after.
#define COVER_POLL_MS 30
static lv_timer_t *cover_poll_timer;
static void cover_poll_start(void);
static void prefetch_next_cover(void);

// With artwork loaded the controls sit on the always-dark blurred backdrop,
// so the chrome -- titles, clocks, transport glyphs, the chevron -- is
// light. Local style props are laid over the theme styles
// while the cover is up, and removed again when it goes, so the plain
// no-cover panel keeps following the theme.
static void set_over_cover(bool on) {
	chrome_over_cover = on;

	lv_obj_t *const text_objs[] = {song_title_label, elapsed_label, remaining_label};
	lv_obj_t *const dim_objs[] = {song_artist_label, format_label, queue_position_label};
	lv_obj_t *const icon_objs[] = {prev_icon, next_icon};

	for (size_t i = 0; i < sizeof(text_objs) / sizeof(text_objs[0]); i++) {
		if (!text_objs[i]) {
			continue;
		}
		if (on) {
			lv_obj_set_style_text_color(text_objs[i], lv_color_white(), 0);
		} else {
			lv_obj_remove_local_style_prop(text_objs[i], LV_STYLE_TEXT_COLOR, 0);
		}
	}
	for (size_t i = 0; i < sizeof(dim_objs) / sizeof(dim_objs[0]); i++) {
		if (!dim_objs[i]) {
			continue;
		}
		if (on) {
			lv_obj_set_style_text_color(dim_objs[i], lv_color_make(200, 200, 200), 0);
		} else {
			lv_obj_remove_local_style_prop(dim_objs[i], LV_STYLE_TEXT_COLOR, 0);
		}
	}
	for (size_t i = 0; i < sizeof(icon_objs) / sizeof(icon_objs[0]); i++) {
		if (!icon_objs[i]) {
			continue;
		}
		if (on) {
			lv_obj_set_style_image_recolor(icon_objs[i], lv_color_white(), 0);
			lv_obj_set_style_image_recolor_opa(icon_objs[i], LV_OPA_COVER, 0);
		} else {
			lv_obj_remove_local_style_prop(icon_objs[i], LV_STYLE_IMAGE_RECOLOR, 0);
			lv_obj_remove_local_style_prop(icon_objs[i], LV_STYLE_IMAGE_RECOLOR_OPA, 0);
		}
	}

	if (play_btn) { // a disc on the radio page, a ring on the other
		lv_obj_set_style_bg_opa(play_btn, zune_on ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
	}
	if (zune_on && song_artist_label) {
		lv_obj_set_style_text_color(song_artist_label, lv_color_white(), 0); // the album under it is the dimmer one
	}
	if (play_btn_icon) {
		lv_obj_set_style_image_recolor(play_btn_icon, play_glyph_color(), 0);
		lv_obj_set_style_image_recolor_opa(play_btn_icon, LV_OPA_COVER, 0);
	}

	// The floating chevron parks over the artwork's top-left corner.
	back_btn_over_cover(on);
}

// Told before the loaded track's artwork is freed. The screensaver borrows
// those pixels and can still be up behind a blanked panel when a track
// changes, so it has to let go first.
static void (*cover_release_cb)(void);

void player_set_cover_release_cb(void (*cb)(void)) { cover_release_cb = cb; }

static int cover_size(void);

void player_cover_box(int *w, int *h) { *w = *h = page_h ? cover_size() : 0; }

bool player_cover_copy(int size, cover_image_t *out, uint64_t *id) {
	*id = 0;
	// Only a settled cover: while one is coming, or a track change is still
	// asking whether its picture is the same, what is up may be the last
	// track's.
	if (!current_cover.pixels || cover_request_outstanding || cover_id_state != COVER_ID_IDLE) {
		return false;
	}
	if (!cover_scaled_copy(&current_cover, size, out)) {
		return false;
	}
	*id = cover_shown_id;
	return true;
}

// The path whose artwork is currently up. A live stream refreshes its text
// several times a minute (every new on-air title), and re-decoding the same
// station icon each time would be pointless work on the UI thread.
static char cover_shown_path[512];

static void reload_cover(const char *filepath);
static void apply_cover_result(void);

// Shows the placeholder and asks the worker for the album art of `filepath`.
// Nothing is read or decoded here: on the X1600E that work is seconds long,
// and doing it on this thread at every track change -- including the automatic
// one when a song ends -- froze whatever the user was doing at that moment,
// the file browser most of all. The finished pictures are collected by
// apply_cover_result(), from cover_poll_cb() and the progress timer tick.
// Rec. 601 luma, which is what "how bright does this look" means to an eye and
// not to a sum of three channels.
static int luma_of(int r, int g, int b) { return (r * 299 + g * 587 + b * 114) / 1000; }

// The sleeve's colour with its strength cut to `sat` per cent of the distance
// from grey and its brightness moved to `want`. Darkening is a plain ratio, so
// no channel can clip; brightening walks each channel the same fraction of the
// way to white, which keeps the hue where it was.
static lv_color_t tone_shaped(int sat, int want) {
	uint32_t raw = album_tone;
	if (!raw) {
		lv_color_t accent = theme()->accent;
		raw = ((uint32_t)accent.red << 16) | ((uint32_t)accent.green << 8) | accent.blue;
	}
	int r = (int)((raw >> 16) & 0xFF), g = (int)((raw >> 8) & 0xFF), b = (int)(raw & 0xFF);

	int grey = luma_of(r, g, b);
	r = grey + (r - grey) * sat / 100;
	g = grey + (g - grey) * sat / 100;
	b = grey + (b - grey) * sat / 100;

	int luma = luma_of(r, g, b);
	if (luma > want && luma > 0) {
		r = r * want / luma;
		g = g * want / luma;
		b = b * want / luma;
	} else if (luma < want && luma < 255) {
		int step = (want - luma) * 255 / (255 - luma);
		r += (255 - r) * step / 255;
		g += (255 - g) * step / 255;
		b += (255 - b) * step / 255;
	}
	return lv_color_make((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

static lv_color_t cover_mark(void) { return tone_shaped(COVER_MARK_SAT, COVER_MARK_LUMA); }

// The accent the transport, the progress bar and the sung line wear: the
// theme's, or the sleeve's colour when the setting asks for it and there is a
// sleeve to take it from.
static lv_color_t chrome_accent(void) { return cover_accent && album_tone ? cover_mark() : theme()->accent; }

// The play glyph wears the accent on its disc; the Zune page has a ring there,
// and the glyph is white like it. The bar is white as well, unless the setting
// asks for the sleeve's colour.
static lv_color_t play_glyph_color(void) { return zune_on ? lv_color_white() : chrome_accent(); }
static lv_color_t bar_color(void) { return cover_accent && album_tone ? cover_mark() : lv_color_white(); }

static void lyrics_repaint_lit(void);

// The two glyphs that wear the accent, repainted whenever the accent of the
// moment can have moved: the play/pause disc and the repeat/shuffle mode.
static void paint_transport_tint(void) {
	if (play_btn_icon) {
		lv_obj_set_style_image_recolor(play_btn_icon, play_glyph_color(), 0);
		lv_obj_set_style_image_recolor_opa(play_btn_icon, LV_OPA_COVER, 0);
	}
	if (repeat_btn_icon) {
		update_repeat_button();
	}
	update_speed_button();
	if (progress_slider) {
		lv_obj_set_style_bg_color(progress_slider, bar_color(), LV_PART_INDICATOR);
		lv_obj_set_style_bg_color(progress_slider, bar_color(), LV_PART_KNOB);
	}
	lyrics_repaint_lit(); // the sung line wears it too
}

// Everything that is coloured by hand, for the page and the sleeve of now.
static void paint_tint(void) {
	set_over_cover(chrome_over_cover);
	update_fav_button(); // which owns the star's colour on both pages
	paint_transport_tint();
}

// Whether what is playing is an ordinary file on the card.
//
// Asked of the state and the caches rather than of a flag raised at the start,
// for the reason written at apply_audiobook_mode(): a flag has to be cleared on
// every route by which the track can change, and the first route forgotten
// leaves the player dressed as the wrong thing.
//
// Everything that is not a file on the card is somebody else's audio passing
// through: the radio has no length, a podcast and a phone pushing
// over DLNA all play out of a cache folder that is emptied behind them, and
// AirPlay does not go through the decoder at all -- during an AirPlay session
// `current_file` still names whatever local track was loaded last, so it has to
// be asked separately rather than inferred from the path.
//
// An audiobook is the one exception that IS a file on the card. It is left out
// anyway: the page is already dressed as a book -- chapters instead of a queue,
// skips instead of tracks, no star -- and it has no words to look up and no
// artist to show.
static bool playing_local_file(const device_state_t *state) {
	if (state->live || !state->current_file[0] || audiobook_is_playing()) {
		return false;
	}
	airplay_state_t air;
	airplay_get_state(&air);
	if (air.playing) {
		return false;
	}
	const char *f = state->current_file;
	return !podcastcache_is_episode(f) && !dlna_owns_path(f) &&
		   !dlna_owns_playback();
}

// The pictures of the Zune page. The sleeve is decoded at the size it is drawn
// at, and the background is a blurred copy of it at the size of the screen.
static lv_obj_t *zune_bg;		  // the blurred sleeve
static lv_obj_t *zune_bg_preview; // the same of the preview, until that one is there
static lv_obj_t *zune_box;		  // what everything else is laid out on
static lv_obj_t *zune_cover;
static lv_obj_t *zune_cover_preview;
static lv_obj_t *zune_empty; // the square shown where a track has no artwork
static int zune_cover_size;

// ---------------------------------------------------------------------------
// The Zune page's own places, after funeOS. It has the whole screen: the
// controls block is put away, and what it held is on three layers here. The
// page itself goes out to the left as the words come in; the foot stays; the
// controls come up over both on a tap.
// ---------------------------------------------------------------------------

#define ZUNE_LEFT 29 // level with the rows of the Metro lists
#define ZUNE_GAP 10
#define ZUNE_NAME_STEP 50 // from the artist's line to the album's
#define ZUNE_COVER_MAX 320
#define ZUNE_BAR_H 4
#define ZUNE_CLOCK_H 33 // the clocks' line at the larger text size, so that a change of it moves nothing
#define ZUNE_BAR_CLICK 20 // a thinner bar, with the same room for a finger
#define ZUNE_NEXT 3		  // how many of the songs to come
#define ZUNE_NEXT_STEP 25
#define ZUNE_NEXT_X 72
#define ZUNE_RING 60
#define ZUNE_RING_W 5
#define ZUNE_FOOT 22 // under the rings
#define ZUNE_PLAY 152
#define ZUNE_CTL_OPA 170 // the dark the controls come up on, over 255
#define ZUNE_CTL_MS 4000
#define ZUNE_CTL_FADE_MS 200
#define ZUNE_SLIDE_MS 160 // a sleeve out, and the next one in

static lv_obj_t *zune_page; // names, bar, clocks, songs to come, the way to the words
static lv_obj_t *zune_album;
static lv_obj_t *zune_lyrics;
static lv_obj_t *zune_next_box;
static lv_obj_t *zune_next[ZUNE_NEXT];
static lv_obj_t *zune_foot; // the three rings at the bottom and the line at the top
static lv_obj_t *zune_status;
static lv_obj_t *zune_clock;
static lv_obj_t *zune_status_icon;
static lv_obj_t *zune_battery;
static lv_obj_t *zune_back;
static lv_obj_t *zune_ctl; // the controls: play, skip, volume, the menu
static lv_obj_t *zune_louder;
static lv_obj_t *zune_softer;
static lv_obj_t *zune_volume;
static lv_obj_t *zune_volume_word;
static lv_obj_t *zune_ctl_artist;
static lv_obj_t *zune_ctl_title;
static lv_timer_t *zune_ctl_timer;
static lv_obj_t *zune_photo; // the artist, over the blurred sleeve
static cover_image_t zune_photo_pic;
static char zune_photo_artist[256]; // whose was last asked for
static char zune_photo_track[512];	// and for which track
static bool artist_photos;			// the setting

typedef struct {
	int ring_x, ring_y, ring_size, ring_w;
	int names_y, cover_y, cover_size, bar_y, title_y, next_y, foot_y;
} zune_places_t;

static zune_places_t zune_places(void) {
	zune_places_t z;
	// Cut by the corner of the screen.
	z.ring_size = 134;
	z.ring_w = 11;
	z.ring_x = -14;
	z.ring_y = -27;
	z.names_y = z.ring_y + z.ring_size + ZUNE_GAP;

	// The rest from the bottom up, and the sleeve gets what is left.
	z.foot_y = page_h - ZUNE_FOOT - ZUNE_RING;
	z.next_y = z.foot_y - ZUNE_GAP - ZUNE_NEXT * ZUNE_NEXT_STEP;
	z.title_y = z.next_y - lv_font_get_line_height(fonts_metro_name(false));
	z.bar_y = z.title_y - ZUNE_CLOCK_H - ZUNE_BAR_H;

	int top = z.names_y + ZUNE_NAME_STEP + lv_font_get_line_height(fonts_metro_name(false)) + 2;
	int room = z.bar_y - ZUNE_BAR_H - top;
	z.cover_size = room > ZUNE_COVER_MAX ? ZUNE_COVER_MAX : room;
	if (z.cover_size < 64) {
		z.cover_size = 64;
	}
	z.cover_y = z.bar_y - ZUNE_BAR_H - z.cover_size;
	return z;
}

static int cover_size(void) { return zune_places().cover_size; }

// ---------------------------------------------------------------------------
// Lyrics
//
// For a file on the card, a page of words beside the sleeve: a finger
// drawing the artwork from right to left pulls the words in as the sleeve
// goes out, and drawing them back from left to right brings the sleeve back.
// The rings at the bottom and the picture behind it all stay where they are.
//
// Timed lyrics follow the music, the line being sung lit in the accent colour
// and held in the middle of the column, the words moving up under it one line
// at a time; a finger scrolling them takes over for a few seconds, and a tap
// on a line plays from there. The column fades out at its top and bottom
// edges the way a scrolling title does at its ends.
//
// The swipe is there on every file, words or not. On one without, it asks
// whether to look for them on LRCLIB (lrclib.h); what is found is listed to
// pick from (lyricsearch.h), the one picked is saved beside the file, and the
// page comes in with it.
// ---------------------------------------------------------------------------

#define LYRICS_FADE_PX 56
#define LYRICS_MARGIN 14 // from the side edges
#define LYRICS_LINE_GAP 16
#define LYRICS_DIM_OPA LV_OPA_40
#define LYRICS_USER_HOLD_MS 4000
#define LYRICS_STEP_MS 320 // one line moving up into the middle
#define LYRICS_SLIDE_MS 220
// The page comes or goes once the finger has carried it this fraction of the
// way; short of it, it goes back.
#define LYRICS_COMMIT_FRACTION 4
#define LYRICS_DRAG_PX 10 // sideways past this, a swipe and not a tap
#define LYRICS_FULL 1000 // lyrics_progress with the page all the way in

static bool lyrics_wanted;  // pulled in by a swipe
static bool lyrics_allowed; // wanted, and a file on the card playing
static bool lyrics_now;		// on screen: allowed, and the file has words
static lv_obj_t *lyrics_pane; // the page: the column and the note
static int32_t lyrics_progress; // 0 the sleeve, LYRICS_FULL the words
// A line tapped: where it plays from, and until when the column waits for the
// player to get there rather than follow the position from before the jump.
static int32_t lyrics_tap_ms = -1;
static uint32_t lyrics_tap_until;
#define LYRICS_TAP_WAIT_MS 2000
static int lyrics_pane_x;		// where the page rests
static lv_obj_t *lyrics_view;
static lv_obj_t *lyrics_note; // "no lyrics", in the middle of the column
static lyrics_t lyrics_cur;
static bool lyrics_loaded;		   // lyrics_cur belongs to lyrics_path, found or not
static char lyrics_path[1024];	   // the file the view is for
static unsigned lyrics_generation; // stale answers from the loader are dropped
static int lyrics_lit = -1;		   // the line drawn as being sung
static uint32_t lyrics_user_until; // no following until then: a finger is reading
static bool lyrics_centred;		   // the lit line is where it belongs
static lv_image_dsc_t lyrics_mask;
static uint8_t *lyrics_mask_pixels;
static int lyrics_view_h;

// Timed lines have room above the first and below the last, so either can be
// brought to the middle; untimed ones read from the top.
static void lyrics_pad(void) {
	int around = lyrics_cur.synced ? lyrics_view_h / 2 - 20 : LYRICS_FADE_PX / 2;
	lv_obj_set_style_pad_top(lyrics_view, around, 0);
	lv_obj_set_style_pad_bottom(lyrics_view, lyrics_cur.synced ? around : LYRICS_FADE_PX, 0);
}

// An A8 mask the size of the column, opaque but for a ramp at the top and at
// the bottom. Built again only when the size changes.
static void lyrics_mask_build(int w, int h) {
	if (lyrics_mask_pixels && (int)lyrics_mask.header.w == w && (int)lyrics_mask.header.h == h) {
		return;
	}
	if (lyrics_view) {
		lv_obj_set_style_bitmap_mask_src(lyrics_view, NULL, 0);
	}
	free(lyrics_mask_pixels);
	lyrics_mask_pixels = NULL;
	if (w <= 0 || h <= 2 * LYRICS_FADE_PX) {
		return;
	}
	lyrics_mask_pixels = malloc((size_t)w * (size_t)h);
	if (!lyrics_mask_pixels) {
		return;
	}
	for (int y = 0; y < h; y++) {
		int edge = y < h - 1 - y ? y : h - 1 - y;
		uint8_t a = edge >= LYRICS_FADE_PX ? 255 : (uint8_t)(edge * 255 / LYRICS_FADE_PX);
		memset(lyrics_mask_pixels + (size_t)y * (size_t)w, a, (size_t)w);
	}
	memset(&lyrics_mask, 0, sizeof(lyrics_mask));
	lyrics_mask.header.magic = LV_IMAGE_HEADER_MAGIC;
	lyrics_mask.header.cf = LV_COLOR_FORMAT_A8;
	lyrics_mask.header.w = (uint32_t)w;
	lyrics_mask.header.h = (uint32_t)h;
	lyrics_mask.header.stride = (uint32_t)w;
	lyrics_mask.data = lyrics_mask_pixels;
	lyrics_mask.data_size = (uint32_t)((size_t)w * (size_t)h);
	lv_obj_set_style_bitmap_mask_src(lyrics_view, &lyrics_mask, 0);
}

static void lyrics_note_show(const char *tag) {
	if (!lyrics_note) {
		return;
	}
	if (tag) {
		lv_label_set_text(lyrics_note, tr(tag));
		lv_obj_set_hidden(lyrics_note, false);
	} else {
		lv_obj_set_hidden(lyrics_note, true);
	}
}

// The column's scroll position, for its step animation.
static void lyrics_scroll_exec(void *obj, int32_t y) { lv_obj_scroll_to_y(obj, y, LV_ANIM_OFF); }

static const char *lyrics_display_text(const char *text, bool strip_prefix) {
	if (strip_prefix && strncmp(text, "v1:", 3) == 0) {
		text += 3;
		if (*text == ' ') {
			text++;
		}
	}
	return *text ? text : " ";
}

void player_lyrics_refresh_text(void) {
	if (!lyrics_view || !lyrics_loaded) {
		return;
	}
	bool strip_prefix = config_get_bool("player", "lyrics_strip_v1", false);
	for (int i = 0; i < lyrics_cur.count; i++) {
		lv_label_set_text(lv_obj_get_child(lyrics_view, i), lyrics_display_text(lyrics_cur.lines[i].text, strip_prefix));
	}
	lyrics_centred = false;
}

// The column's lines, one label each, from lyrics_cur.
static void lyrics_fill(void) {
	if (!lyrics_view) {
		return;
	}
	lv_obj_clean(lyrics_view);
	lyrics_pad();
	lyrics_lit = -1;
	lyrics_user_until = 0;
	lyrics_centred = false;
	lv_anim_delete(lyrics_view, lyrics_scroll_exec);
	lv_obj_scroll_to_y(lyrics_view, 0, LV_ANIM_OFF);

	if (!lyrics_loaded) {
		lyrics_note_show(NULL); // still being read
		return;
	}
	if (lyrics_cur.count == 0) {
		lyrics_note_show("lyrics_none");
		return;
	}
	lyrics_note_show(NULL);

	bool strip_prefix = config_get_bool("player", "lyrics_strip_v1", false);
	for (int i = 0; i < lyrics_cur.count; i++) {
		lv_obj_t *line = lv_label_create(lyrics_view);
		lv_label_set_text(line, lyrics_display_text(lyrics_cur.lines[i].text, strip_prefix));
		lv_label_set_long_mode(line, LV_LABEL_LONG_WRAP);
		lv_obj_set_width(line, lv_pct(100));
		lv_obj_set_style_text_align(line, LV_TEXT_ALIGN_CENTER, 0);
		lv_obj_set_style_text_font(line, &font_ui_26, 0);
		lv_obj_set_style_text_opa(line, lyrics_cur.synced ? LYRICS_DIM_OPA : LV_OPA_COVER, 0);
		lv_obj_set_event_bubble(line, true);
		lv_obj_set_clickable(line, false);
	}
}

typedef struct {
	unsigned generation;
	char path[1024];
	char title[256];
	lyrics_t lyrics;
	bool found;
} lyrics_job_t;

static void lyrics_settle(void);

static void lyrics_arrived(void *user) {
	lyrics_job_t *job = user;
	if (job->generation == lyrics_generation && strcmp(job->path, lyrics_path) == 0) {
		lyrics_free(&lyrics_cur);
		lyrics_cur = job->lyrics; // handed over, found or empty
		lyrics_loaded = true;
		lyrics_fill();
		lyrics_settle();
	} else {
		lyrics_free(&job->lyrics);
	}
	free(job);
}

static void *lyrics_worker(void *arg) {
	lyrics_job_t *job = arg;
	job->found = lyrics_load(job->path, job->title, &job->lyrics);
	if (!gui_post(lyrics_arrived, job)) {
		lyrics_free(&job->lyrics);
		free(job);
	}
	return NULL;
}

// Only a file on the card has words to show.
static bool lyrics_available(void) {
	device_state_t state;
	device_state_get(&state);
	return playing_local_file(&state);
}

// The page is up, or on its way in or out under a finger.
static bool lyrics_on_screen(void) { return lyrics_pane && !lv_obj_is_hidden(lyrics_pane); }

// Words being read are not an idle screen: while the lyrics are up on an open
// player, the idle timer does not blank the panel under them. Asked again
// wherever either half changes; the hold itself ignores a call that changes
// nothing.
static void lyrics_screen_hold_update(void) { power_hold_screen_for_view(sheet_open && lyrics_on_screen()); }

// The words of the file playing are known before any swipe: on a track with
// none the swipe asks to download them, and the page goes away by itself on
// one.
static bool lyrics_has_words(void) { return lyrics_loaded && lyrics_cur.count > 0; }

// The lyrics of the file playing, read on a thread of their own as soon as it
// starts: the tags of a FLAC are read whole, pictures included, and that is
// not the interface's to wait for. Asked again only when the file changes.
static void lyrics_request(const device_state_t *state) {
	if (!state->current_file[0] || !playing_local_file(state)) {
		return;
	}
	if (strcmp(state->current_file, lyrics_path) == 0) {
		return;
	}
	snprintf(lyrics_path, sizeof(lyrics_path), "%s", state->current_file);
	lyrics_free(&lyrics_cur);
	lyrics_loaded = false;
	lyrics_generation++;
	lyrics_fill();

	lyrics_job_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	job->generation = lyrics_generation;
	snprintf(job->path, sizeof(job->path), "%s", state->current_file);
	snprintf(job->title, sizeof(job->title), "%s", state->metadata.title);
	pthread_t thread;
	if (pthread_create(&thread, NULL, lyrics_worker, job) == 0) {
		pthread_detach(thread);
	} else {
		free(job);
	}
}

// Brings `label` to the middle of the column, always in the same short time
// whatever the distance, so the words step up like a typewriter's paper.
static void lyrics_centre(lv_obj_t *label) {
	lv_obj_update_layout(lyrics_view);
	lv_area_t line_area;
	lv_area_t view_area;
	lv_obj_get_coords(label, &line_area);
	lv_obj_get_coords(lyrics_view, &view_area);
	int32_t from = lv_obj_get_scroll_y(lyrics_view);
	int32_t to = from + (line_area.y1 + line_area.y2) / 2 - (view_area.y1 + view_area.y2) / 2;
	if (to < 0) {
		to = 0;
	}

	lv_anim_delete(lyrics_view, lyrics_scroll_exec);
	if (to == from) {
		return;
	}
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, lyrics_view);
	lv_anim_set_exec_cb(&a, lyrics_scroll_exec);
	lv_anim_set_values(&a, from, to);
	lv_anim_set_duration(&a, LYRICS_STEP_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_start(&a);
}

static void lyrics_paint_line(int index, bool lit) {
	if (!lyrics_view || index < 0 || index >= (int)lv_obj_get_child_count(lyrics_view)) {
		return;
	}
	lv_obj_t *label = lv_obj_get_child(lyrics_view, index);
	// Unlit, the line wears the column's colour (see lyrics_ink_sync()).
	if (lit) {
		lv_obj_set_style_text_color(label, chrome_accent(), 0);
	} else {
		lv_obj_remove_local_style_prop(label, LV_STYLE_TEXT_COLOR, 0);
	}
	lv_obj_set_style_text_opa(label, lit ? LV_OPA_COVER : LYRICS_DIM_OPA, 0);
}

static void lyrics_repaint_lit(void) { lyrics_paint_line(lyrics_lit, true); }

// The line being sung, lit and held in the middle of the column. Once a
// finger has scrolled the words, the column comes back to it a few seconds
// after the finger stops -- or, with the music paused, once it plays again:
// until then the words stay where the finger left them.
static void lyrics_follow(double seconds) {
	if (!lyrics_on_screen() || !lyrics_view || !lyrics_cur.synced || lyrics_cur.count == 0) {
		return;
	}
	int32_t ms = (int32_t)(seconds * 1000.0);
	if (lyrics_tap_ms >= 0) {
		// Until the player reports a position near the tapped line, the one
		// it reports is from before the jump: following it would send the
		// column back there and then forward again.
		if ((int32_t)(lv_tick_get() - lyrics_tap_until) < 0 && LV_ABS(ms - lyrics_tap_ms) > 1500) {
			return;
		}
		lyrics_tap_ms = -1;
	}
	int line = lyrics_line_at(&lyrics_cur, ms);
	if (line != lyrics_lit) {
		lyrics_paint_line(lyrics_lit, false);
		lyrics_lit = line;
		lyrics_paint_line(line, true);
		lyrics_centred = false;
	}

	if (lyrics_centred) {
		return;
	}
	if (lyrics_user_until &&
		((int32_t)(lv_tick_get() - lyrics_user_until) < 0 || audio_get_status() != AUDIO_STATUS_PLAYING)) {
		return;
	}
	lyrics_user_until = 0;
	lyrics_centred = true;
	if (line >= 0 && line < (int)lv_obj_get_child_count(lyrics_view)) {
		lyrics_centre(lv_obj_get_child(lyrics_view, line));
	} else {
		lyrics_centre(lv_obj_get_child(lyrics_view, 0));
	}
}

static void lyrics_scroll_cb(lv_event_t *e) {
	(void)e;
	// A finger, not the column following the music: that scrolls from a timer.
	if (lv_indev_active()) {
		lv_anim_delete(lyrics_view, lyrics_scroll_exec);
		lyrics_user_until = lv_tick_get() + LYRICS_USER_HOLD_MS;
		lyrics_centred = false;
	}
}

static void preview_reflection_opacity(void) {
	if (preview_reflection.pixels) {
		lv_obj_set_style_image_opa(zune_bg_preview, current_backdrop.pixels ? preview_opacity : LV_OPA_COVER, 0);
	}
}

static void lyrics_ink_sync(void) {
	if (!lyrics_pane) {
		return;
	}
	// The words are white over a blurred sleeve, and in the theme's own
	// colour over the page's own background where there is no picture.
	lv_color_t ink = current_backdrop.pixels ? lv_color_white() : theme()->text_primary;
	lv_obj_set_style_text_color(lyrics_view, ink, 0);
	lv_obj_set_style_text_color(lyrics_note, ink, 0);
}

// What travels with the sleeve: it goes out to the left as the words come in.
static void lyrics_shift(lv_obj_t *obj, int32_t x) {
	if (!obj) {
		return;
	}
	if (x == 0) {
		lv_obj_remove_local_style_prop(obj, LV_STYLE_TRANSLATE_X, 0);
	} else {
		lv_obj_set_style_translate_x(obj, x, 0);
	}
}

// The button at the top right while the words are all the way in: it looks them
// up on LRCLIB again, to pick others in their place.
#define LYRICS_FIND_BTN 56
static lv_obj_t *lyrics_find_btn;
static lv_obj_t *lyrics_find_icon;

static void lyrics_find_sync(bool full) {
	if (!lyrics_find_btn) {
		return;
	}
	bool show = full && lyrics_now;
	if (!show) {
		lv_obj_set_hidden(lyrics_find_btn, true);
		return;
	}
	lv_obj_set_pos(lyrics_find_btn, page_w - LYRICS_MARGIN - LYRICS_FIND_BTN,
				   zune_places().names_y - 40 - LYRICS_FIND_BTN / 2); // under the clock
	lv_obj_set_style_image_recolor(lyrics_find_icon, current_backdrop.pixels ? lv_color_white() : theme()->text_primary, 0);
	lv_obj_set_hidden(lyrics_find_btn, false);
	lv_obj_move_foreground(lyrics_find_btn);
}

// Everything the swipe moves, at `progress` of the way from the sleeve (0)
// to the words (LYRICS_FULL).
static void lyrics_progress_apply(int32_t progress) {
	if (!lyrics_pane) {
		return;
	}
	if (progress < 0) {
		progress = 0;
	}
	if (progress > LYRICS_FULL) {
		progress = LYRICS_FULL;
	}
	lyrics_progress = progress;
	lyrics_find_sync(progress == LYRICS_FULL);
	bool rest = progress == 0;
	int32_t travel = page_w - lyrics_pane_x;

	if (rest) {
		lv_obj_set_hidden(lyrics_pane, true);
	} else if (lv_obj_is_hidden(lyrics_pane)) {
		lv_obj_set_hidden(lyrics_pane, false);
		lv_obj_move_foreground(lyrics_pane);
	}
	lyrics_screen_hold_update();
	lv_obj_set_x(lyrics_pane, lyrics_pane_x + travel * (LYRICS_FULL - progress) / LYRICS_FULL);

	int32_t away = -(int32_t)page_w * progress / LYRICS_FULL;
	lyrics_shift(zune_cover, away);
	lyrics_shift(zune_cover_preview, away);
	lyrics_shift(zune_empty, away);
	lyrics_shift(zune_page, away);
}

// While the page moves, the fade at its edges is left off: it is drawn by
// rendering the column into a layer of its own and masking it, which is fine
// once a scroll step and far too much for every frame of a swipe.
static void lyrics_fade(bool on) {
	if (lyrics_view && lyrics_mask_pixels) {
		lv_obj_set_style_bitmap_mask_src(lyrics_view, on ? &lyrics_mask : NULL, 0);
	}
}

static void lyrics_progress_exec(void *obj, int32_t value) {
	(void)obj;
	lyrics_progress_apply(value);
}

static void lyrics_slid_cb(lv_anim_t *a) {
	(void)a;
	lyrics_fade(true);
}

static void lyrics_slide_to(int32_t progress) {
	lv_anim_delete(lyrics_pane, lyrics_progress_exec);
	if (lyrics_progress == progress) {
		lyrics_progress_apply(progress);
		lyrics_fade(true);
		return;
	}
	lyrics_fade(false);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, lyrics_pane);
	lv_anim_set_exec_cb(&a, lyrics_progress_exec);
	lv_anim_set_values(&a, lyrics_progress, progress);
	lv_anim_set_duration(&a, LYRICS_SLIDE_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, lyrics_slid_cb);
	lv_anim_start(&a);
}

// Where the page goes: over everything between the ring at the top and those at
// the bottom. A station has no words, and no page.
static void lyrics_layout(void) {
	if (!lyrics_pane) {
		return;
	}
	lv_anim_delete(lyrics_pane, lyrics_progress_exec);
	if (!zune_on) {
		lyrics_progress_apply(0);
		return;
	}
	zune_places_t z = zune_places();
	int w = page_w - 2 * LYRICS_MARGIN;
	int h = z.foot_y - ZUNE_GAP - z.names_y;
	lyrics_pane_x = LYRICS_MARGIN;

	lv_obj_set_y(lyrics_pane, z.names_y);
	lv_obj_set_size(lyrics_pane, w, h);
	lv_obj_set_pos(lyrics_view, 0, 0);
	lv_obj_set_size(lyrics_view, w, h);
	lyrics_view_h = h;
	lyrics_pad();
	lyrics_mask_build(w, h);
	lv_obj_set_size(lyrics_note, w, LV_SIZE_CONTENT);
	lv_obj_set_pos(lyrics_note, 0, h / 2 - 20);

	lyrics_progress_apply(lyrics_now ? LYRICS_FULL : 0);
	lyrics_ink_sync();
}

// Brings the page up, or puts it away, and remembers it either way: it stays
// up from one track to the next.
static void lyrics_commit(bool on) {
	lyrics_wanted = on;
	device_state_t state;
	device_state_get(&state);
	lyrics_allowed = on && playing_local_file(&state);
	lyrics_now = lyrics_allowed && lyrics_has_words();
	if (lyrics_now) {
		lyrics_slide_to(LYRICS_FULL);
		lyrics_request(&state);
		lyrics_follow(state.progress_current_secs);
	} else {
		lyrics_slide_to(0);
	}
}

// The words for the file playing have been read: a page wanted and up stays
// up if there are any and goes if there are none; one wanted and put away for
// a track without words comes back on the first track that has some.
static void lyrics_settle(void) {
	bool now = lyrics_allowed && lyrics_has_words();
	if (now == lyrics_now || !lyrics_pane) {
		return;
	}
	lyrics_now = now;
	lyrics_slide_to(now ? LYRICS_FULL : 0);
	if (now) {
		device_state_t state;
		device_state_get(&state);
		lyrics_follow(state.progress_current_secs);
	}
}

// ---------------------------------------------------------------------------
// Words from LRCLIB, for a file with none
// ---------------------------------------------------------------------------

typedef struct {
	char path[1024];
	char title[256];
	char artist[256];
	char album[256];
	int duration;
	lrclib_result_t result;
	lrclib_record_t *records;
	int count;
} lyrics_fetch_t;

static bool lyrics_fetching; // one search at a time

void player_lyrics_reload(const char *path) {
	device_state_t state;
	device_state_get(&state);
	if (!path || strcmp(state.current_file, path) != 0) {
		return;
	}
	// Read again, from the .lrc now beside the file. Words that were up stay up
	// and change in place; otherwise the page is wanted, and comes in when the
	// words arrive (lyrics_settle()).
	bool up = lyrics_now;
	lyrics_path[0] = '\0';
	lyrics_request(&state);
	if (!up) {
		lyrics_commit(true);
	}
}

static void lyrics_fetched(void *user) {
	lyrics_fetch_t *job = user;
	lyrics_fetching = false;
	toast_busy_end();

	switch (job->result) {
	case LRCLIB_OK: {
		// The list is for the track it was asked about, over the player it was
		// asked from; with either gone it is no longer wanted.
		device_state_t state;
		device_state_get(&state);
		if (sheet_open && strcmp(state.current_file, job->path) == 0) {
			lyricsearch_open(job->path, job->records, job->count);
			job->records = NULL;
		}
		break;
	}
	case LRCLIB_INSTRUMENTAL:
		toast_plain("lyrics_instrumental");
		break;
	case LRCLIB_NOT_FOUND:
		toast_plain("lyrics_not_found");
		break;
	case LRCLIB_NO_TAGS:
		toast_error("lyrics_no_tags");
		break;
	default:
		toast_error("lyrics_download_failed");
		break;
	}
	lrclib_free(job->records, job->count);
	free(job);
}

static void *lyrics_fetch_worker(void *arg) {
	lyrics_fetch_t *job = arg;
	job->result = lrclib_search(job->title, job->artist, job->album, job->duration, &job->records, &job->count);
	if (!gui_post(lyrics_fetched, job)) {
		lrclib_free(job->records, job->count);
		free(job);
	}
	return NULL;
}

static void lyrics_search_run(void);

// ---------------------------------------------------------------------------
// Wi-Fi switched on for a search
//
// With Wi-Fi off the question offers to switch it on instead of searching; the
// search then starts by itself once the link has an address, for the file that
// was playing when the question was answered.
// ---------------------------------------------------------------------------

#define LYRICS_WIFI_POLL_MS 500
#define LYRICS_WIFI_WAIT_MS 30000

static lv_timer_t *lyrics_wifi_timer;
static uint32_t lyrics_wifi_since;
static char lyrics_wifi_path[1024];

static bool lyrics_wifi_online(void) {
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	return wifi.state == WIFI_STATE_CONNECTED && wifi.ip[0] != '\0';
}

static void lyrics_wifi_wait_end(void) {
	if (lyrics_wifi_timer) {
		lv_timer_delete(lyrics_wifi_timer);
		lyrics_wifi_timer = NULL;
	}
}

static void lyrics_wifi_tick_cb(lv_timer_t *t) {
	(void)t;
	device_state_t state;
	device_state_get(&state);
	// Another track, or Wi-Fi switched off again: the search is no longer wanted.
	if (!wifi_get_enabled() || strcmp(state.current_file, lyrics_wifi_path) != 0) {
		lyrics_wifi_wait_end();
		toast_busy_end();
		return;
	}
	if (lyrics_wifi_online()) {
		lyrics_wifi_wait_end();
		toast_busy_end();
		lyrics_search_run();
		return;
	}
	if (lv_tick_elaps(lyrics_wifi_since) >= LYRICS_WIFI_WAIT_MS) {
		lyrics_wifi_wait_end();
		toast_busy_end();
		toast_error("lyrics_wifi_failed");
	}
}

static void lyrics_enable_wifi_cb(void *user) {
	(void)user;
	device_state_t state;
	device_state_get(&state);
	if (!state.current_file[0] || !playing_local_file(&state)) {
		return;
	}
	snprintf(lyrics_wifi_path, sizeof(lyrics_wifi_path), "%s", state.current_file);
	wifi_set_enabled(true);
	lyrics_wifi_since = lv_tick_get();
	if (!lyrics_wifi_timer) {
		lyrics_wifi_timer = lv_timer_create(lyrics_wifi_tick_cb, LYRICS_WIFI_POLL_MS, NULL);
	}
	toast_busy_dismissable("lyrics_wifi_connecting");
}

// Wi-Fi is off and can be switched on: the question offers that in place of
// the search.
static bool lyrics_offer_wifi(void) {
	if (lyrics_wifi_timer) {
		toast_busy_dismissable("lyrics_wifi_connecting");
		return true;
	}
	if (wifi_get_enabled() || !wifi_available()) {
		return false;
	}
	confirm_show("lyrics_download_title", "lyrics_wifi_off_note", "lyrics_enable_wifi", lyrics_enable_wifi_cb, NULL);
	return true;
}

// The file playing looked up on LRCLIB, on a thread of its own; what is found
// is listed to pick from.
static void lyrics_search_start(void) {
	if (!lyrics_fetching && lyrics_offer_wifi()) {
		return;
	}
	lyrics_search_run();
}

static void lyrics_search_run(void) {
	if (lyrics_fetching) {
		toast_busy_dismissable("lyrics_downloading");
		return;
	}
	wifi_status_t wifi;
	wifi_get_status(&wifi);
	if (wifi.state != WIFI_STATE_CONNECTED) {
		toast_error("lyrics_no_wifi");
		return;
	}
	device_state_t state;
	device_state_get(&state);
	if (!state.current_file[0] || !playing_local_file(&state)) {
		return;
	}

	lyrics_fetch_t *job = calloc(1, sizeof(*job));
	if (!job) {
		return;
	}
	snprintf(job->path, sizeof(job->path), "%s", state.current_file);
	snprintf(job->title, sizeof(job->title), "%s", state.metadata.title);
	// The track's own performer is who LRCLIB files it under; the album's
	// artist only when the track names none.
	snprintf(job->artist, sizeof(job->artist), "%s", state.metadata.artist[0] ? state.metadata.artist : state.metadata.album_artist);
	snprintf(job->album, sizeof(job->album), "%s", state.metadata.album);
	job->duration = (int)(state.progress_total_secs + 0.5);

	pthread_t thread;
	if (pthread_create(&thread, NULL, lyrics_fetch_worker, job) != 0) {
		free(job);
		return;
	}
	pthread_detach(thread);
	lyrics_fetching = true;
	// A tap puts the spinner away while LRCLIB is asked again after a failure;
	// the list still opens when the answer comes.
	toast_busy_dismissable("lyrics_downloading");
}

// The answer to the question below.
static void lyrics_download_cb(void *user) {
	(void)user;
	lyrics_search_start();
}

// The button over the words: other words for the same file, in their place.
static void lyrics_find_cb(lv_event_t *e) {
	(void)e;
	if (player_sheet_drag_active()) {
		return;
	}
	lyrics_search_start();
}

// A swipe to the words of a file that has none.
static void lyrics_offer_download(void) {
	if (lyrics_fetching) {
		toast_busy_dismissable("lyrics_downloading");
		return;
	}
	if (lyrics_offer_wifi()) {
		return;
	}
	confirm_show("lyrics_download_title", "lyrics_download_note", "lyrics_download", lyrics_download_cb, NULL);
}

// The swipe that pulls the page in (on the sleeve, right to left) or pushes it
// out (on the words, left to right). `opening` is the user data. Sideways
// only: a movement that reads as vertical is the column being scrolled, and
// a swipe the other way on the sleeve is the player being put away.
static bool lyrics_swiped; // the release that ends a swipe is not a tap on a line

static void artist_clicked_cb(lv_event_t *e) {
	if (!sheet_open || player_sheet_drag_active() || lyrics_swiped) {
		return;
	}
	device_state_t state;
	device_state_get(&state);
	if (state.live || !state.current_file[0]) {
		return;
	}
	const char *shown = metadata_shown_artist(&state.metadata); // the page has it in capitals, which is not the name
	if (!shown[0]) {
		return;
	}
	if (!library_is_open()) {
		gui_notify_no_card();
		return;
	}

	const char *credited = metadata_shown_artist(&state.metadata);
	library_filter_t preferred = credited == state.metadata.album_artist && strcmp(shown, credited) == 0
									 ? LIBRARY_FILTER_ALBUM_ARTIST : LIBRARY_FILTER_ARTIST;
	library_filter_t other = preferred == LIBRARY_FILTER_ARTIST ? LIBRARY_FILTER_ALBUM_ARTIST : LIBRARY_FILTER_ARTIST;
	library_filter_t filter = library_artist_has_tracks(shown, preferred) ? preferred : other;
	if (filter == other && !library_artist_has_tracks(shown, other)) {
		gui_notify_popup("No tracks by this artist in the library.");
		return;
	}
	char name[sizeof(state.metadata.artist)];
	snprintf(name, sizeof(name), "%s", shown);
	player_sheet_close(false);
	medialist_open_artist_filtered(name, filter);
	if (!medialist_step_back_to_player()) {
		switcher_set_player_return(lv_screen_active());
	}
}

static void lyrics_swiped_clear_cb(void *unused) {
	(void)unused;
	lyrics_swiped = false;
}

static void lyrics_drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	static bool engaged;
	static bool asking; // no words to pull in: the swipe offers to download them

	bool opening = (bool)(uintptr_t)lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	if (!indev || !lyrics_pane) {
		return;
	}

	if (code == LV_EVENT_PRESSED) {
		tracking = opening ? !lyrics_now && lyrics_available() && lyrics_loaded && !zune_on_sleeve() && lv_obj_is_hidden(zune_ctl) : lyrics_now;
		asking = opening && !lyrics_has_words();
		engaged = false;
		lv_indev_get_point(indev, &start);
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t p;
	lv_indev_get_point(indev, &p);
	int dx = p.x - start.x;
	int dy = p.y - start.y;

	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			if (lv_indev_get_scroll_obj(indev)) {
				tracking = false; // the column is being scrolled
				return;
			}
			if (LV_ABS(dy) >= LYRICS_DRAG_PX && LV_ABS(dy) > LV_ABS(dx)) {
				tracking = false;
				return;
			}
			if (LV_ABS(dx) < LYRICS_DRAG_PX || LV_ABS(dx) < 2 * LV_ABS(dy)) {
				return;
			}
			if ((opening && dx > 0) || (!opening && dx < 0)) {
				tracking = false; // the other way: not this gesture
				return;
			}
			engaged = true;
			lyrics_swiped = true;
			if (asking) {
				return; // the sleeve stays: there is no page to bring
			}
			lv_anim_delete(lyrics_pane, lyrics_progress_exec);
			lyrics_fade(false);
			if (opening) {
				lyrics_progress_apply(1); // up, so the request below finds it on screen
				device_state_t state;
				device_state_get(&state);
				lyrics_request(&state);
				lyrics_follow(state.progress_current_secs);
			}
		}
		if (asking) {
			return;
		}
		int32_t moved = (int32_t)dx * LYRICS_FULL / page_w;
		lyrics_progress_apply(opening ? -moved : LYRICS_FULL - moved);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (!engaged) {
			return;
		}
		engaged = false;
		bool far = LV_ABS(dx) > page_w / LYRICS_COMMIT_FRACTION;
		if (asking) {
			if (far) {
				lyrics_offer_download();
			}
		} else {
			lyrics_commit(opening ? far : !far);
		}
		// Cleared after this gesture's CLICKED has been seen, as for the sheet.
		lv_async_call(lyrics_swiped_clear_cb, NULL);
	}
}

// A tap on a timed line plays from where it is sung.
static void lyrics_tap_cb(lv_event_t *e) {
	(void)e;
	if (!lyrics_swiped && !lyrics_cur.synced && !player_sheet_drag_active()) {
		zune_ctl_show(true); // no line to go to
		return;
	}
	if (lyrics_swiped || !lyrics_cur.synced || !lyrics_view) {
		return;
	}
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	uint32_t count = lv_obj_get_child_count(lyrics_view);
	for (uint32_t i = 0; i < count && i < (uint32_t)lyrics_cur.count; i++) {
		lv_area_t area;
		lv_obj_get_coords(lv_obj_get_child(lyrics_view, i), &area);
		// The gap between two lines belongs to the one above it.
		if (p.y >= area.y1 && p.y <= area.y2 + LYRICS_LINE_GAP) {
			int32_t ms = lyrics_cur.lines[i].ms;
			if (ms < 0) {
				return;
			}
			device_state_seek((double)ms / 1000.0);
			// Back to following at once: the finger chose this line.
			lyrics_user_until = 0;
			lyrics_centred = false;
			lyrics_follow((double)ms / 1000.0);
			lyrics_tap_ms = ms;
			lyrics_tap_until = lv_tick_get() + LYRICS_TAP_WAIT_MS;
			return;
		}
	}
}

static void lyrics_build(void) {
	lyrics_pane = lv_obj_create(cover_panel);
	lv_obj_remove_style_all(lyrics_pane);
	lv_obj_set_ignore_layout(lyrics_pane, true);
	lv_obj_set_scrollable(lyrics_pane, false);
	// Presses on the page outside the column go to the sleeve under it.
	lv_obj_set_clickable(lyrics_pane, false);
	lv_obj_set_hidden(lyrics_pane, true);

	lyrics_view = lv_obj_create(lyrics_pane);
	lv_obj_remove_style_all(lyrics_view);
	lv_obj_set_ignore_layout(lyrics_view, true);
	lv_obj_set_flex_flow(lyrics_view, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(lyrics_view, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_row(lyrics_view, LYRICS_LINE_GAP, 0);
	lv_obj_set_style_pad_hor(lyrics_view, 8, 0);
	lv_obj_set_scroll_dir(lyrics_view, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(lyrics_view, LV_SCROLLBAR_MODE_OFF);
	lv_obj_add_event_cb(lyrics_view, lyrics_scroll_cb, LV_EVENT_SCROLL_BEGIN, NULL);
	lv_obj_add_event_cb(lyrics_view, lyrics_tap_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(lyrics_view, lyrics_drag_cb, LV_EVENT_PRESSED, (void *)(uintptr_t) false);
	lv_obj_add_event_cb(lyrics_view, lyrics_drag_cb, LV_EVENT_PRESSING, (void *)(uintptr_t) false);
	lv_obj_add_event_cb(lyrics_view, lyrics_drag_cb, LV_EVENT_RELEASED, (void *)(uintptr_t) false);
	lv_obj_add_event_cb(lyrics_view, lyrics_drag_cb, LV_EVENT_PRESS_LOST, (void *)(uintptr_t) false);

	lyrics_note = lv_label_create(lyrics_pane);
	lv_obj_set_ignore_layout(lyrics_note, true);
	lv_label_set_long_mode(lyrics_note, LV_LABEL_LONG_WRAP);
	lv_obj_set_style_text_align(lyrics_note, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_set_style_text_font(lyrics_note, &font_ui_24, 0);
	lv_obj_set_style_text_color(lyrics_note, lv_color_white(), 0);
	lv_obj_set_style_text_opa(lyrics_note, LV_OPA_70, 0);
	lv_obj_set_hidden(lyrics_note, true);

	lyrics_find_btn = lv_btn_create(player_screen);
	lv_obj_set_ignore_layout(lyrics_find_btn, true);
	lv_obj_set_size(lyrics_find_btn, LYRICS_FIND_BTN, LYRICS_FIND_BTN);
	lv_obj_set_style_bg_opa(lyrics_find_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_shadow_width(lyrics_find_btn, 0, 0);
	lv_obj_set_style_border_width(lyrics_find_btn, 0, 0);
	lv_obj_set_ext_click_area(lyrics_find_btn, CORNER_BTN_EXT_CLICK);
	lv_obj_add_event_cb(lyrics_find_btn, lyrics_find_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_hidden(lyrics_find_btn, true);
	lyrics_find_icon = lv_image_create(lyrics_find_btn);
	lv_image_set_src(lyrics_find_icon, &icon_lyrics_search);
	lv_obj_add_style(lyrics_find_icon, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(lyrics_find_icon, LV_OPA_COVER, 0);
	lv_obj_center(lyrics_find_icon);

	// The sleeve is where the page is pulled in from.
	lv_obj_add_event_cb(cover_panel, lyrics_drag_cb, LV_EVENT_PRESSED, (void *)(uintptr_t) true);
	lv_obj_add_event_cb(cover_panel, lyrics_drag_cb, LV_EVENT_PRESSING, (void *)(uintptr_t) true);
	lv_obj_add_event_cb(cover_panel, lyrics_drag_cb, LV_EVENT_RELEASED, (void *)(uintptr_t) true);
	lv_obj_add_event_cb(cover_panel, lyrics_drag_cb, LV_EVENT_PRESS_LOST, (void *)(uintptr_t) true);
}

static void zune_place(void) {
	zune_places_t z = zune_places();
	// The sleeve, the preview that stands in while it is decoded, and the square
	// for a track with no artwork.
	zune_cover_size = z.cover_size;
	lv_obj_t *const squares[] = {zune_cover, zune_cover_preview, zune_empty};
	for (size_t i = 0; i < sizeof(squares) / sizeof(squares[0]); i++) {
		lv_obj_set_size(squares[i], z.cover_size, z.cover_size);
		lv_obj_set_pos(squares[i], ZUNE_LEFT, z.cover_y);
	}

	int wide = page_w - 2 * ZUNE_LEFT;
	lv_obj_set_pos(song_artist_label, ZUNE_LEFT, z.names_y);
	lv_obj_set_width(song_artist_label, wide);
	lv_obj_set_pos(zune_album, ZUNE_LEFT, z.names_y + ZUNE_NAME_STEP);
	lv_obj_set_width(zune_album, wide);
	lv_obj_set_pos(song_title_label, ZUNE_LEFT, z.title_y);
	lv_obj_set_width(song_title_label, wide);

	lv_obj_set_pos(progress_slider, ZUNE_LEFT, z.bar_y);
	lv_obj_set_size(progress_slider, z.cover_size, ZUNE_BAR_H);
	lv_obj_set_pos(below_slider_obj, ZUNE_LEFT, z.bar_y + ZUNE_BAR_H + 3);
	lv_obj_set_width(below_slider_obj, z.cover_size);
	lv_obj_set_pos(zune_lyrics, ZUNE_LEFT + z.cover_size + 16, z.cover_y + z.cover_size - ZUNE_RING);
	lv_obj_set_pos(zune_next_box, ZUNE_NEXT_X, z.next_y);
	lv_obj_set_size(zune_next_box, page_w - ZUNE_NEXT_X - ZUNE_LEFT, ZUNE_NEXT * ZUNE_NEXT_STEP);

	lv_obj_t *const feet[] = {zune_shuffle, speed_btn_obj, repeat_btn_obj, fav_btn_obj};
	const lv_align_t sides[] = {LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_MID, LV_ALIGN_TOP_RIGHT};
	const int insets[] = {ZUNE_LEFT, ZUNE_LEFT, 0, -ZUNE_LEFT};
	for (int i = 0; i < 4; i++) {
		lv_obj_align(feet[i], sides[i], insets[i], z.foot_y);
	}

	lv_obj_set_pos(zune_back, z.ring_x, z.ring_y);
	lv_obj_set_size(zune_back, z.ring_size, z.ring_size);
	lv_obj_set_style_border_width(zune_back, z.ring_w, 0);

	// The controls, across the whole screen.
	int up = page_h * 3 / 10, out = page_w * 7 / 20;
	lv_obj_align(play_btn, LV_ALIGN_CENTER, 0, 0);
	lv_obj_align(prev_btn_obj, LV_ALIGN_CENTER, -out, 0);
	lv_obj_align(next_btn_obj, LV_ALIGN_CENTER, out, 0);
	lv_obj_align(zune_louder, LV_ALIGN_CENTER, 0, -up);
	lv_obj_align(zune_softer, LV_ALIGN_CENTER, 0, up);
	lv_obj_align(zune_volume, LV_ALIGN_LEFT_MID, 20, -up);
	lv_obj_align(zune_volume_word, LV_ALIGN_CENTER, 0, up + 30);
	lv_obj_align(format_label, LV_ALIGN_LEFT_MID, ZUNE_LEFT, up + 30);
	lv_obj_align(queue_position_label, LV_ALIGN_RIGHT_MID, -ZUNE_LEFT, up + 30);
	lv_obj_align(zune_ctl_artist, LV_ALIGN_BOTTOM_LEFT, ZUNE_LEFT, -54);
	lv_obj_align(zune_ctl_title, LV_ALIGN_BOTTOM_LEFT, ZUNE_LEFT, -14);
	lv_obj_align(more_btn_obj, LV_ALIGN_BOTTOM_RIGHT, -ZUNE_LEFT, -ZUNE_FOOT);

	lv_obj_align(podcast_badge, LV_ALIGN_TOP_LEFT, ZUNE_LEFT + z.cover_size - icon_podcast_badge.header.w - 8, z.cover_y + 8);
}

// Points the sleeve and the background at the pictures there are.
static void zune_cover_refresh(void) {
	bool full = current_cover.pixels != NULL;
	bool preview = cover_preview.pixels != NULL;
	lv_image_set_src(zune_cover, full ? &current_cover.dsc : NULL);
	lv_image_set_src(zune_cover_preview, preview ? &cover_preview.dsc : NULL);
	lv_obj_set_hidden(zune_cover, !full);
	lv_obj_set_hidden(zune_cover_preview, !preview);

	// One of the squares is always up: a track with no artwork has the note, the
	// headphones for a book, the microphone for an episode.
	lv_obj_set_hidden(zune_empty, full || preview);
	lv_obj_set_hidden(cover_placeholder_icon, cover_request_outstanding);

	lv_image_set_src(zune_bg, current_backdrop.pixels ? &current_backdrop.dsc : NULL);
	lv_obj_set_hidden(zune_bg, !zune_on || !current_backdrop.pixels);
	lv_obj_set_hidden(zune_bg_preview, !zune_on || !preview_reflection.pixels);
}

// On the radio page the title is lowered until the middle of its
// capitals meets the middle of the star beside it. Only the title moves: the
// star, the format under it and the artist stay where the row puts them, and a
// translation is not layout, so nothing else on the page moves either. The
// middle of the capitals is read from the font, so it holds at either text
// size. On the Zune page the title is not moved.
static void align_title_with_star(void) {
	if (!song_title_label) {
		return;
	}
	int32_t shift = 0;
	if (song_text_obj && song_side_obj && fav_btn_obj && lv_obj_get_parent(song_title_label) == song_text_obj &&
		lv_obj_get_parent(fav_btn_obj) == song_side_obj && !lv_obj_is_hidden(fav_btn_obj) &&
		!lv_obj_is_hidden(song_side_obj)) {
		const lv_font_t *font = lv_obj_get_style_text_font(song_title_label, 0);
		int32_t line = lv_font_get_line_height(font);
		int32_t title_mid = line / 2;
		lv_font_glyph_dsc_t g;
		if (lv_font_get_glyph_dsc(font, &g, 'H', 0) && g.box_h > 0) {
			// A glyph's box is placed box_h + ofs_y above the baseline, which is
			// base_line up from the bottom of the line.
			int32_t cap_top = line - font->base_line - g.box_h - g.ofs_y;
			title_mid = cap_top + g.box_h / 2;
		}
		// Where the row put the title, without the shift already on it.
		lv_area_t title, star;
		lv_obj_get_coords(song_title_label, &title);
		lv_obj_get_coords(fav_btn_obj, &star);
		int32_t title_top = title.y1 - lv_obj_get_style_translate_y(song_title_label, 0) +
							lv_obj_get_style_pad_top(song_title_label, 0);
		shift = (star.y1 + star.y2) / 2 - (title_top + title_mid);
	}
	// Only when it changes: a new translation lays the column out again, and
	// that comes back here.
	if (lv_obj_get_style_translate_y(song_title_label, 0) != shift) {
		lv_obj_set_style_translate_y(song_title_label, shift, 0);
	}
}

static void song_info_layout_cb(lv_event_t *e) {
	(void)e;
	align_title_with_star();
}

static void position_radio_station_row(void) {
	if (!live_mode || !song_info_row || !play_btn || lv_obj_is_hidden(player_screen)) return;
	lv_obj_update_layout(player_screen);

	int32_t caption_bottom;
	if (!radio_globe_caption_bottom(&caption_bottom)) return;
	lv_area_t row, play;
	lv_obj_get_coords(song_info_row, &row);
	lv_obj_get_coords(play_btn, &play);
	int32_t current = lv_obj_get_style_translate_y(song_info_row, 0);
	int32_t space = play.y1 - caption_bottom - 1 - lv_area_get_height(&row);
	int32_t desired = caption_bottom + 1 + LV_MAX(0, space / 2);
	int32_t shift = desired - (row.y1 - current);
	if (shift != current) lv_obj_set_style_translate_y(song_info_row, shift, 0);
}

// A button as one of the page's rings, and back to a bare one.
static void zune_ring_dress(lv_obj_t *btn, int size, int width) {
	lv_obj_set_size(btn, size, size);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_pad_all(btn, 0, 0);
	lv_obj_set_style_border_color(btn, lv_color_white(), 0);
	lv_obj_set_style_border_width(btn, width, 0);
}

// A ring that is on, or one that is off. Only when it changes: a style set
// again is drawn again.
static void zune_ring_light(lv_obj_t *btn, bool on) {
	lv_opa_t opa = on ? LV_OPA_COVER : LV_OPA_50;
	if (lv_obj_get_style_opa(btn, 0) != opa) {
		lv_obj_set_style_opa(btn, opa, 0);
	}
}

static void zune_ctl_hide_now(void) {
	lv_anim_delete(zune_ctl, NULL);
	lv_timer_pause(zune_ctl_timer);
	lv_obj_set_hidden(zune_ctl, true);
	lv_obj_set_hidden(zune_next_box, false);
	lv_obj_set_hidden(zune_foot, !zune_on);
	zune_ring_light(zune_back, true);
}

// The two skips: rings, or the radio page's plain ones.
static void skip_icons_put(void) {
	if (audiobook_mode || podcast_mode) {
		return; // jumps in seconds, set by apply_audiobook_mode()
	}
	lv_image_set_src(prev_icon, zune_on ? &icon_ring_prev : &icon_skip_back);
	lv_image_set_src(next_icon, zune_on ? &icon_ring_next : &icon_skip_forward);
}

// The sleeve on its way aside, and whichever of its three pictures is up.
static void zune_sleeve_exec(void *obj, int32_t x) {
	(void)obj;
	lyrics_shift(zune_cover, x);
	lyrics_shift(zune_cover_preview, x);
	lyrics_shift(zune_empty, x);
}

// Moves what the radio page has too to the Zune page's places.
static void zune_put(void) {
	lv_obj_set_hidden(song_text_obj, true);
	lv_obj_set_hidden(song_side_obj, true);
	lv_obj_t *const names[] = {song_artist_label, song_title_label};
	for (int i = 0; i < 2; i++) {
		lv_obj_set_parent(names[i], zune_page);
		lv_obj_set_style_text_font(names[i], fonts_metro_name(i == 0), 0);
		scrolltext_remeasure(names[i]);
	}

	lv_obj_set_parent(fav_btn_obj, zune_foot);
	zune_ring_dress(fav_btn_obj, ZUNE_RING, ZUNE_RING_W);

	// Onto the controls, whose timer hears of every press on them.
	lv_obj_t *const controls[] = {prev_btn_obj, play_btn, next_btn_obj};
	for (int i = 0; i < 3; i++) {
		lv_obj_set_parent(controls[i], zune_ctl);
		lv_obj_set_event_bubble(controls[i], true);
	}
	lv_obj_set_size(prev_btn_obj, 100, 100);
	lv_obj_set_size(next_btn_obj, 100, 100);
	skip_icons_put();
	zune_ring_dress(play_btn, ZUNE_PLAY, 10);
	lv_obj_set_parent(format_label, zune_ctl);

	// The picture behind it all has the whole screen.
	lv_obj_set_style_bg_opa(cover_panel, LV_OPA_TRANSP, 0);
	lv_obj_set_height(cover_panel, page_h);
	lv_obj_set_hidden(player_menu, true);
	lv_obj_set_hidden(zune_box, false);
	lv_obj_set_hidden(zune_back, false);
	lv_obj_set_hidden(zune_status, false);
	zune_ctl_hide_now();
	back_btn_player_draws_own(true);
	zune_place();
	zune_cover_refresh();
}

#define ZUNE_PHOTO_FADE_MS 400

static void zune_photo_opa_exec(void *obj, int32_t opa) { lv_obj_set_style_image_opa(obj, (lv_opa_t)opa, 0); }

// Back to the blurred sleeve, and nobody's photo on the way.
static void zune_photo_drop(void) {
	artistphoto_cancel();
	zune_photo_artist[0] = '\0';
	zune_photo_track[0] = '\0';
	if (!zune_photo_pic.pixels) {
		return;
	}
	lv_anim_delete(zune_photo, zune_photo_opa_exec);
	lv_obj_set_hidden(zune_photo, true);
	lv_image_set_src(zune_photo, NULL);
	cover_free(&zune_photo_pic);
}

static void zune_photo_ready(cover_image_t *photo) {
	zune_photo_pic = *photo;
	zune_photo_pic.dsc.data = zune_photo_pic.pixels;
	lv_image_set_src(zune_photo, &zune_photo_pic.dsc);
	zune_photo_opa_exec(zune_photo, LV_OPA_TRANSP);
	lv_obj_set_hidden(zune_photo, false);
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, zune_photo);
	lv_anim_set_exec_cb(&a, zune_photo_opa_exec);
	lv_anim_set_values(&a, LV_OPA_TRANSP, LV_OPA_COVER);
	lv_anim_set_duration(&a, ZUNE_PHOTO_FADE_MS);
	lv_anim_start(&a);
}

// Asks for the photo of whoever plays now. The one up stays for as long as the
// artist does; where there is none, every track is another chance of one, since
// Wi-Fi may have come up, or this folder may have a picture of its own.
static void zune_photo_sync(const device_state_t *state) {
	const char *artist = artist_photos && playing_local_file(state) ? metadata_shown_artist(&state->metadata) : "";
	bool same_artist = strcmp(artist, zune_photo_artist) == 0;
	if (same_artist && (!artist[0] || zune_photo_pic.pixels || strcmp(state->current_file, zune_photo_track) == 0)) {
		return;
	}
	if (!same_artist) {
		zune_photo_drop();
	}
	snprintf(zune_photo_artist, sizeof(zune_photo_artist), "%s", artist);
	snprintf(zune_photo_track, sizeof(zune_photo_track), "%s", state->current_file);
	if (artist[0]) {
		artistphoto_request(artist, state->current_file, (int)lv_obj_get_width(zune_photo), (int)lv_obj_get_height(zune_photo), zune_photo_ready);
	}
}

// Undoes zune_put().
static void zune_take_back(void) {
	zune_photo_drop();
	lv_obj_t *const names[] = {song_title_label, song_artist_label};
	const lv_font_t *const fonts[] = {&font_ui_26, &font_ui_24};
	for (int i = 0; i < 2; i++) {
		lv_obj_set_parent(names[i], song_text_obj);
		lv_obj_set_pos(names[i], 0, 0);
		lv_obj_set_width(names[i], lv_pct(100));
		lv_obj_set_style_text_font(names[i], fonts[i], 0);
		scrolltext_remeasure(names[i]);
	}
	lv_obj_set_hidden(song_text_obj, false);
	lv_obj_set_hidden(song_side_obj, false);

	lv_obj_t *const transport[] = {prev_btn_obj, play_btn, next_btn_obj};
	const int sizes[] = {76, 84, 76};
	for (int i = 0; i < 3; i++) {
		lv_obj_set_parent(transport[i], controls_row);
		lv_obj_align(transport[i], LV_ALIGN_DEFAULT, 0, 0);
		lv_obj_set_size(transport[i], sizes[i], sizes[i]);
		lv_obj_set_event_bubble(transport[i], false);
		lv_obj_remove_local_style_prop(transport[i], LV_STYLE_TRANSLATE_X, 0);
		lv_obj_remove_local_style_prop(transport[i], LV_STYLE_TRANSLATE_Y, 0);
	}
	lv_obj_set_style_border_width(play_btn, 0, 0);
	skip_icons_put();
	lv_obj_set_parent(fav_btn_obj, song_side_obj);
	lv_obj_align(fav_btn_obj, LV_ALIGN_DEFAULT, 0, 0);
	lv_obj_set_size(fav_btn_obj, FAV_BTN_W, FAV_BTN_H);
	lv_obj_set_style_border_width(fav_btn_obj, 0, 0);
	lv_obj_remove_local_style_prop(fav_btn_obj, LV_STYLE_OPA, 0);
	lv_obj_set_parent(format_label, song_side_obj);
	lv_obj_align(format_label, LV_ALIGN_DEFAULT, 0, 0);

	lv_anim_delete(zune_cover, zune_sleeve_exec);
	lv_obj_remove_local_style_prop(cover_panel, LV_STYLE_BG_OPA, 0);
	lv_obj_set_height(cover_panel, cover_box_h);
	lv_obj_set_hidden(player_menu, false);
	lv_obj_set_hidden(zune_box, true);
	lv_obj_set_hidden(zune_back, true);
	lv_obj_set_hidden(zune_status, true);
	zune_ctl_hide_now();
	back_btn_player_draws_own(false);
	zune_cover_refresh();
}

// The artist, and the album the Zune page has a line for: in the case that page
// writes them, and the album not at all where it only says the artist again.
static void show_artist(const device_state_t *state) {
	const char *artist = state->live ? state->metadata.artist : metadata_shown_artist(&state->metadata);
	if (!zune_on) {
		scrolltext_set(song_artist_label, artist);
		return;
	}
	char text[sizeof(state->metadata.album)];
	metro_upper(artist, text, sizeof(text));
	scrolltext_set(song_artist_label, text);
	metro_upper(strcmp(state->metadata.album, artist) == 0 ? "" : state->metadata.album, text, sizeof(text));
	scrolltext_set(zune_album, text);
	metro_upper(artist, text, sizeof(text));
	lv_label_set_text(zune_ctl_artist, text);
	lv_label_set_text(zune_ctl_title, lv_label_get_text(song_title_label));
	zune_next_sync(); // at once, and not at the next poll
}

// Puts up the page of the thing now playing, and moves the pieces only if the
// answer changed.
//
// Called from every now-playing refresh and from the live-mode watch in the
// poll, which is what makes the page follow the source instead of being settled
// once at startup.
static void update_layout(const device_state_t *state) {
	bool zune = !state->live;
	bool lyrics = lyrics_wanted && playing_local_file(state);
	bool other_page = zune != zune_on;
	if (!other_page && lyrics == lyrics_allowed) {
		return;
	}
	zune_on = zune;
	lyrics_allowed = lyrics;
	// Up only with words for this very file; while they are still being read,
	// as they were, so a track change does not take the page down and up again.
	bool same_file = strcmp(state->current_file, lyrics_path) == 0;
	if (!lyrics) {
		lyrics_now = false;
	} else if (same_file && lyrics_loaded) {
		lyrics_now = lyrics_cur.count > 0;
	}
	if (other_page) {
		if (zune) {
			zune_put();
		} else {
			zune_take_back();
		}
		align_title_with_star(); // the title may have just left its row, or come back to it
		paint_tint();
		show_artist(state);
	}
	lyrics_layout();
	lyrics_request(state);
}

void player_prefetch_album_cover(const char *path) {
	int size = cover_size();
	coverloader_prefetch_album(path, size, size, page_w, page_h);
}

// The next track's cover, made and kept in the cache while this one plays, so
// that skipping to it, or reaching it, finds it ready instead of decoding it
// then. Only with the screen on: with it off nobody sees the cover arrive, and
// the decode would be battery spent on a guess.
static void prefetch_next_cover(void) {
	if (!power_screen_is_on() || live_mode) {
		return;
	}
	char next[512];
	if (!playlist_peek_auto(next, sizeof(next)) || strcmp(next, cover_shown_path) == 0) {
		return;
	}
	int size = cover_size();
	coverloader_prefetch_player(next, size, size);
}

#define COVER_PREVIEW_FADE_MS 200

static void cover_preview_opacity(void *obj, int32_t opacity) {
	(void)obj;
	preview_opacity = (lv_opa_t)opacity;
	lv_obj_set_style_image_opa(zune_cover_preview, preview_opacity, 0);
	preview_reflection_opacity();
}

static void clear_preview_sleeve(void) {
	if (!cover_preview.pixels) {
		return;
	}
	lv_anim_delete(zune_cover_preview, cover_preview_opacity);
	lv_obj_set_hidden(zune_cover_preview, true);
	lv_image_set_src(zune_cover_preview, NULL);
	cover_free(&cover_preview);
}

static void clear_preview_reflection(void) {
	if (!preview_reflection.pixels) {
		return;
	}
	lv_obj_set_hidden(zune_bg_preview, true);
	lv_image_set_src(zune_bg_preview, NULL);
	cover_free(&preview_reflection);
}

static void cover_preview_fade_done(lv_anim_t *anim) {
	(void)anim;
	clear_preview_sleeve();
	if (current_backdrop.pixels) {
		clear_preview_reflection();
	}
}

static void fade_cover_preview(void) {
	if (!cover_preview.pixels) {
		return;
	}
	lv_anim_t anim;
	lv_anim_init(&anim);
	lv_anim_set_var(&anim, zune_cover_preview);
	lv_anim_set_exec_cb(&anim, cover_preview_opacity);
	lv_anim_set_values(&anim, LV_OPA_COVER, LV_OPA_TRANSP);
	lv_anim_set_duration(&anim, COVER_PREVIEW_FADE_MS);
	lv_anim_set_completed_cb(&anim, cover_preview_fade_done);
	if (!lv_anim_start(&anim)) {
		cover_preview_fade_done(NULL);
	}
}

static void show_cover_preview(void) {
	if (preview_reflection.pixels) {
		lv_image_set_src(zune_bg_preview, &preview_reflection.dsc);
		set_over_cover(true);
	}
	cover_preview_opacity(NULL, LV_OPA_COVER);
	zune_cover_refresh();
}

static void discard_staged_album_cover(void) {
	staged_track_path[0] = '\0';
	staged_album_path[0] = '\0';
}

void player_stage_album_cover(const char *track_path, const char *album_path) {
	snprintf(staged_track_path, sizeof(staged_track_path), "%s", track_path);
	snprintf(staged_album_path, sizeof(staged_album_path), "%s", album_path);
}

static void apply_cover_preview(void) {
	cover_image_t medium, reflection;
	if (coverloader_take_player_preview(&medium, &reflection)) {
		cover_preview = medium;
		preview_reflection = reflection;
		show_cover_preview();
	}
}

// Throws away what is on screen and asks for the artwork of `filepath`. The
// half of refresh_cover() that runs once it is known that the picture really is
// changing.
static void reload_cover(const char *filepath) {
	if (cover_release_cb) {
		cover_release_cb();
	}

	// Detach the old pixels before freeing them, so nothing can draw from a
	// buffer that's already gone.
	clear_preview_sleeve();
	clear_preview_reflection();
	lv_image_set_src(zune_cover, NULL);
	lv_image_set_src(zune_bg, NULL);
	cover_free(&current_cover);
	cover_revision++;
	cover_free(&current_backdrop);
	cover_request_outstanding = filepath && filepath[0];
	zune_cover_refresh();

	// Backdrop gone: the chrome goes back to following the theme.
	set_over_cover(false);
	album_tone = 0;
	paint_tint();
	lv_obj_invalidate(cover_panel);

	if (cover_request_outstanding) {
		// Asked for at the size it is drawn at: a picture that does not match its
		// widget is resampled by LVGL on every frame it is drawn.
		int size = cover_size();
		const char *album_path = strcmp(filepath, staged_track_path) == 0 ? staged_album_path : NULL;
		bool ready = coverloader_request_player(filepath, size, size, page_w, page_h, album_path);
		if (ready) {
			apply_cover_result(); // install the full pair before the first frame
		} else {
			apply_cover_preview(); // includes any paired preview prepared while browsing
		}

		// The collector rides on the progress timer too; make sure it is
		// ticking even when nothing is playing (paused player, theme change).
		lv_timer_resume(progress_slider_timer);
		cover_poll_start();
	} else {
		coverloader_release_player();
	}
	discard_staged_album_cover();
}

// A track change.
//
// The next track of a record carries the record's cover, and so does the next
// file in a folder that keeps its picture beside the music. Decoding it again
// is a second of this processor's time for a picture that does not change, and
// the cover blinking out to the placeholder and back is the part the user sees.
//
// So nothing is thrown away yet: the loader is asked what the new track's
// artwork is -- which it answers by reading the picture, not by decoding it --
// and only an answer that differs from what is on screen costs anything. When
// it does differ the old cover stays up for the one poll that takes, which
// still reads better than a placeholder in the gap.
static void refresh_cover(const char *filepath) {
	if (!cover_panel)
		return;

	snprintf(cover_shown_path, sizeof(cover_shown_path), "%s", filepath ? filepath : "");
	bool from_album = staged_track_path[0] && strcmp(cover_shown_path, staged_track_path) == 0;
	if (!from_album) {
		discard_staged_album_cover();
	}

	uint64_t id = 0;
	if (from_album && cover_shown_id && current_cover.pixels && cover_known_id(filepath, &id) &&
		id == cover_shown_id) {
		cover_id_state = COVER_ID_IDLE;
		discard_staged_album_cover();
		return;
	}

	if (!from_album && cover_shown_id != 0 && current_cover.pixels && filepath && filepath[0]) {
		cover_id_state = COVER_ID_NEW_TRACK;
		coverloader_request_player_id(filepath);
		lv_timer_resume(progress_slider_timer);
		cover_poll_start();
		return;
	}

	cover_id_state = COVER_ID_IDLE;
	cover_incoming_id = id;
	reload_cover(filepath);
}

// The answer to whichever question was asked, picked up on the progress poll.
static void apply_cover_id_result(void) {
	if (cover_id_state == COVER_ID_IDLE) {
		return;
	}
	uint64_t id = 0;
	bool finished = false;
	coverloader_take_player_id(&id, &finished);
	if (!finished) {
		return;
	}

	if (cover_id_state == COVER_ID_MEASURE) {
		cover_id_state = COVER_ID_IDLE;
		cover_shown_id = id;
		return;
	}

	cover_id_state = COVER_ID_IDLE;

	// The same picture: the cover, the backdrop, the sleeve colour and the
	// chrome all stay exactly as they are. This is the whole point.
	if (id != 0 && id == cover_shown_id) {
		discard_staged_album_cover();
		return;
	}

	// Different, and its id is already known: the decode does not have to be
	// asked what it produced.
	cover_incoming_id = id;
	reload_cover(cover_shown_path);
}

// Picks up the worker's finished artwork, if any. Runs on the UI thread from
// the progress timer, so touching widgets here is allowed.
static void apply_cover_result(void) {
	if (!cover_request_outstanding) {
		return;
	}

	cover_image_t new_cover, new_backdrop;
	bool finished = false;
	bool has_cover = coverloader_take_player(&new_cover, &new_backdrop, &finished);

	if (!finished) {
		apply_cover_preview();
		return;
	}
	cover_request_outstanding = false;

	if (has_cover) {
		// What is now on screen, so the next track can be asked whether its
		// artwork is this same picture. Usually known already; when it is not
		// -- the first cover after the player opens, a station's icon -- the
		// loader is asked, because working the id out reads the file and this
		// is the interface thread.
		cover_shown_id = cover_incoming_id;
		if (cover_shown_id == 0 && cover_shown_path[0]) {
			cover_id_state = COVER_ID_MEASURE;
			coverloader_request_player_id(cover_shown_path);
			cover_poll_start();
		}

		current_cover = new_cover;
		cover_revision++;
		current_cover.dsc.data = current_cover.pixels; // struct moved, buffer didn't

		if (new_backdrop.pixels) {
			current_backdrop = new_backdrop;
			current_backdrop.dsc.data = current_backdrop.pixels;
		}

		// The dark backdrop is up: light chrome.
		set_over_cover(true);

		// And the sleeve's own colour, for the accent that follows it: the one an album's page is painted in (cover_page_tone),
		// so the record looks the same colour on both. Kept with the picture by
		// the loader, so a cover seen before is not worked out again, and taken
		// to full strength here for marks drawn over a dark backdrop.
		uint32_t tone = 0;
		int luma = 0;
		bool light = false;
		if (current_cover.has_tone) {
			tone = current_cover.tone;
		} else if (!cover_page_tone(&current_cover, COVER_PAGE_LIGHT_FROM, &tone, &luma, &light)) {
			tone = 0;
		}
		album_tone = tone ? cover_tone_stretched(tone) : 0;
		paint_tint();
		lv_obj_invalidate(cover_panel);
	}
	if (!has_cover) {
		apply_cover_preview(); // a prepared thumbnail can still survive a failed full decode
		cover_shown_id = 0; // nothing to compare the next track against
	}
	lyrics_ink_sync();
	cover_incoming_id = 0;

	zune_cover_refresh();
	if (has_cover) {
		fade_cover_preview();
	}
	// No artwork: the placeholder is already showing.

	prefetch_next_cover();
}

// Collects whatever the loader has answered, quickly, for as long as anything
// is outstanding; then the timer stops until the next question.
static void cover_poll_cb(lv_timer_t *timer) {
	apply_cover_id_result();
	apply_cover_result();
	if (!cover_request_outstanding && cover_id_state == COVER_ID_IDLE) {
		lv_timer_pause(timer);
	}
}

static void cover_poll_start(void) {
	if (!cover_poll_timer) {
		cover_poll_timer = lv_timer_create(cover_poll_cb, COVER_POLL_MS, NULL);
	}
	lv_timer_resume(cover_poll_timer);
}

// The artwork the player has already decoded for the loaded track, lent to
// anything else that wants to draw it (the screensaver). NULL while a track
// has no cover or its decode is still in flight -- never a stale pointer:
// refresh_cover() zeroes both before the buffers are freed.
const lv_image_dsc_t *player_cover_image(void) { return current_cover.pixels ? &current_cover.dsc : NULL; }

unsigned player_cover_revision(void) { return cover_revision; }

bool player_cassette_label(int w, int h, bool blur, cover_image_t *out) {
	return cover_cassette_label(&current_cover, w, h, blur, out);
}

const lv_image_dsc_t *player_backdrop_image(void) {
	return current_backdrop.pixels ? &current_backdrop.dsc : NULL;
}

static void update_repeat_button(void);

// Repaints the bits that are coloured by hand.
static void player_refresh_theme(void) {
	if (!cover_panel)
		return;

	radio_globe_tick(live_mode && !lv_obj_is_hidden(player_screen) && power_screen_is_on());
	paint_tint();
	lyrics_ink_sync();
}

static void update_source_badge(void);

static void update_radio_favicon(const char *path) {
	if (strcmp(path, radio_favicon_path) == 0) return;
	snprintf(radio_favicon_path, sizeof(radio_favicon_path), "%s", path);
	lv_obj_set_hidden(radio_favicon_box, true);
	lv_image_set_src(radio_favicon, NULL);
	cover_free(&radio_favicon_pixels);
	coverloader_release(COVERLOADER_RADIO_FAVICON);
	radio_favicon_pending = path[0] != '\0';
	if (radio_favicon_pending) {
		coverloader_request(COVERLOADER_RADIO_FAVICON, path, RADIO_FAVICON_SIZE);
	}
}

static void collect_radio_favicon(void) {
	if (!radio_favicon_pending) return;
	bool finished = false;
	if (coverloader_take(COVERLOADER_RADIO_FAVICON, &radio_favicon_pixels, &finished)) {
		lv_image_set_src(radio_favicon, &radio_favicon_pixels.dsc);
		lv_obj_set_hidden(radio_favicon_box, false);
	}
	if (finished) radio_favicon_pending = false;
}

// Refresh the title, controls and artwork after the playback source changes.
static void refresh_now_playing(void) {
	current_total_length = 0; // unknown until the playback thread reports it

	// The library lists carry an accent mark on the playing track (and on the
	// album and artist it belongs to). This is the one place every track
	// change goes through, so it is where they are told.
	medialist_notify_now_playing();
	browser_notify_now_playing();
	trackmenu_notify_now_playing();

	// Wind the progress display back to the start straight away, so the bar
	// never sits at the previous track's position while the new one loads.
	lv_slider_set_value(progress_slider, 0, LV_ANIM_OFF);
	set_progress_label(0, 0);

	device_state_t state;
	device_state_get(&state);

	apply_live_mode(state.live);
	apply_connecting();
	// Before anything is drawn: which page this source gets decides
	// where the title goes and what colour everything is.
	update_layout(&state);
	// Decided from the path every time, as for books: a flag raised at start
	// would have to be cleared on every route by which the track can change,
	// and the first one forgotten leaves the player dressed as a podcast over
	// a song.
	apply_audiobook_mode(!state.live && audiobook_is_playing(),
						 !state.live && podcastcache_is_episode(state.current_file));

	if (state.live) {
		// The station on top, what it says is on air underneath -- the same
		// two lines as a track, carrying the two things a radio knows.
		scrolltext_set(song_title_label, state.metadata.title);
		scrolltext_set(song_artist_label, state.metadata.artist);

		update_fav_button();
		update_format_label(&state);

		if (cover_shown_path[0]) refresh_cover("");
		update_radio_favicon(state.live_cover);
		radio_station_t station;
		if (radio_current_station(&station)) radio_globe_show(&station);
		return;
	}

	update_radio_favicon("");
	const char *file = state.current_file;
	const char *slash = strrchr(file, '/');
	scrolltext_set(song_title_label, state.metadata.title[0] ? state.metadata.title : (slash ? slash + 1 : file));

	// Whose name goes under the title: see metadata_shown_artist().
	show_artist(&state);

	update_fav_button();
	update_format_label(&state);
	update_source_badge();

	lyrics_request(&state);

	refresh_cover(file);
}

// The parts of the now-playing display a live stream changes while it runs:
// the station name (the stream's own name arrives with the connection), what
// is on air (an ICY title, every few minutes), the bitrate, and the artwork
// once the icon has been downloaded. Deliberately not a full
// refresh_now_playing(): that throws the decoded cover away and asks for it
// again, which for a station whose icon has not changed is work for nothing.
static void refresh_live_texts(const device_state_t *state) {
	scrolltext_set(song_title_label, state->metadata.title);
	scrolltext_set(song_artist_label, state->metadata.artist);
	update_fav_button();
	update_format_label(state);

	update_radio_favicon(state->live_cover);
	radio_station_t station;
	if (radio_current_station(&station)) radio_globe_show(&station);
}

// The podcast the playing episode belongs to, plus what following it needs:
// title, author and cover. All from the sidecar written when the episode was
// downloaded -- no network, which listening to an already cached episode may
// well not have.
static bool podcast_current_feed(long long *id_out, podcast_feed_t *feed_out) {
	device_state_t state;
	device_state_get(&state);
	if (state.live || !state.current_file[0]) {
		return false;
	}
	long long id = 0;
	if (!podcastcache_feed_id(state.current_file, &id) || id <= 0) {
		return false;
	}
	if (id_out) {
		*id_out = id;
	}
	if (feed_out) {
		memset(feed_out, 0, sizeof(*feed_out));
		feed_out->id = id;
		// The podcast name is also the episode's album tag: see
		// podcastcache_write_sidecars(), which writes it to both places on
		// purpose.
		snprintf(feed_out->title, sizeof(feed_out->title), "%.*s", (int)sizeof(feed_out->title) - 1,
				 state.metadata.album);
		podcastcache_tag(state.current_file, "feed_author", feed_out->author, sizeof(feed_out->author));
		podcastcache_tag(state.current_file, "feed_image", feed_out->image, sizeof(feed_out->image));
	}
	return true;
}

static bool current_podcast_episode(void) {
	device_state_t state;
	device_state_get(&state);
	return state.current_file[0] && podcastcache_is_episode(state.current_file);
}

// The playing episode's podcast, for callers outside the player (the control
// centre): the same lookup the player uses for its own star, exposed so both
// stars say the same thing.
bool player_current_podcast_feed(long long *id_out, podcast_feed_t *feed_out) {
	return podcast_current_feed(id_out, feed_out);
}

// The podcast mark, top right, when what is playing is an episode. Same place
// and same purpose as the live badge for radio: say where the music comes from
// without taking space from anything else.
static void update_source_badge(void) {
	bool from_podcast = !live_mode && current_podcast_episode();

	if (podcast_badge) {
		if (from_podcast) {
			lv_obj_set_hidden(podcast_badge, false);
			lv_obj_move_foreground(podcast_badge);
		} else {
			lv_obj_set_hidden(podcast_badge, true);
		}
	}
}

// Repaints the star from the database: filled yellow when the loaded track
// is a favourite, quiet outline otherwise.
static void update_fav_button(void) {
	if (!fav_btn_icon) {
		return;
	}

	// A station is starred in the radio favourites, not the music library:
	// there is no file to put in the database, and the list the star feeds is
	// the one on the Radio page.
	radio_station_t station;
	bool starred = false;
	long long feed_id = 0;
	if (radio_current_station(&station)) {
		starred = radio_fav_contains(&station);
	} else if (podcast_current_feed(&feed_id, NULL)) {
		// On a podcast the star does not mark a liked track: it follows the
		// podcast, so it turns up in the followed list without searching. The
		// list is on the card, so the answer is immediate and nothing has to
		// be asked of the network.
		starred = podcastsubs_is_followed(feed_id);
	} else {
		// device_state, not audio_get_current_file(): the star is drawn from
		// one source and toggled from another, and when the two disagreed the
		// star never filled in -- the tap wrote the right track to the
		// database while the drawing looked up a different one.
		device_state_t state;
		device_state_get(&state);
		starred = state.current_file[0] && library_fav_contains(state.current_file);
	}

	// The star's colour is decided here and nowhere else. This function runs
	// last on every track change, so anything that tints the star elsewhere is
	// overwritten.
	//
	// An empty star is drawn in the disc's own ink so that it reads on it; a
	// filled one keeps the yellow, which is the same on every page of the
	// player and is what says "favourite" rather than "here is the album's
	// colour again".
	if (zune_on) { // a heart, lit or not
		lv_image_set_src(fav_btn_icon, &icon_ring_heart);
		lv_obj_set_style_image_recolor(fav_btn_icon, lv_color_white(), 0);
		zune_ring_light(fav_btn_obj, starred);
	} else if (starred) {
		lv_image_set_src(fav_btn_icon, &icon_star_filled);
		lv_obj_set_style_image_recolor(fav_btn_icon, lv_color_make(246, 211, 45), 0); // Adwaita yellow
	} else {
		lv_image_set_src(fav_btn_icon, &icon_star);
		lv_obj_set_style_image_recolor(fav_btn_icon, lv_color_make(150, 150, 150), 0);
	}
	lv_obj_set_style_image_recolor_opa(fav_btn_icon, LV_OPA_COVER, 0);
}

static void fav_btn_event_cb(lv_event_t *e) {
	(void)e;

	radio_station_t station;
	if (radio_current_station(&station)) {
		bool ok = radio_fav_contains(&station) ? radio_fav_remove(&station) : radio_fav_add(&station);
		if (!ok) gui_notify_popup("radio_favourites_failed");
		update_fav_button();
		return;
	}

	// A podcast: the star follows or unfollows it. Written to the card at
	// once, so switching the player off a moment later does not lose it.
	long long feed_id = 0;
	podcast_feed_t feed;
	if (podcast_current_feed(&feed_id, &feed)) {
		if (podcastsubs_is_followed(feed_id)) {
			podcastsubs_unfollow(feed_id);
		} else {
			podcastsubs_follow(&feed);
		}
		update_fav_button();
		return;
	}

	device_state_t state;
	device_state_get(&state);
	if (!state.current_file[0]) {
		return;
	}

	const char *title = state.metadata.title[0] ? state.metadata.title : strrchr(state.current_file, '/') + 1;
	// No notification popup: the star filling in is the whole feedback.
	library_fav_toggle(state.current_file, title, state.metadata.artist);
	update_fav_button();
}

// The format line, the way the stock player writes it: "16/44.1 FLAC".
static void update_format_label(const device_state_t *state) {
	if (!format_label) {
		return;
	}

	if (state->live) {
		// A lossy station is quoted by its bitrate, a lossless one by depth and
		// rate like a track from the card ("16/44.1 FLAC"). The codec is the
		// decoder's, not the directory's claim. Nothing at all until the first
		// frame has been decoded.
		radio_now_t now;
		radio_get_now(&now);
		if (now.bits > 0 && now.sample_rate > 0 && now.codec[0]) {
			lv_label_set_text_fmt(format_label, "%d/%g %s", now.bits, now.sample_rate / 1000.0, now.codec);
		} else if (now.bitrate > 0) {
			lv_label_set_text_fmt(format_label, "%d kbps %s", now.bitrate, now.codec[0] ? now.codec : "MP3");
		} else if (now.codec[0]) {
			lv_label_set_text(format_label, now.codec);
		} else {
			lv_label_set_text(format_label, "");
		}
		return;
	}

	if (state->stream_sample_rate <= 0 || !state->current_file[0]) {
		lv_label_set_text(format_label, "");
		return;
	}

	// Nothing on a podcast. "16/44.1 MP3" is true and useless: an episode is
	// not chosen for its audio quality, there is no better version to buy, and
	// the number takes the line under the title without saying anything worth
	// knowing.
	if (podcastcache_is_episode(state->current_file)) {
		lv_label_set_text(format_label, "");
		return;
	}

	const char *dot = strrchr(state->current_file, '.');
	char kind[8] = "";
	if (dot) {
		size_t k = 0;
		for (const char *c = dot + 1; *c && k < sizeof(kind) - 1; c++) {
			kind[k++] = (char)((*c >= 'a' && *c <= 'z') ? *c - 32 : *c);
		}
		kind[k] = '\0';
	}

	// A DSD track says what it is rather than what carries it: "24/176.4 DSF"
	// is true of a DSD64 file and of a DSD256 one, and tells the listener
	// nothing. How it gets there is not said: DoP is the only way it does.
	int dsd = audio_get_dsd_multiple();
	if (dsd > 0) {
		lv_label_set_text_fmt(format_label, "DSD%d", dsd);
		return;
	}

	// The codec name comes from the decoder, not the extension: an .m4a holds
	// either AAC or ALAC, and those read as two different things under a
	// cover. When the decoder has no name to give -- the libsndfile formats --
	// the extension still serves.
	char codec[16] = "";
	audio_get_stream_codec(codec, sizeof(codec));
	const char *name = codec[0] ? codec : kind;

	// A lossy format has no bit depth of its own: "16/44.1 MP3" describes the
	// PCM leaving the decoder, not the file, and is equally true of a 96 kbps
	// MP3 and a 320 kbps one. What an MP3, an AAC or an Opus is -- exactly as
	// for a radio station -- is its bitrate.
	if (audio_stream_is_lossy()) {
		// The nominal figure first, the one written in the file.
		int kbps = audio_get_stream_bitrate_kbps();

		// When the file does not declare one (a variable-bitrate MP3, a silent
		// AAC) the real average stands in.
		struct stat st;
		if (kbps <= 0 && state->progress_total_secs > 0.5 && stat(state->current_file, &st) == 0 && st.st_size > 0) {
			kbps = (int)((double)st.st_size * 8.0 / state->progress_total_secs / 1000.0 + 0.5);
		}

		if (kbps > 0) {
			lv_label_set_text_fmt(format_label, "%d kbps %s", kbps, name);
			return;
		}
		// Neither one: the format name alone beats quoting a bit depth the
		// file does not have.
		lv_label_set_text(format_label, name);
		return;
	}

	int bits = audio_get_stream_bits();
	lv_label_set_text_fmt(format_label, "%d/%g %s", bits > 0 ? bits : 16, state->stream_sample_rate / 1000.0, name);
}

// The speed setting of what is playing: an episode has its own, apart from the
// books'.
static bool speed_is_podcast(void) { return podcast_mode && !audiobook_mode; }

static int speed_current_permille(void) {
	return speed_is_podcast() ? podcast_speed_permille() : audiobook_speed_permille();
}

// The gauge wears the accent colour whenever the book or episode is not at
// normal speed, the way the repeat glyph it stands in for marks a mode that is
// on.
static void update_speed_button(void) {
	if (!speed_btn_obj) {
		return;
	}
	zune_ring_light(speed_btn_obj, speed_current_permille() != AUDIOBOOK_SPEED_NORMAL);
}

static void speed_pick(void *user) {
	int permille = (int)(intptr_t)user;
	if (speed_is_podcast()) {
		podcast_set_speed_permille(permille);
		permille = podcast_speed_permille();
	} else {
		audiobook_set_speed_permille(permille);
		permille = audiobook_speed_permille();
	}
	// Straight through to the playback thread: it picks the factor up on the
	// next block, so the change is heard within a period rather than at the
	// next track.
	audio_set_speed((double)permille / 1000.0);
	update_speed_button();
}

static void speed_btn_event_cb(lv_event_t *e) {
	static const int CHOICES[] = {500, 750, 1000, 1250, 1500, 1750, 2000};
	static const char *const LABELS[] = {"0.5x", "0.75x", "1.0x", "1.25x", "1.5x", "1.75x", "2.0x"};
	enum { CHOICE_COUNT = sizeof(CHOICES) / sizeof(CHOICES[0]) };

	// Zeroed, not just filled field by field: popover_item_t also has
	// `checked`, and stack garbage in it puts a tick on a random entry -- along
	// with the different row layout a tick brings.
	//
	// The tick belongs here because this is a choice between alternatives, not
	// a list of actions, so the current one has to be visible.
	popover_item_t items[CHOICE_COUNT] = {0};
	int current = speed_current_permille();
	for (int i = 0; i < CHOICE_COUNT; i++) {
		items[i].label = LABELS[i];
		items[i].action = speed_pick;
		items[i].user = (void *)(intptr_t)CHOICES[i];
		items[i].checked = CHOICES[i] == current;
	}
	popover_show(lv_event_get_current_target(e), items, CHOICE_COUNT);
}

// Lights the two rings of the playback mode.
static void update_repeat_button(void) {
	playback_mode_t mode = playlist_get_mode();
	lv_image_set_src(repeat_btn_icon, mode == PLAYBACK_MODE_REPEAT_ONE ? &icon_repeat_one : &icon_repeat_all);
	zune_ring_light(repeat_btn_obj, mode != PLAYBACK_MODE_NORMAL && mode != PLAYBACK_MODE_SHUFFLE);
	zune_ring_light(zune_shuffle, mode == PLAYBACK_MODE_SHUFFLE || mode == PLAYBACK_MODE_SHUFFLE_REPEAT);
}

// Called when the current track finished on its own: advances the folder queue
// per the active playback mode. If a next track starts, refresh the UI to it;
// otherwise playback simply stays stopped (end of folder in normal mode).
static void handle_track_finished(void) {
	// What is playing came from DLNA: the queue belongs to the phone, not to
	// the player. Tell it the track finished and wait for the next URL,
	// instead of drawing from a local queue one entry long.
	if (dlna_owns_playback()) {
		dlna_notify_finished();
		return;
	}

	// "Stop at the end of the episode": the queue is left exactly where it is,
	// which is what the player already does when a queue simply runs out. Asked
	// here and not at a boundary inside the file, because for a podcast the end
	// of the episode IS the end of the track -- there is no chapter to watch
	// for, which is what makes this the cheaper half of the audiobook's version.
	char path[512];
	audio_get_current_file(path, sizeof(path));
	if (podcast_stop_at_episode_end() && podcastcache_is_episode(path)) {
		fprintf(stderr, "player: end of the episode; not starting the next\n");
		refresh_now_playing();
		return;
	}

	if (device_state_advance_auto(NULL, 0)) {
		refresh_now_playing();
	} else {
		// The queue ran out: the track it ended on went into the history.
		trackmenu_notify_now_playing();
	}
}

// A track ended on its own: the next one is started now rather than at the
// next poll, while the PCM held for gapless still has its queue to play.
static void track_end_async(void *user) {
	(void)user;
	if (device_state_take_completion()) {
		handle_track_finished();
	}
}

// Playback thread.
static void track_end_hook(void) { gui_post(track_end_async, NULL); }

// ---------------------------------------------------------------------------
// What the Zune page says and does that the radio page does not
// ---------------------------------------------------------------------------

// The songs to come, read again only when the queue or the place in it moves:
// each is a look in the library.
static void zune_next_sync(void) {
	if (!power_screen_is_on()) {
		return; // the first poll after it lights up catches up
	}
	static bool shown_open; // titles are the library's, once it is there
	bool open = library_is_open();
	static unsigned shown_revision;
	static int shown_index = -2, shown_count;
	unsigned revision = playlist_revision();
	int index = playlist_current_index(), count = playlist_count();
	if (audiobook_mode || dlna_owns_playback()) {
		index = -1; // no queue to speak of
	}
	if (revision == shown_revision && index == shown_index && count == shown_count && open == shown_open) {
		return;
	}
	shown_open = open;
	shown_revision = revision;
	shown_index = index;
	shown_count = count;
	for (int i = 0; i < ZUNE_NEXT; i++) {
		char path[512], title[256] = "";
		if (index >= 0 && index + 1 + i < count && playlist_path_at(index + 1 + i, path, sizeof(path)) &&
			!library_track_title(path, title, sizeof(title)) &&
			!(podcastcache_is_episode(path) && podcastcache_tag(path, "title", title, sizeof(title)))) {
			// Not in the library, and no episode with its title in the small file
			// beside it: by its name, since reading the tags of a track is not
			// the interface's to wait for.
			const char *slash = strrchr(path, '/');
			snprintf(title, sizeof(title), "%.250s", slash ? slash + 1 : path);
			char *dot = strrchr(title, '.');
			if (dot) {
				*dot = '\0';
			}
		}
		lv_label_set_text(zune_next[i], title);
	}
}

// Whatever on the page the radio page has no place for. From every poll, and nothing is drawn for what has not changed.
static void zune_sync(const device_state_t *state) {
	if (!zune_on || !power_screen_is_on()) {
		return;
	}
	zune_next_sync();
	zune_photo_sync(state);

	bool local = playing_local_file(state);
	if (lv_obj_is_hidden(zune_lyrics) == local) {
		lv_obj_set_hidden(zune_lyrics, !local);
	}
	zune_ring_light(zune_lyrics, lyrics_has_words());

	static time_t shown_minute = -1;
	time_t minute = time(NULL) / 60;
	if (minute != shown_minute) {
		shown_minute = minute;
		clocklabel_refresh(zune_clock);
	}
	const lv_image_dsc_t *icon = state->status == AUDIO_STATUS_PLAYING ? &icon_play_status : &icon_pause_status;
	if (lv_image_get_src(zune_status_icon) != icon) {
		lv_image_set_src(zune_status_icon, icon);
	}
	char battery[8] = ""; // no number on a build with no battery
	if (state->battery_percent[0] >= '0' && state->battery_percent[0] <= '9') {
		snprintf(battery, sizeof(battery), "%d%%", LV_MIN(atoi(state->battery_percent), 100));
	}
	if (strcmp(lv_label_get_text(zune_battery), battery) != 0) {
		lv_label_set_text(zune_battery, battery);
	}
}

// Fading in, the controls go out from the middle to their places.
static void zune_ctl_opa_exec(void *obj, int32_t opa) {
	lv_obj_set_style_opa(obj, (lv_opa_t)opa, 0);
	lv_obj_t *const flying[] = {prev_btn_obj, next_btn_obj, zune_louder, zune_softer};
	for (int i = 0; i < 4; i++) {
		int back = LV_OPA_COVER - opa;
		lv_obj_set_style_translate_x(flying[i], -lv_obj_get_style_x(flying[i], 0) * back / (2 * LV_OPA_COVER), 0);
		lv_obj_set_style_translate_y(flying[i], -lv_obj_get_style_y(flying[i], 0) * back / (2 * LV_OPA_COVER), 0);
	}
}

static void zune_volume_write(int percent) {
	// Three figures of the large size would run under the plus.
	lv_obj_set_style_text_font(zune_volume, percent > 99 ? fonts_metro(true) : fonts_metro_number(), 0);
	lv_label_set_text_fmt(zune_volume, "%d", percent);
}

bool player_shows_volume(int percent) {
	if (!sheet_open || !zune_on || lv_obj_is_hidden(zune_ctl)) {
		return false;
	}
	zune_volume_write(percent);
	zune_ctl_show(true);
	return true;
}

static void zune_ctl_gone_cb(lv_anim_t *a) {
	(void)a;
	zune_ctl_hide_now();
}

// Brings the controls up over the page, or lets them go.
static void zune_ctl_show(bool on) {
	bool up = !lv_obj_is_hidden(zune_ctl);
	if (!on && !up) {
		return;
	}
	if (on) {
		if (!up) {
			lv_obj_set_hidden(zune_ctl, false);
			lv_obj_set_hidden(zune_next_box, true); // written over
			lv_obj_set_hidden(zune_foot, true);
			zune_ring_light(zune_back, false);
			zune_volume_write(device_state_get_volume_percent());
			lv_label_set_text(zune_ctl_title, lv_label_get_text(song_title_label));
			lv_obj_move_foreground(zune_ctl);
		}
		lv_timer_reset(zune_ctl_timer);
		lv_timer_resume(zune_ctl_timer);
	} else {
		lv_timer_pause(zune_ctl_timer);
	}
	lv_anim_delete(zune_ctl, zune_ctl_opa_exec);
	if (on && up && lv_obj_get_style_opa(zune_ctl, 0) == LV_OPA_COVER) {
		return; // all there: a fade to the same would draw the whole screen for nothing
	}
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, zune_ctl);
	lv_anim_set_exec_cb(&a, zune_ctl_opa_exec);
	lv_anim_set_values(&a, up ? lv_obj_get_style_opa(zune_ctl, 0) : 0, on ? LV_OPA_COVER : 0);
	lv_anim_set_duration(&a, ZUNE_CTL_FADE_MS);
	if (!on) {
		lv_anim_set_completed_cb(&a, zune_ctl_gone_cb);
	}
	lv_anim_start(&a);
}

static void zune_ctl_timer_cb(lv_timer_t *timer) {
	(void)timer;
	zune_ctl_show(false);
}

// On the controls: a press on any of them keeps them up, and a tap beside them
// puts them away.
static void zune_ctl_cb(lv_event_t *e) {
	lv_timer_reset(zune_ctl_timer);
	if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED && lv_event_get_target(e) == zune_ctl &&
		!player_sheet_drag_active() && !lyrics_swiped) {
		zune_ctl_show(false);
	}
}

// On the page: a tap brings the controls, holding opens the menu. The panel
// hears of its children's presses too; those are theirs.
static void zune_tap_cb(lv_event_t *e) {
	static lv_point_t start;
	lv_indev_t *indev = lv_indev_active();
	if (!zune_on || !indev || lv_event_get_target(e) != cover_panel) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		start = p;
		return;
	}
	if (player_sheet_drag_active() || lyrics_swiped || LV_ABS(p.x - start.x) > LYRICS_DRAG_PX ||
		LV_ABS(p.y - start.y) > LYRICS_DRAG_PX) {
		return;
	}
	if (code == LV_EVENT_LONG_PRESSED) {
		more_open();
	} else {
		zune_ctl_show(true);
	}
}

static void zune_volume_cb(lv_event_t *e) { input_volume_step(lv_event_get_current_target(e) == zune_louder); }

// Drawing the sleeve aside is the next song, and the other way the one before.
// Not on a book or an episode, where next and previous are jumps in seconds.
static bool zune_on_sleeve(void) {
	lv_indev_t *indev = lv_indev_active();
	if (!zune_on || lyrics_now || audiobook_mode || podcast_mode || !indev || !lv_obj_is_hidden(zune_ctl)) {
		return false;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	int x = lv_obj_get_style_x(zune_cover, 0), y = lv_obj_get_style_y(zune_cover, 0);
	return p.x >= x && p.x < x + zune_cover_size && p.y >= y && p.y < y + zune_cover_size;
}

static void zune_sleeve_slide(int32_t from, int32_t to, lv_anim_completed_cb_t done) {
	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, zune_cover);
	lv_anim_set_exec_cb(&a, zune_sleeve_exec);
	lv_anim_set_values(&a, from, to);
	lv_anim_set_duration(&a, ZUNE_SLIDE_MS);
	lv_anim_set_path_cb(&a, done ? lv_anim_path_ease_in : lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, done);
	lv_anim_start(&a);
}

static void zune_sleeve_gone_cb(lv_anim_t *a) {
	bool next = a->end_value < 0;
	if (next) {
		player_screen_next();
	} else if (device_state_prev(NULL, 0)) { // the song before, however far into this one
		refresh_now_playing();
		update_progress();
	} else {
		player_screen_prev();
	}
	zune_sleeve_slide(next ? page_w : -page_w, 0, NULL);
}

static void zune_swipe_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking, engaged;
	lv_event_code_t code = lv_event_get_code(e);
	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_point_t p;
	lv_indev_get_point(indev, &p);
	if (code == LV_EVENT_PRESSED) {
		tracking = zune_on_sleeve() && !lv_anim_get(zune_cover, zune_sleeve_exec);
		engaged = false;
		start = p;
		return;
	}
	if (!tracking) {
		return;
	}
	int dx = p.x - start.x, dy = p.y - start.y;
	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			if (LV_ABS(dy) >= LYRICS_DRAG_PX && LV_ABS(dy) > LV_ABS(dx)) {
				tracking = false;
				return;
			}
			if (LV_ABS(dx) < LYRICS_DRAG_PX || LV_ABS(dx) < 2 * LV_ABS(dy)) {
				return;
			}
			engaged = true;
			lyrics_swiped = true; // not a tap, and not a hold
		}
		zune_sleeve_exec(NULL, dx);
		return;
	}
	tracking = false;
	if (engaged) {
		bool far = LV_ABS(dx) > zune_cover_size / 5;
		zune_sleeve_slide(dx, !far ? 0 : dx < 0 ? -page_w : page_w, far ? zune_sleeve_gone_cb : NULL);
		lv_async_call(lyrics_swiped_clear_cb, NULL);
	}
}

static void zune_shuffle_cb(lv_event_t *e) {
	(void)e;
	playlist_set_mode(playlist_mode_shuffle_toggled(playlist_get_mode()));
	update_repeat_button();
	zune_next_sync(); // another order, other songs to come
}

static void zune_next_cb(lv_event_t *e) {
	(void)e;
	if (!player_sheet_drag_active() && !lyrics_swiped && lv_label_get_text(zune_next[0])[0]) {
		trackmenu_open_queue();
	}
}

// The ring beside the sleeve does what drawing the sleeve aside does.
static void zune_lyrics_cb(lv_event_t *e) {
	(void)e;
	if (player_sheet_drag_active() || lyrics_swiped || !lyrics_available() || !lyrics_loaded) {
		return;
	}
	if (lyrics_has_words()) {
		lyrics_commit(true);
	} else {
		lyrics_offer_download();
	}
}

static lv_obj_t *zune_layer(lv_obj_t *parent) {
	lv_obj_t *layer = lv_obj_create(parent);
	lv_obj_remove_style_all(layer);
	lv_obj_set_size(layer, page_w, page_h);
	lv_obj_set_scrollable(layer, false);
	lv_obj_set_clickable(layer, false);
	lv_obj_set_event_bubble(layer, true); // what is on it is a place to drag from as well
	return layer;
}

// A picture behind the page, as large as the screen.
static lv_obj_t *zune_backdrop(int index, lv_image_align_t align) {
	lv_obj_t *image = lv_image_create(player_screen);
	lv_obj_set_ignore_layout(image, true);
	lv_obj_set_size(image, page_w, page_h);
	lv_obj_set_pos(image, 0, 0);
	lv_image_set_inner_align(image, align);
	lv_obj_set_clickable(image, false);
	lv_obj_move_to_index(image, index);
	lv_obj_set_hidden(image, true);
	return image;
}

static lv_obj_t *zune_button(lv_obj_t *parent, const lv_image_dsc_t *icon, int size, int width, lv_event_cb_t cb) {
	lv_obj_t *btn = lv_btn_create(parent);
	zune_ring_dress(btn, size, width);
	lv_obj_add_event_cb(btn, cb, LV_EVENT_SHORT_CLICKED, NULL);
	lv_obj_t *img = lv_image_create(btn);
	lv_image_set_src(img, icon);
	lv_obj_set_style_image_recolor(img, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
	lv_obj_center(img);
	return btn;
}

static void more_btn_event_cb(lv_event_t *e);
static void repeat_btn_event_cb(lv_event_t *e);
static void progress_slider_event_cb(lv_event_t *e);

static void zune_build(void) {
	zune_bg = zune_backdrop(0, LV_IMAGE_ALIGN_COVER);
	zune_bg_preview = zune_backdrop(1, LV_IMAGE_ALIGN_STRETCH);
	zune_photo = zune_backdrop(2, LV_IMAGE_ALIGN_DEFAULT);

	// On the panel the player is pushed shut by, so it travels with the sheet.
	zune_box = zune_layer(cover_panel);
	lv_obj_set_hidden(zune_box, true);
	zune_cover = lv_image_create(zune_box);
	lv_image_set_inner_align(zune_cover, LV_IMAGE_ALIGN_STRETCH);
	zune_cover_preview = lv_image_create(zune_box);
	lv_image_set_inner_align(zune_cover_preview, LV_IMAGE_ALIGN_COVER);
	zune_empty = lv_obj_create(zune_box);
	lv_obj_remove_style_all(zune_empty);
	lv_obj_set_style_bg_color(zune_empty, theme()->surface, 0);
	lv_obj_set_style_bg_opa(zune_empty, LV_OPA_COVER, 0);
	lv_obj_set_scrollable(zune_empty, false);
	lv_obj_set_clickable(zune_empty, false);
	cover_placeholder_icon = lv_image_create(zune_empty);
	lv_image_set_src(cover_placeholder_icon, &icon_music_note);
	lv_obj_set_style_image_recolor(cover_placeholder_icon, theme()->text_secondary, 0);
	lv_obj_set_style_image_recolor_opa(cover_placeholder_icon, LV_OPA_COVER, 0);
	lv_obj_center(cover_placeholder_icon);

	zune_page = zune_layer(zune_box);
	zune_album = lv_label_create(zune_page);
	lv_label_set_text(zune_album, "");
	lv_obj_set_style_text_color(zune_album, lv_color_make(200, 200, 200), 0);
	lv_obj_set_style_text_font(zune_album, fonts_metro_name(false), 0);
	scrolltext_apply(zune_album);
	// Playback progress: a line, with the knob only under a finger.
	progress_slider = lv_slider_create(zune_page);
	lv_obj_set_ext_click_area(progress_slider, ZUNE_BAR_CLICK);
	lv_slider_set_range(progress_slider, 0, 1000);
	lv_obj_set_style_opa(progress_slider, LV_OPA_TRANSP, LV_PART_KNOB);
	lv_obj_set_style_opa(progress_slider, LV_OPA_COVER, LV_PART_KNOB | LV_STATE_PRESSED);

	lv_obj_set_style_radius(progress_slider, LV_RADIUS_CIRCLE, LV_PART_MAIN);
	lv_obj_set_style_bg_color(progress_slider, lv_color_make(255, 255, 255), LV_PART_MAIN);
	lv_obj_set_style_bg_opa(progress_slider, LV_OPA_30, LV_PART_MAIN);

	lv_obj_set_style_radius(progress_slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(progress_slider, theme()->accent, LV_PART_INDICATOR);

	lv_obj_set_style_radius(progress_slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
	lv_obj_set_style_bg_color(progress_slider, theme()->accent, LV_PART_KNOB);
	lv_obj_set_style_border_color(progress_slider, lv_color_white(), LV_PART_KNOB);
	lv_obj_set_style_border_opa(progress_slider, LV_OPA_COVER, LV_PART_KNOB);
	lv_obj_set_style_border_width(progress_slider, PROGRESS_KNOB_RING, LV_PART_KNOB);
	lv_obj_set_style_pad_all(progress_slider, PROGRESS_KNOB_GROW, LV_PART_KNOB);
	lv_obj_set_style_shadow_width(progress_slider, 8, LV_PART_KNOB);
	lv_obj_set_style_shadow_opa(progress_slider, LV_OPA_40, LV_PART_KNOB);
	lv_obj_set_style_shadow_color(progress_slider, lv_color_black(), LV_PART_KNOB);
	lv_obj_set_style_shadow_offset_y(progress_slider, 1, LV_PART_KNOB);

	lv_obj_add_event_cb(progress_slider, progress_slider_event_cb, LV_EVENT_ALL, NULL);

	// The two clocks, under the ends of the bar and within its reach.
	below_slider_obj = lv_obj_create(zune_page);
	lv_obj_remove_style_all(below_slider_obj);
	lv_obj_set_height(below_slider_obj, LV_SIZE_CONTENT);
	lv_obj_set_scrollable(below_slider_obj, false);
	lv_obj_set_clickable(below_slider_obj, false);
	lv_obj_t **const clocks[] = {&elapsed_label, &remaining_label};
	for (int i = 0; i < 2; i++) {
		*clocks[i] = lv_label_create(below_slider_obj);
		lv_label_set_text(*clocks[i], "0:00");
		lv_obj_add_style(*clocks[i], &theme_style_text, 0);
		lv_obj_set_style_text_font(*clocks[i], &font_ui_22_bold, 0);
		lv_obj_set_align(*clocks[i], i == 0 ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID);
	}
	podcast_badge = lv_image_create(zune_page);
	lv_image_set_src(podcast_badge, &icon_podcast_badge); // not recoloured: it is outlined in white
	lv_obj_set_hidden(podcast_badge, true);

	zune_lyrics = zune_button(zune_page, &icon_ring_lyrics, ZUNE_RING, ZUNE_RING_W, zune_lyrics_cb);

	zune_next_box = lv_obj_create(zune_page);
	lv_obj_remove_style_all(zune_next_box);
	lv_obj_set_scrollable(zune_next_box, false);
	lv_obj_set_event_bubble(zune_next_box, true);
	lv_obj_add_event_cb(zune_next_box, zune_next_cb, LV_EVENT_SHORT_CLICKED, NULL);
	for (int i = 0; i < ZUNE_NEXT; i++) {
		zune_next[i] = lv_label_create(zune_next_box);
		lv_label_set_text(zune_next[i], "");
		lv_label_set_long_mode(zune_next[i], LV_LABEL_LONG_CLIP);
		lv_obj_set_pos(zune_next[i], 0, i * ZUNE_NEXT_STEP);
		lv_obj_set_width(zune_next[i], lv_pct(100));
		lv_obj_set_style_text_color(zune_next[i], lv_color_make(210, 210, 210), 0);
		lv_obj_set_style_text_font(zune_next[i], fonts_metro(false), 0);
	}

	zune_foot = zune_layer(zune_box);
	zune_shuffle = zune_button(zune_foot, &icon_shuffle, ZUNE_RING, ZUNE_RING_W, zune_shuffle_cb);
	// In the same corner on a book, which has a speed and no queue.
	speed_btn_obj = zune_button(zune_foot, &icon_play_speed, ZUNE_RING, ZUNE_RING_W, speed_btn_event_cb);
	lv_obj_set_hidden(speed_btn_obj, true);
	repeat_btn_obj = zune_button(zune_foot, &icon_repeat_all, ZUNE_RING, ZUNE_RING_W, repeat_btn_event_cb);
	repeat_btn_icon = lv_obj_get_child(repeat_btn_obj, 0);
	lv_obj_set_ext_click_area(speed_btn_obj, CORNER_BTN_EXT_CLICK);
	lv_obj_set_ext_click_area(repeat_btn_obj, CORNER_BTN_EXT_CLICK);
	zune_status = lv_obj_create(player_screen); // over the controls as well
	lv_obj_remove_style_all(zune_status);
	lv_obj_set_size(zune_status, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_align(zune_status, LV_ALIGN_TOP_RIGHT, -ZUNE_LEFT, 12);
	lv_obj_set_clickable(zune_status, false);
	lv_obj_set_hidden(zune_status, true);
	lv_obj_set_flex_flow(zune_status, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(zune_status, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(zune_status, 12, 0);
	lv_obj_set_style_text_color(zune_status, lv_color_white(), 0);
	zune_clock = clocklabel_create(zune_status, &font_ui_22, 22, &font_ui_14, 14);
	zune_status_icon = lv_image_create(zune_status);
	lv_obj_set_style_image_recolor(zune_status_icon, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(zune_status_icon, LV_OPA_COVER, 0);
	zune_battery = lv_label_create(zune_status);
	lv_label_set_text(zune_battery, "");
	lv_obj_set_style_text_font(zune_battery, &font_ui_22, 0);

	// Over the words as well, so on the panel they come in on.
	zune_ctl = zune_layer(cover_panel);
	lv_obj_set_hidden(zune_ctl, true);
	lv_obj_set_clickable(zune_ctl, true);
	lv_obj_set_style_bg_color(zune_ctl, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(zune_ctl, ZUNE_CTL_OPA, 0);
	lv_obj_add_event_cb(zune_ctl, zune_ctl_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(zune_ctl, zune_ctl_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(zune_ctl, zune_ctl_cb, LV_EVENT_SHORT_CLICKED, NULL);
	zune_louder = zune_button(zune_ctl, &icon_ring_plus, 104, 0, zune_volume_cb);
	zune_softer = zune_button(zune_ctl, &icon_ring_minus, 104, 0, zune_volume_cb);
	lv_obj_t **const words[] = {&zune_volume, &zune_volume_word, &zune_ctl_artist, &zune_ctl_title};
	for (int i = 0; i < 4; i++) {
		*words[i] = lv_label_create(zune_ctl);
		lv_label_set_text(*words[i], "");
		lv_obj_set_style_text_color(*words[i], lv_color_white(), 0);
	}
	lv_label_set_text(zune_volume_word, tr("player_volume"));
	lv_obj_set_style_text_font(zune_volume_word, fonts_metro_caption(), 0);
	lv_obj_set_style_text_font(zune_ctl_artist, fonts_metro_caption(), 0);
	lv_obj_set_style_text_font(zune_ctl_title, fonts_metro_row(), 0);
	// Where the track is in the queue: a bearing, not a reading.
	queue_position_label = lv_label_create(zune_ctl);
	lv_label_set_text(queue_position_label, "");
	lv_obj_add_style(queue_position_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(queue_position_label, &font_ui_18, 0);
	more_btn_obj = zune_button(zune_ctl, &icon_ellipsis_vertical, 56, 0, more_btn_event_cb);
	more_btn_icon = lv_obj_get_child(more_btn_obj, 0);
	lv_obj_set_ext_click_area(more_btn_obj, CORNER_BTN_EXT_CLICK);
	lv_obj_set_event_bubble(more_btn_obj, true);
	for (int i = 2; i < 4; i++) {
		lv_label_set_long_mode(*words[i], LV_LABEL_LONG_CLIP);
		lv_obj_set_width(*words[i], page_w - 2 * ZUNE_LEFT - 70);
	}
	lv_obj_t *const volume[] = {zune_louder, zune_softer};
	for (int i = 0; i < 2; i++) {
		lv_obj_set_event_bubble(volume[i], true);
		lv_obj_add_event_cb(volume[i], zune_volume_cb, LV_EVENT_LONG_PRESSED_REPEAT, NULL);
	}
	zune_ctl_timer = lv_timer_create(zune_ctl_timer_cb, ZUNE_CTL_MS, NULL);
	lv_timer_pause(zune_ctl_timer);

	const lv_event_code_t swipe[] = {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST};
	for (int i = 0; i < 4; i++) {
		lv_obj_add_event_cb(cover_panel, zune_swipe_cb, swipe[i], NULL);
	}
	lv_obj_add_event_cb(cover_panel, zune_tap_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(cover_panel, zune_tap_cb, LV_EVENT_SHORT_CLICKED, NULL);
	lv_obj_add_event_cb(cover_panel, zune_tap_cb, LV_EVENT_LONG_PRESSED, NULL);
}

// Reads the current device state and reconciles the UI against it. This is the
// single point that keeps the play/pause button and the progress bar from
// going stale once a track finishes on its own.
static void update_progress(void) {
	// Auto-advance or loop the folder when the track has played through.
	if (device_state_take_completion()) {
		handle_track_finished();
	}

	device_state_t state;
	device_state_get(&state);

	// The live source moves under the player: the station's own name comes
	// with the connection, the on-air title arrives later and keeps changing,
	// the artwork lands when its download finishes -- and the whole thing
	// ends by itself when a station drops for good. None of that goes through
	// a track change, so it is followed here.
	{
		static bool was_live;
		static unsigned last_serial;
		unsigned serial = radio_now_serial();

		if (state.live != was_live) {
			was_live = state.live;
			last_serial = serial;
			// In or out of live: the whole display changes hands.
			refresh_now_playing();
			device_state_get(&state);
		} else if (state.live && serial != last_serial) {
			last_serial = serial;
			refresh_live_texts(&state);
		}
	}

	if (state.live) {
		collect_radio_favicon();
		radio_globe_tick(!lv_obj_is_hidden(player_screen) && power_screen_is_on());
	}

	// Asked on every poll and not only at a track change, for the routes that
	// are not one: a phone claiming the output over AirPlay does not change the
	// track -- it takes the DAC away under the one that is loaded -- and the
	// answer here has to follow it. Two string compares and a struct copy,
	// twice a second.
	update_layout(&state);
	// Likewise the transport: radio.txt can be reloaded under a station, which
	// decides whether previous and next are there for it.
	apply_live_mode(state.live);
	apply_connecting();
	if (state.live) position_radio_station_row();

	// The bar itself is set by set_progress_label() below, which knows
	// whether it stands for the file or for the chapter.
	if (state.progress_total_secs > 0) {
		current_total_length = state.progress_total_secs;
	}

	// The truth the smoothing works from, and the moment it was true. Taken
	// here and not in the smoothing itself, so the two can never drift: every
	// poll puts the interpolation back on the playback thread's own figure.
	progress_anchor_secs = state.progress_current_secs;
	progress_anchor_tick = lv_tick_get();
	progress_running = state.status == AUDIO_STATUS_PLAYING && state.progress_total_secs > 0;
	smooth_timer_sync();

	set_progress_label(state.progress_current_secs, current_total_length);
	if (state.status == AUDIO_STATUS_PLAYING && !state.live) {
		device_state_read_ahead(state.progress_current_secs, state.progress_total_secs);
	}
	lyrics_request(&state);
	lyrics_follow(state.progress_current_secs);
	apply_playback_status(state.status);
	// Asked every poll rather than only on a track change: the answer comes
	// from the audiobook index, which a scan finishing can change under a
	// track that is already playing. Both answers come from the path every
	// time -- a flag raised at start would have to be cleared on every route
	// by which the track can change, and the first one forgotten leaves the
	// player dressed as a podcast over a song.
	apply_audiobook_mode(!state.live && audiobook_is_playing(),
						 !state.live && podcastcache_is_episode(state.current_file));
	update_format_label(&state); // the rate/bits settle shortly after the start
	zune_sync(&state);

	// The status LED follows playback promptly from here (the battery poll
	// only comes round once a minute). Only writes when the colour changes.
	// A podcast lights purple instead of the sample-rate colour.
	led_update_playback(state.status == AUDIO_STATUS_PLAYING, state.stream_sample_rate,
						!state.live && podcastcache_is_episode(state.current_file),
						!state.live && audio_get_dsd_multiple() > 0);

	// Where the book got to. Not the same thing as "remember track" below and
	// not subject to its switch: that setting is about which track comes back
	// on the next boot, while this is the whole point of a book -- it is
	// remembered per book, it survives listening to something else in between,
	// and turning it off would make the feature meaningless. Throttled inside
	// audiobook_note_position(); forced whenever playback stops or pauses, so
	// a shutdown loses at most a few seconds.
	if (!state.live && audiobook_mode) {
		bool stopped_itself = audiobook_auto_stop(&state);

		static audio_status_t book_last_status = AUDIO_STATUS_STOPPED;
		bool changed = state.status != book_last_status;
		book_last_status = state.status;
		// Not when it has just stopped itself: that path already wrote the
		// position it stopped at, and this snapshot is from before the seek.
		if (!stopped_itself) {
			audiobook_note_position(state.progress_current_secs, state.progress_total_secs,
									changed || state.status != AUDIO_STATUS_PLAYING);
		}
	}

	// Where a podcast episode got to, kept per episode in the same spirit:
	// throttled inside podcaststate_note(), forced when the playback state
	// changes.
	if (!state.live && podcastcache_is_episode(state.current_file)) {
		static audio_status_t episode_last_status = AUDIO_STATUS_STOPPED;
		bool episode_changed = state.status != episode_last_status;
		episode_last_status = state.status;
		podcaststate_note(state.current_file, state.progress_current_secs, state.progress_total_secs,
						  episode_changed);
	}

	// "Remember track". The decision, and the writing, live in device_state.c:
	// the power menu and the automatic shutdown have to do the same thing on
	// their way out, and neither of them comes through here.
	device_state_remember_note();
}

void player_screen_play_pause(void) {
	// A live stream has no position to come back to, so this is a stop, not a
	// pause: the connection goes, the station stays on screen, and pressing
	// play again reconnects to it. Not while it is still connecting.
	if (radio_is_active()) {
		if (radio_is_connecting()) {
			return;
		}
		if (radio_is_playing()) {
			radio_stop();
		} else {
			radio_resume();
		}
		player_refresh_now_playing();
		return;
	}

	audio_status_t new_status = device_state_toggle_play_pause();
	apply_playback_status(new_status); // optimistic UI update; next poll reconciles against the real status
}

static void play_btn_event_cb(lv_event_t *e) {
	(void)e;
	player_screen_play_pause();
}

// What the on-screen prev/next buttons do. On a book or a podcast they are
// jumps of seconds; on a track they are previous/next, Spotify style -- within
// the first few seconds of a track prev moves to the previous one, later it
// restarts the current one. Public so the control centre can do exactly this:
// the same buttons cannot mean two different things in the two places. (The
// physical side keys stay episode changes on a podcast: see
// player_key_prev/next.)
// Previous and next on a stream. True when the press was the stream's: it
// changed station along the list the station came from, or there was nowhere
// to go, or the station is still connecting (see apply_connecting()), and it
// did nothing. False when no station is loaded and the press is the queue's.
static bool live_step(int step) {
	if (!radio_is_active()) {
		return false;
	}
	if (radio_is_connecting()) {
		return true;
	}
	if (radio_step(step)) {
		refresh_now_playing();
	}
	return true;
}

void player_screen_prev(void) {
	if (live_step(-1)) {
		return;
	}

	device_state_t state;
	device_state_get(&state);

	// On a book these two are not "previous chapter" and "next chapter": they
	// are ten seconds back and ten seconds on, which is what somebody who
	// missed a sentence reaches for. Chapters have their own list.
	if (audiobook_mode || podcast_mode) {
		int back = podcast_mode && !audiobook_mode ? podcast_skip_back() : audiobook_skip_back();
		audiobook_seek_by(-(double)back, &state);
		update_progress();
		return;
	}

	// Past the first three seconds, prev restarts the track instead of leaving
	// it: the same rule every player follows, so a double press is what goes
	// back.
	if (state.progress_current_secs > 3.0) {
		device_state_seek(0); // far enough in -> restart current track
	} else if (device_state_prev(NULL, 0)) {
		refresh_now_playing(); // near the start -> go to previous track
	} else {
		device_state_seek(0); // no queue -> just restart
	}

	update_progress();
}

void player_screen_next(void) {
	if (live_step(1)) {
		return;
	}

	if (audiobook_mode || podcast_mode) {
		device_state_t state;
		device_state_get(&state);
		int fwd = podcast_mode && !audiobook_mode ? podcast_skip_forward() : audiobook_skip_forward();
		audiobook_seek_by((double)fwd, &state);
		update_progress();
		return;
	}

	if (device_state_next(NULL, 0)) {
		refresh_now_playing();
	}
	update_progress();
}

static void prev_btn_event_cb(lv_event_t *e) {
	(void)e;
	player_screen_prev();
}

static void next_btn_event_cb(lv_event_t *e) {
	(void)e;
	player_screen_next();
}

// --- hardware transport keys ---
//
// They do exactly what the on-screen buttons do, whichever page is showing:
// the player does not have to be open for the keys on the side of the device
// to work.

void player_key_play_pause(void) {
	apply_playback_status(device_state_toggle_play_pause());
}

void player_key_next(void) {
	if (live_step(1)) {
		return;
	}

	// On a track coming from DLNA, "next" is a question for the phone: the
	// queue is its own.
	if (dlna_owns_playback()) {
		dlna_request_next();
		return;
	}

	// The side keys stay previous/next track on a podcast, deliberately. A
	// book is a single file, so "next track" means nothing there and the keys
	// become jumps. A podcast sits in a real queue of episodes: if the side
	// keys also jumped thirty seconds, there would be no way to reach the next
	// episode without opening the queue. This way both exist -- jumps on
	// screen, episode change under the finger.
	if (audiobook_mode) {
		device_state_t state;
		device_state_get(&state);
		audiobook_seek_by((double)audiobook_skip_forward(), &state);
		update_progress();
		return;
	}

	if (device_state_next(NULL, 0)) {
		refresh_now_playing();
	}
	update_progress();
}

void player_key_prev(void) {
	if (live_step(-1)) {
		return;
	}

	device_state_t state;
	device_state_get(&state);

	if (dlna_owns_playback()) {
		// As elsewhere: within the first few seconds go back to the start,
		// later ask for the previous track -- only here the phone is asked.
		if (state.progress_current_secs > 3.0) {
			device_state_seek(0);
		} else {
			dlna_request_prev();
		}
		return;
	}

	if (audiobook_mode) {
		audiobook_seek_by(-(double)audiobook_skip_back(), &state);
		update_progress();
		return;
	}

	if (state.progress_current_secs > 3.0) {
		device_state_seek(0);
	} else if (device_state_prev(NULL, 0)) {
		refresh_now_playing();
	} else {
		device_state_seek(0);
	}
	update_progress();
}

// The book's menu. A book with no chapters still lists them, and says so when
// asked: a plainer answer than an entry that comes and goes between books.
static void book_chapters_action(void *user) {
	(void)user;
	if (audiobook_has_chapters) {
		chapters_open();
	} else {
		gui_notify_popup("player_this_audiobook_has_no_chapters_2");
	}
}

static void book_add_bookmark_action(void *user) {
	(void)user;
	audiobookextras_add_bookmark();
}

static void book_bookmarks_action(void *user) {
	(void)user;
	audiobookextras_open_current_bookmarks();
}

static void book_summary_action(void *user) {
	(void)user;
	audiobookextras_open_current_summary();
}

// The overflow button: the book's menu on a book, the episode queue on a
// podcast, the track menu on anything else.
static void more_open(void) {
	if (audiobook_mode) {
		static const popover_item_t BOOK_ITEMS[] = {
			{"chapters", book_chapters_action, NULL},
			{"audiobook_add_bookmark", book_add_bookmark_action, NULL},
			{"bookmarks", book_bookmarks_action, NULL},
			{"audiobook_summary", book_summary_action, NULL},
		};
		popover_show(more_btn_obj, BOOK_ITEMS, (int)(sizeof(BOOK_ITEMS) / sizeof(BOOK_ITEMS[0])));
		return;
	}
	// A podcast has no chapters: it has episodes, and the episodes are already
	// the queue. The button goes straight there.
	if (podcast_mode) {
		trackmenu_open_queue();
		return;
	}
	trackmenu_open(more_btn_obj);
}

static void more_btn_event_cb(lv_event_t *e) {
	(void)e;
	more_open();
}

// Steps to the next of the repeats; shuffling has a ring of its own.
static void repeat_btn_event_cb(lv_event_t *e) {
	(void)e;
	playlist_set_mode(playlist_mode_repeat_next(playlist_get_mode()));
	update_repeat_button();
}

static void progress_slider_event_cb(lv_event_t *e) {
	lv_event_code_t code = lv_event_get_code(e);

	if (code == LV_EVENT_PRESSED) {
		lv_timer_pause(progress_slider_timer); // the poll must not fight the finger
		if (smooth_timer) {
			lv_timer_pause(smooth_timer); // nor the smoothing, which would drag it back
		}
	}

	if (code == LV_EVENT_RELEASED) {
		lv_timer_resume(progress_slider_timer);

		int value = lv_slider_get_value(progress_slider);

		double seconds = view_seconds(value);

		device_state_seek(seconds);

		lv_timer_resume(progress_slider_timer);
	}

	if (code == LV_EVENT_VALUE_CHANGED) {
		// While dragging, the left clock previews where the knob would land.
		int value = lv_slider_get_value(progress_slider);

		double seconds = view_seconds(value);

		formatDoubleSeconds(seconds - view_start, progress_label_text, sizeof(progress_label_text));
		lv_label_set_text(elapsed_label, progress_label_text);
		write_right_clock(seconds - view_start);
	}
}

// The poll: collects finished artwork and reconciles the UI with playback.
// Carries the bar forward between polls. Draws nothing unless the picture would
// change: the slider is told a value only when its own scale says a different
// one.
static void smooth_timer_cb(lv_timer_t *timer) {
	(void)timer;
	if (!progress_running || view_length <= 0.1) {
		return;
	}
	// Nothing is drawn for a screen nobody is looking at, or for a page that is
	// not the one on show. Drawing a dark panel is work this device cannot
	// spare and has paid for before.
	if (!sheet_open || !power_screen_is_on()) {
		return;
	}

	double seconds = progress_anchor_secs + (double)lv_tick_elaps(progress_anchor_tick) / 1000.0;
	if (seconds > view_start + view_length) {
		seconds = view_start + view_length; // the poll will say what happens next
	}

	int value = view_value(seconds);
	if (value != lv_slider_get_value(progress_slider)) {
		lv_slider_set_value(progress_slider, value, LV_ANIM_OFF);
	}
	lyrics_follow(seconds);
}

static void progress_slider_timer_cb(lv_timer_t *timer) {
	(void)timer;
	apply_cover_id_result(); // "is the new track's picture the one already up?"
	apply_cover_result();	 // artwork the worker has finished since last tick
	update_progress();
}

// The boot-time restore: the remembered track, paused at its position.
void player_restore_track(const char *filepath, double position) {
	device_state_restore_file(filepath, position);
	player_refresh_now_playing();
}

// The same, with the queue that was saved alongside it.
void player_restore_index(library_index_t *ix, int start_index, const char *const *extra, const int *extra_slots,
						  int extra_count, const char *filepath, double position) {
	device_state_restore_index(ix, start_index, extra, extra_slots, extra_count, filepath, position);
	player_refresh_now_playing();
}

void player_restore_list(const char *const *list, int count, int start_index, bool custom, const char *filepath,
						 double position) {
	device_state_restore_list(list, count, start_index, custom, filepath, position);
	player_refresh_now_playing();
}

// Loads and starts a new file, updating the now-playing info. Also rebuilds
// the folder queue inside device_state, so playback carries on to the
// following tracks when this one finishes.
void player_play_file(const char *filepath) {
	device_state_play_file(filepath); // builds folder queue, loads metadata, starts playback

	player_refresh_now_playing();
}

// audio_pause() rather than device_state_toggle_play_pause(): this is a pause,
// not a toggle, and the toggle would start a stopped radio station playing
// again. The button glyph is corrected here rather than left to the next poll
// because half a second of a pause button over a paused track reads as a
// control that did not take.
bool player_cover_accent(void) { return cover_accent; }

void player_cover_accent_set(bool on) {
	if (on == cover_accent) {
		return;
	}
	cover_accent = on;
	config_set_bool("screen", "cover_accent", on);
	config_save();
	paint_transport_tint();
}

bool player_artist_photos(void) { return artist_photos; }

// The next poll asks for the photo, or takes it down.
void player_artist_photos_set(bool on) {
	artist_photos = on;
	config_set_bool("screen", "artist_photos", on);
	config_save();
}

void player_output_unplugged(const char *what) {
	if (audio_get_status() != AUDIO_STATUS_PLAYING) {
		return;
	}
	printf("player: %s unplugged; pausing\n", what ? what : "the output");
	audio_pause();
	apply_playback_status(AUDIO_STATUS_PAUSED);
}

// A pause and not a stop, and for the same reason as the one above: the point
// of falling asleep to something is finding it where it was in the morning.
static void sleep_timer_cb(lv_timer_t *timer) {
	(void)timer;
	bool expired = false;
	for (int i = 0; i < SLEEPTIMER_COUNT; i++) {
		expired = sleeptimer_expired((sleeptimer_kind_t)i) || expired;
	}
	if (!expired || audio_get_status() != AUDIO_STATUS_PLAYING) {
		return;
	}

	// A book being put down has two things to settle that a track does not: the
	// rewind that the next play would otherwise add -- it is for a sentence
	// somebody interrupted, not for one the player stopped on purpose -- and
	// the position, written through rather than left to the ten second throttle.
	if (audiobook_is_playing()) {
		device_state_t state;
		device_state_get(&state);
		audiobook_suppress_rewind_once();
		audio_pause();
		apply_playback_status(AUDIO_STATUS_PAUSED);
		audiobook_note_position(state.progress_current_secs, 0, true);
		return;
	}

	audio_pause();
	apply_playback_status(AUDIO_STATUS_PAUSED);
}

// The artist line again, after "Use track artist" has been switched. Not a
// whole refresh_now_playing(): nothing else on the page has changed, and that
// would decode the cover and ask for the lyrics all over again.
void player_refresh_artist(void) {
	if (!song_artist_label) {
		return;
	}
	device_state_t state;
	device_state_get(&state);
	if (state.live || !state.current_file[0]) {
		return;
	}
	show_artist(&state);
}

// Public face of refresh_now_playing, for callers that started playback
// through device_state themselves (the library lists hand over a whole
// queue rather than a single file).
void player_refresh_now_playing(void) {
	refresh_now_playing();

	// Playback may have been started by something that also set the mode --
	// the favourites shuffle button forces shuffle on its way in -- so the
	// repeat/shuffle glyph is refreshed here too, not only when it is tapped.
	update_repeat_button();

	device_state_t state;
	device_state_get(&state);
	apply_playback_status(state.status);
}


// ---------------------------------------------------------------------------
// the sheet: dragging the player in and out
// ---------------------------------------------------------------------------

// How far across the screen the drag has to get before letting go opens (or
// closes) it rather than snapping back. A third is enough to feel deliberate
// without demanding the whole width.
#define SHEET_COMMIT_FRACTION 3

#define SHEET_ANIM_MS 220

// Sideways movement past this is a drag, not a tap.
#define DRAG_COMMIT_PX 10

static int sheet_width;
static lv_obj_t *sheet_under; // the page the sheet first slid over

// Where the sheet was when the finger went down, and where the finger was.
static int drag_origin_x;
static lv_point_t drag_start_point;
static bool dragging;

// True once a gesture has moved far enough sideways to count as a drag. Read
// by the tap handlers on the pages behind, so that swiping across a menu tile
// does not also select it.
static bool drag_committed;

static void sheet_anim_x_cb(void *obj, int32_t value) {
	lv_obj_set_x((lv_obj_t *)obj, (int)value);
	// The chevron belongs to the sheet while it moves: ride its edge, and
	// snap back into the page's corner once the sheet is fully away.
	back_btn_translate(value >= sheet_width ? 0 : value);
}

// Moves the sheet to `x` (0 = fully open, sheet_width = fully out of the way).
static void sheet_move_to(int x, bool animate) {
	if (x < 0) {
		x = 0;
	}
	if (x > sheet_width) {
		x = sheet_width;
	}

	// Never race a slide that is still running. A slide left to finish after a
	// new one has started parks the sheet off screen while everything else
	// believes it is open -- the page underneath showing, no status bar, and no
	// way back to the player.
	lv_anim_delete(player_screen, sheet_anim_x_cb);

	if (!animate) {
		lv_obj_set_x(player_screen, x);
		back_btn_translate(x >= sheet_width ? 0 : x);
		return;
	}

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, player_screen);
	lv_anim_set_exec_cb(&a, sheet_anim_x_cb);
	lv_anim_set_values(&a, lv_obj_get_x(player_screen), x);
	lv_anim_set_duration(&a, SHEET_ANIM_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_start(&a);
}

bool player_sheet_is_open(void) { return sheet_open; }

bool player_sheet_drag_active(void) { return drag_committed; }

static void sheet_open_to(bool animate) {
	// Nothing to show while another mode owns the sound: the sheet is about a
	// track this player is playing, and in Bluetooth receiver mode the track is
	// on somebody else's machine. Refusing to open is the honest answer -- an
	// opened sheet would show the last thing played here, paused, over music
	// that is coming out of the jack right now.
	if (btreceiver_is_active()) {
		return;
	}

	if (!sheet_open) {
		// Remember the opener: leaving the player must always land back here,
		// whatever the pages under the sheet did in the meantime.
		sheet_under = lv_screen_active();
	}
	sheet_open = true;
	radio_globe_tick(live_mode && power_screen_is_on());
	smooth_timer_sync();
	back_btn_player_mode(true);
	lyrics_screen_hold_update();

	// Explicitly the bottom-most thing on the top layer: it covers the page it
	// slides over, while the status bar and the floating back button stay drawn
	// above it, exactly where the page underneath put them. Nothing shared is
	// moved or hidden, so nothing shared slides around during the drag.
	lv_obj_set_hidden(player_screen, false);
	lv_obj_move_background(player_screen);
	position_radio_station_row();

	// The picture runs to the top edge here, so the bar steps aside. It is hidden
	// rather than moved, which is why nothing slides during the drag.
	topbar_set_hidden(true);

	sheet_move_to(0, animate);
}

static void sheet_hidden_anim_ready_cb(lv_anim_t *a) {
	(void)a;
	if (!sheet_open) {
		lv_obj_set_hidden(player_screen, true);
		radio_globe_tick(false);
	}
	// Whatever page the close landed on, the chevron's visibility is settled
	// once more now that the last animation frame has run -- the fix for the
	// chevron flashing on the main menu for a frame on the way back to it.
	back_btn_sync_visibility();
}

// Every way in but the finger. In Metro the page turns instead of sliding.
void player_sheet_open(bool animate) {
	bool turns = animate && !sheet_open && !btreceiver_is_active() && pageflip_request(NULL);
	sheet_open_to(animate && !turns);
}

static void sheet_close_to(bool animate) {
	bool was_open = sheet_open;
	sheet_open = false;
	smooth_timer_sync();
	back_btn_player_mode(false);
	lyrics_screen_hold_update();
	topbar_set_hidden(false);
	// The tab does not travel with the page: coming back to a player with a
	// panel hanging open is not what leaving it looked like.
	zune_ctl_show(false);

	// Back where the player was opened from, always: if anything switched the
	// page underneath while the sheet was up, put the opener back.
	if (was_open && sheet_under && lv_screen_active() != sheet_under) {
		switch_screen_no_history(sheet_under);
	}
	// The page underneath stays loaded while the sheet covers it, so nothing
	// tells it to look at its list again.
	medialist_refresh_visible();

	if (!animate) {
		sheet_move_to(sheet_width, false); // and no slide left running
		lv_obj_set_hidden(player_screen, true);
		radio_globe_tick(false);
		back_btn_sync_visibility();
		return;
	}

	lv_anim_t a;
	lv_anim_init(&a);
	lv_anim_set_var(&a, player_screen);
	lv_anim_set_exec_cb(&a, sheet_anim_x_cb);
	lv_anim_set_values(&a, lv_obj_get_x(player_screen), sheet_width);
	lv_anim_set_duration(&a, SHEET_ANIM_MS);
	lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
	lv_anim_set_completed_cb(&a, sheet_hidden_anim_ready_cb);
	lv_anim_start(&a);
}

void player_sheet_close(bool animate) {
	bool was_open = sheet_open;
	sheet_close_to(animate && !(was_open && pageflip_possible()));
	if (animate && was_open) {
		pageflip_request(NULL); // last: closing may put another page back
	}
}

// Runs from lv_async_call, one tick after the gesture's own events (RELEASED,
// then CLICKED) have all been delivered: the suppression the flag exists for
// has happened by then, and nothing later may still be blocked by it.
static void drag_committed_clear_cb(void *unused) {
	(void)unused;
	drag_committed = false;
}

// One handler for both directions. `opening` is passed as the user data: true
// when the drag starts on something behind the sheet, false when it starts on
// the sheet itself.
static void sheet_drag_cb(lv_event_t *e) {
	bool opening = (bool)(uintptr_t)lv_event_get_user_data(e);
	lv_event_code_t code = lv_event_get_code(e);

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}

	if (code == LV_EVENT_PRESSED) {
		if (opening == sheet_open || (!opening && zune_on_sleeve())) {
			return; // dragging the wrong way for the current state, or for a song
		}

		lv_indev_get_point(indev, &drag_start_point);
		drag_origin_x = opening ? sheet_width : 0;
		dragging = true;

		drag_committed = false;

		if (opening) {
			// It has to be on screen to be dragged, even if only by a pixel.
			lv_obj_set_hidden(player_screen, false);
			lv_obj_move_background(player_screen);
			lv_obj_set_x(player_screen, sheet_width);
		}
		return;
	}

	if (!dragging) {
		return;
	}

	lv_point_t point;
	lv_indev_get_point(indev, &point);
	int dx = point.x - drag_start_point.x;

	if (code == LV_EVENT_PRESSING) {
		// Vertical scrolling must still work: the moment LVGL is scrolling
		// something this press is a scroll, and once the movement reads as
		// vertical it stays a scroll -- no more sideways shimmy of the page
		// during a fast flick.
		if (!drag_committed) {
			if (lv_indev_get_scroll_obj(indev)) {
				dragging = false;
				return;
			}
			int dy = point.y - drag_start_point.y;
			if (LV_ABS(dy) >= DRAG_COMMIT_PX && LV_ABS(dy) > LV_ABS(dx)) {
				dragging = false;
				return;
			}
			if (LV_ABS(dx) < DRAG_COMMIT_PX || LV_ABS(dx) < 2 * LV_ABS(dy)) {
				return;
			}
			drag_committed = true;
			pageflip_finish(); // the finger has the page now
		}

		sheet_move_to(drag_origin_x + dx, false);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		dragging = false;

		int travelled = opening ? -dx : dx;
		bool commit = travelled > (sheet_width / SHEET_COMMIT_FRACTION);

		if (opening) {
			commit ? sheet_open_to(true) : sheet_close_to(true);
		} else {
			commit ? sheet_close_to(true) : sheet_open_to(true);
		}

		// The flag must not outlive the gesture. Waiting for the next PRESSED on
		// an attached object is not enough -- the browser list is not one, so
		// every tap on a row after a swipe would be discarded as part of a drag.
		// Deferred rather than cleared here, because the CLICKED event of this
		// same gesture still has to see it.
		lv_async_call(drag_committed_clear_cb, NULL);
	}
}

// The control centre, from the player too.
//
// Every other page pulls it down from the status bar, and this page hides the
// status bar, so there is nothing to pull. This strip stands in for it:
// the same gesture, in the same place, on a piece of the artwork that has
// nothing else to do. The bar comes back for as long as the sheet is up (see
// quickpanel.c), so what the finger lands on afterwards is what it expected.
//
// Vertical dominance is required before it engages: a sideways drag across the
// top of the artwork is somebody putting the player away, not somebody
// reaching for the brightness.
static void panel_edge_drag_cb(lv_event_t *e) {
	static lv_point_t start;
	static bool tracking;
	static bool engaged;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}

	lv_event_code_t code = lv_event_get_code(e);
	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		tracking = !quickpanel_is_open();
		engaged = false;
		return;
	}
	if (!tracking) {
		return;
	}

	lv_point_t p;
	lv_indev_get_point(indev, &p);
	int dy = p.y - start.y;
	int dx = p.x - start.x;

	if (code == LV_EVENT_PRESSING) {
		if (!engaged) {
			int adx = dx < 0 ? -dx : dx;
			if (dy < 8 || dy <= adx) {
				return; // still just a press, or a sideways one
			}
			engaged = true;
			quickpanel_drag_begin();
		}
		quickpanel_drag_update(dy);
		return;
	}

	if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
		tracking = false;
		if (engaged) {
			engaged = false;
			quickpanel_drag_end();
		}
	}
}

void player_sheet_attach_drag(lv_obj_t *obj, bool opening) {
	if (!obj) {
		return;
	}

	lv_obj_set_clickable(obj, true);
	lv_obj_add_event_cb(obj, sheet_drag_cb, LV_EVENT_PRESSED, (void *)(uintptr_t)opening);
	lv_obj_add_event_cb(obj, sheet_drag_cb, LV_EVENT_PRESSING, (void *)(uintptr_t)opening);
	lv_obj_add_event_cb(obj, sheet_drag_cb, LV_EVENT_RELEASED, (void *)(uintptr_t)opening);
	lv_obj_add_event_cb(obj, sheet_drag_cb, LV_EVENT_PRESS_LOST, (void *)(uintptr_t)opening);
}

// Builds the player sheet: artwork, controls and the poll that drives them.
void player_init(gui_config_t *cfg) {
	// The artwork decodes on the shared worker; make sure it exists before
	// the first track can be started. Safe to call more than once.
	coverloader_start();
	// The next track's picture is not read ahead once the cover side has no
	// use for it.
	readahead_set_picture_known(cover_picture_known);

	lv_obj_add_style(player_screen, &theme_style_screen, 0);

	// The player is a panel parked just off the right edge (see player.h).
	sheet_width = (int)cfg->screen_width;
	lv_obj_set_size(player_screen, cfg->screen_width, cfg->screen_height);
	lv_obj_set_style_pad_all(player_screen, 0, 0);
	lv_obj_set_style_border_width(player_screen, 0, 0);
	lv_obj_set_style_radius(player_screen, 0, 0);
	lv_obj_set_scrollable(player_screen, false);
	lv_obj_set_pos(player_screen, sheet_width, 0);
	lv_obj_set_hidden(player_screen, true);


	// Geometry first, because everything else hangs off it. On the radio page the
	// globe has a square as wide as the screen, sitting flush at the top (this
	// page hides the status bar), and the controls get whatever height is left.
	// On a panel too short for that, the globe gives up height rather than the
	// controls.
	page_w = (int)cfg->screen_width;
	page_h = (int)cfg->screen_height;
	cover_box_h = page_w;
	int menu_height = page_h - cover_box_h;
	if (menu_height < PLAYER_MENU_MIN_HEIGHT) {
		menu_height = PLAYER_MENU_MIN_HEIGHT;
		cover_box_h = LV_MAX(page_h - menu_height, 64);
	}

	// The radio page's controls block.
	player_menu = lv_obj_create(player_screen);
	lv_obj_set_size(player_menu, cfg->screen_width, menu_height);
	lv_obj_align(player_menu, LV_ALIGN_BOTTOM_MID, 0, 0);
	lv_obj_add_style(player_menu, &theme_style_panel, 0);
	lv_obj_set_flex_flow(player_menu, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(player_menu, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_border_width(player_menu, 0, 0);
	lv_obj_set_style_radius(player_menu, 0, 0);
	lv_obj_set_style_pad_hor(player_menu, cfg->padding, 0);
	int spare = LV_MAX(menu_height - PLAYER_MENU_REF_HEIGHT, 0);
	lv_obj_set_style_pad_ver(player_menu, PLAYER_MENU_PAD_VER + spare / 5, 0);
	lv_obj_set_style_pad_gap(player_menu, PLAYER_MENU_GAP + spare / 5, 0);
	lv_obj_set_scrollable(player_menu, false);
	// Track info: the text on the left, the star and the format on the right.
	lv_obj_t *song_info = lv_obj_create(player_menu);
	song_info_row = song_info;
	lv_obj_set_size(song_info, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(song_info, 0, 0);
	lv_obj_set_style_border_width(song_info, 0, 0);
	lv_obj_set_style_radius(song_info, 0, 0);
	lv_obj_set_style_pad_all(song_info, 0, 0);
	lv_obj_set_style_pad_column(song_info, 10, 0);
	lv_obj_set_flex_flow(song_info, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(song_info, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_scrollable(song_info, false);
	// Every time the row is laid out (a new text size, the row coming back from
	// the other page) the title is lined up with the star again.
	lv_obj_add_event_cb(song_info, song_info_layout_cb, LV_EVENT_LAYOUT_CHANGED, NULL);

	radio_favicon_box = lv_obj_create(song_info);
	lv_obj_remove_style_all(radio_favicon_box);
	lv_obj_set_size(radio_favicon_box, RADIO_FAVICON_SIZE, RADIO_FAVICON_SIZE);
	lv_obj_set_style_radius(radio_favicon_box, 8, 0);
	lv_obj_set_style_clip_corner(radio_favicon_box, true, 0);
	lv_obj_set_scrollable(radio_favicon_box, false);
	lv_obj_set_clickable(radio_favicon_box, false);
	lv_obj_set_hidden(radio_favicon_box, true);
	radio_favicon = lv_image_create(radio_favicon_box);
	lv_obj_center(radio_favicon);
	lv_obj_set_clickable(radio_favicon, false);

	lv_obj_t *song_text = lv_obj_create(song_info);
	song_text_obj = song_text;
	lv_obj_set_height(song_text, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(song_text, 1);
	lv_obj_set_style_bg_opa(song_text, 0, 0);
	lv_obj_set_style_border_width(song_text, 0, 0);
	lv_obj_set_style_pad_all(song_text, 0, 0);
	lv_obj_set_flex_flow(song_text, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scrollable(song_text, false);

	// Long titles scroll rather than end in an ellipsis: on a 480 px panel a
	// good half of real album titles do not fit, and the tail is usually the
	// part that tells them apart.
	song_title_label = lv_label_create(song_text);
	lv_label_set_text(song_title_label, tr("player_no_track_loaded"));
	lv_obj_set_width(song_title_label, lv_pct(100));
	lv_obj_add_style(song_title_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(song_title_label, &font_ui_26, 0);
	scrolltext_apply(song_title_label);

	// The artist line -- see refresh_now_playing().
	song_artist_label = lv_label_create(song_text);
	lv_label_set_text(song_artist_label, "");
	lv_obj_set_width(song_artist_label, lv_pct(100));
	lv_obj_add_style(song_artist_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(song_artist_label, &font_ui_24, 0);
	scrolltext_apply(song_artist_label);
	lv_obj_set_clickable(song_artist_label, true);
	lv_obj_set_event_bubble(song_artist_label, true);
	lv_obj_add_event_cb(song_artist_label, artist_clicked_cb, LV_EVENT_CLICKED, NULL);

	// Right side: the favourite star over the stream format.
	lv_obj_t *song_side = lv_obj_create(song_info);
	song_side_obj = song_side;
	lv_obj_set_size(song_side, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(song_side, 0, 0);
	lv_obj_set_style_border_width(song_side, 0, 0);
	lv_obj_set_style_pad_all(song_side, 0, 0);
	lv_obj_set_style_pad_gap(song_side, 2, 0);
	lv_obj_set_flex_flow(song_side, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(song_side, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_scrollable(song_side, false);

	lv_obj_t *fav_btn = lv_btn_create(song_side);
	fav_btn_obj = fav_btn;
	lv_obj_set_size(fav_btn, FAV_BTN_W, FAV_BTN_H);
	lv_obj_set_style_bg_opa(fav_btn, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(fav_btn, 0, 0);
	lv_obj_set_style_shadow_width(fav_btn, 0, 0);
	lv_obj_set_style_pad_all(fav_btn, 0, 0);
	lv_obj_add_event_cb(fav_btn, fav_btn_event_cb, LV_EVENT_CLICKED, NULL);

	fav_btn_icon = lv_image_create(fav_btn);
	lv_obj_center(fav_btn_icon);
	update_fav_button();

	format_label = lv_label_create(song_side);
	lv_label_set_text(format_label, "");
	lv_obj_add_style(format_label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(format_label, &font_ui_18, 0);

	// Polls playback to keep the slider, the clock and the play/pause icon in
	// sync. It runs from here on, slowing down rather than stopping when
	// nothing is playing (see apply_playback_status).
	smooth_timer = lv_timer_create(smooth_timer_cb, SMOOTH_PERIOD_MS, NULL);
	lv_timer_pause(smooth_timer); // the poll starts it when something is playing

	progress_slider_timer = lv_timer_create(progress_slider_timer_cb, POLL_PERIOD_IDLE_MS, NULL);
	audio_set_completion_hook(track_end_hook);
	// Slowed in standby, never stopped: this timer does more than paint --
	// update_progress() calls device_state_take_completion(), the engine that
	// advances the queue when a track ends on its own. Stopping it when the
	// screen goes off (on the grounds that nobody can see the slider) meant no
	// next track ever started with the screen dark, local files included,
	// until the screen came back on and consumed the completion left waiting.
	// The period is still apply_playback_status's to decide (fast while
	// playing, slow when stopped), in the dark too.
	power_slow_in_standby(progress_slider_timer, POLL_PERIOD_PLAYING_MS);

	// The sleep timer's own tick. Slowed in standby and not stopped, because
	// the screen being dark is the normal case for it -- and slowing it costs
	// nothing in accuracy: the countdown is against the clock, so a late tick
	// stops the music late by however late it was, not by a tick.
	sleep_timer = lv_timer_create(sleep_timer_cb, 1000, NULL);
	lv_timer_pause(sleep_timer); // apply_playback_status starts it when there is a stretch to count
	power_slow_in_standby(sleep_timer, 5000);

	live_spacer = lv_obj_create(player_menu);
	lv_obj_remove_style_all(live_spacer);
	lv_obj_set_size(live_spacer, lv_pct(100), lv_font_get_line_height(&font_ui_18));
	lv_obj_set_hidden(live_spacer, true);

	// Transport: prev, play/pause, next.
	lv_obj_t *player_controls_buttons = lv_obj_create(player_menu);
	controls_row = player_controls_buttons;
	lv_obj_set_size(player_controls_buttons, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_set_style_bg_opa(player_controls_buttons, 0, 0);
	lv_obj_set_style_border_width(player_controls_buttons, 0, 0);
	lv_obj_set_style_radius(player_controls_buttons, 0, 0);
	lv_obj_set_style_pad_all(player_controls_buttons, 0, 0);
	lv_obj_set_flex_flow(player_controls_buttons, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(player_controls_buttons, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	// Lifted a touch off the screen edge.
	lv_obj_set_style_translate_y(player_controls_buttons, -8, 0);

	// No button chrome on prev/next: they sit on top of the blurred artwork,
	// and plain glyphs read better there than filled boxes.
	lv_obj_t *prev_btn = lv_btn_create(player_controls_buttons);
	prev_btn_obj = prev_btn;
	lv_obj_set_size(prev_btn, 76, 76);
	lv_obj_set_style_bg_opa(prev_btn, 0, 0);
	lv_obj_set_style_shadow_width(prev_btn, 0, 0);
	prev_icon = lv_image_create(prev_btn);
	lv_image_set_src(prev_icon, &icon_skip_back);
	lv_obj_add_style(prev_icon, &theme_style_icon, 0);
	lv_obj_center(prev_icon);

	lv_obj_add_event_cb(prev_btn, prev_btn_event_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_style_opa(prev_btn, LV_OPA_40, LV_STATE_DISABLED); // see apply_connecting()

	// Play/pause: a white disc, with the glyph carrying the colour.
	play_btn = lv_btn_create(player_controls_buttons);
	lv_obj_set_size(play_btn, 84, 84);
	lv_obj_set_style_radius(play_btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_bg_color(play_btn, lv_color_white(), 0);
	lv_obj_set_style_bg_opa(play_btn, LV_OPA_COVER, 0);
	lv_obj_set_style_shadow_width(play_btn, 0, 0);
	lv_obj_add_event_cb(play_btn, play_btn_event_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_style_opa(play_btn, LV_OPA_40, LV_STATE_DISABLED);

	play_btn_icon = lv_image_create(play_btn);
	lv_obj_center(play_btn_icon);
	apply_playback_status(AUDIO_STATUS_STOPPED); // start on the play glyph

	lv_obj_t *next_btn = lv_btn_create(player_controls_buttons);
	next_btn_obj = next_btn;
	lv_obj_set_size(next_btn, 76, 76);
	lv_obj_set_style_bg_opa(next_btn, 0, 0);
	lv_obj_set_style_shadow_width(next_btn, 0, 0);
	next_icon = lv_image_create(next_btn);
	lv_image_set_src(next_icon, &icon_skip_forward);
	lv_obj_add_style(next_icon, &theme_style_icon, 0);
	lv_obj_center(next_icon);

	lv_obj_add_event_cb(next_btn, next_btn_event_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_set_style_opa(next_btn, LV_OPA_40, LV_STATE_DISABLED);

	// The square with the globe on the radio page, and the whole screen on the
	// other.
	cover_panel = lv_obj_create(player_screen);
	// Dragging the artwork to the right pushes the player back off screen.
	player_sheet_attach_drag(cover_panel, false);
	lv_obj_set_size(cover_panel, page_w, cover_box_h);
	lv_obj_align(cover_panel, LV_ALIGN_TOP_MID, 0, 0);
	lv_obj_set_style_bg_color(cover_panel, theme()->cover_bg, 0);
	lv_obj_set_style_border_width(cover_panel, 0, 0);
	lv_obj_set_style_radius(cover_panel, 0, 0);
	lv_obj_set_style_pad_all(cover_panel, 0, 0);
	lv_obj_set_scrollable(cover_panel, false);

	// The live badge, top right over the artwork: the one thing that has to be
	// legible at a glance is that this is not a file being played but a
	// broadcast going past. Red because that is what a live indicator is, and
	// deliberately not the accent colour -- it says something about the
	// stream, not about the theme.
	live_badge = lv_label_create(player_screen);
	lv_label_set_text(live_badge, tr("player_live"));
	lv_obj_set_style_text_font(live_badge, &font_ui_18, 0);
	lv_obj_set_style_text_color(live_badge, lv_color_white(), 0);
	lv_obj_set_style_bg_color(live_badge, lv_color_make(224, 27, 36), 0); // Adwaita red
	lv_obj_set_style_bg_opa(live_badge, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(live_badge, 6, 0);
	lv_obj_set_style_pad_hor(live_badge, 10, 0);
	lv_obj_set_style_pad_ver(live_badge, 5, 0);
	lv_obj_align(live_badge, LV_ALIGN_TOP_RIGHT, -BADGE_INSET, BADGE_INSET);
	lv_obj_set_hidden(live_badge, true);

	radio_globe_init(player_screen, cfg->screen_width, cover_box_h);

	zune_build();
	update_repeat_button(); // the mode already in force
	update_speed_button();
	lyrics_build();

	// Last, so it is above the artwork: an invisible strip exactly where the
	// status bar would be, owning the pull-down that opens the control centre.
	lv_obj_t *panel_edge = lv_obj_create(player_screen);
	lv_obj_remove_style_all(panel_edge);
	lv_obj_set_size(panel_edge, cfg->screen_width, cfg->top_bar_height);
	lv_obj_set_pos(panel_edge, 0, 0);
	lv_obj_set_scrollable(panel_edge, false);
	lv_obj_set_clickable(panel_edge, true);
	lv_obj_add_event_cb(panel_edge, panel_edge_drag_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(panel_edge, panel_edge_drag_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(panel_edge, panel_edge_drag_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(panel_edge, panel_edge_drag_cb, LV_EVENT_PRESS_LOST, NULL);
	lv_obj_move_foreground(panel_edge);

	// The Zune page's way back, over that strip: its middle is where the strip
	// is.
	zune_back = zune_button(player_screen, &icon_ring_back, ZUNE_RING, 0, back_btn_cb);
	lv_obj_set_hidden(zune_back, true);
	lv_obj_move_foreground(zune_status);

	cover_accent = config_get_bool("screen", "cover_accent", false);
	artist_photos = config_get_bool("screen", "artist_photos", true);
	device_state_t state;
	device_state_get(&state);
	update_layout(&state);

	theme_register_refresh(player_refresh_theme);
}


