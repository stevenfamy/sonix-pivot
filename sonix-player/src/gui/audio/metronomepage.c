#include "metronomepage.h"

#include <math.h>
#include <stdio.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"
#include "src/system/audio/audio.h"
#include "src/system/audio/metronome.h"
#include "src/system/bluetooth/btreceiver.h"
#include "src/system/core/config.h"
#include "src/system/device/power.h"
#include "src/system/remote/airplay.h"
#include "src/system/streaming/radio.h"

lv_obj_t *metronomepage_screen;

#define DEFAULT_BPM 100
#define DEFAULT_BEATS 4

// How often the arm is drawn again while it moves.
#define FRAME_MS 30

// The widest swing either side of upright, in degrees.
#define SWING_DEG 26.0f

// Taps further apart than this start a new tempo; the last few taps within it
// are averaged.
#define TAP_RESET_MS 2000
#define TAP_KEEP 5

// The pendulum, and the bar of beats it stands on.
#define SWING_TOP 174
#define SWING_REACH 262 // from the pivot to the scale
#define ARM_LENGTH 240
#define ARM_WIDTH 4
#define WEIGHT 44
#define BEAT_HEIGHT 10
#define BEAT_GAP 8

// The tempo: its number and name stand on one line, the steps beside them.
#define TEMPO_BASELINE 552
#define STEP_TOP 482
#define STEP_LEFT 331
#define STEP_BTN 56

// The dial: a mark every beat a minute, which pass under a needle that stands.
#define DIAL_TOP 574
#define DIAL_HEIGHT 68
#define DIAL_TOUCH 24 // more to take hold of, over and under it
#define DIAL_STEP 7
#define DIAL_NEEDLE 42

#define FOOT_TOP 674
#define PLAY_BTN 104

static pivothead_t head;
static lv_obj_t *swing;
static lv_obj_t *bpm_label;
static lv_obj_t *tempo_label;
static lv_obj_t *dial;
static lv_obj_t *tap_label;
static lv_obj_t *beats_label;
static lv_obj_t *play_glyph;
static lv_timer_t *frame_timer;

static float angle;		  // of the arm as drawn, in degrees; positive leans right
static lv_area_t arm_box; // what the arm covers, from the corner of `swing`
static int lit_beat = -1; // the beat shown as being heard, -1 for none
static bool shown_running;
static bool config_dirty;

static uint32_t taps[TAP_KEEP];
static int tap_count;

// The time signatures offered, by beats in a bar.
static const char *const BEAT_NAMES[METRONOME_BEATS_MAX + 1] = {
	"", "1/4", "2/4", "3/4", "4/4", "5/4", "6/8", "7/8",
};

// The Italian tempo marks, which every score uses whatever its language: from
// this many beats a minute up to the next entry.
static const struct {
	int from;
	const char *name;
} TEMPOS[] = {
	{0, "grave"},		{40, "largo"},	   {60, "larghetto"}, {66, "adagio"}, {76, "andante"},
	{108, "moderato"},	{120, "allegro"},  {156, "vivace"},	  {176, "presto"}, {200, "prestissimo"},
};

static const char *tempo_name(int bpm) {
	const char *name = TEMPOS[0].name;
	for (size_t i = 0; i < sizeof(TEMPOS) / sizeof(TEMPOS[0]); i++) {
		if (bpm >= TEMPOS[i].from) {
			name = TEMPOS[i].name;
		}
	}
	return name;
}

// ---------------------------------------------------------------------------
// the drawing
// ---------------------------------------------------------------------------

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, int width, lv_color_t color) {
	lv_draw_line_dsc_t dsc;
	lv_draw_line_dsc_init(&dsc);
	dsc.p1 = (lv_point_precise_t){(lv_value_precise_t)lroundf(x1), (lv_value_precise_t)lroundf(y1)};
	dsc.p2 = (lv_point_precise_t){(lv_value_precise_t)lroundf(x2), (lv_value_precise_t)lroundf(y2)};
	dsc.width = width;
	dsc.color = color;
	lv_draw_line(layer, &dsc);
}

static void block(lv_layer_t *layer, int x, int y, int w, int h, lv_color_t color, lv_opa_t opa) {
	lv_draw_rect_dsc_t dsc;
	lv_draw_rect_dsc_init(&dsc);
	dsc.bg_color = color;
	dsc.bg_opa = opa;
	lv_area_t area = {x, y, x + w - 1, y + h - 1};
	lv_draw_rect(layer, &dsc, &area);
}

// How far up the arm the weight sits: higher the slower the tempo, as on a real
// metronome.
static float weight_at(void) {
	float slow = (float)(METRONOME_BPM_MAX - metronome_bpm()) / (float)(METRONOME_BPM_MAX - METRONOME_BPM_MIN);
	return SWING_REACH * (0.40f + 0.42f * slow);
}

static void swing_draw_cb(lv_event_t *e) {
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t at;
	lv_obj_get_coords(lv_event_get_current_target(e), &at);
	const theme_palette_t *t = theme();
	int width = lv_area_get_width(&at);
	float px = (float)at.x1 + (float)width / 2.0f, py = (float)(at.y1 + SWING_REACH);

	// Where it turns round, upright, and between.
	for (int i = -4; i <= 4; i++) {
		float rad = (float)i / 4.0f * SWING_DEG * (float)M_PI / 180.0f;
		float in = SWING_REACH - (i % 4 ? 7 : 14);
		line(layer, px + sinf(rad) * SWING_REACH, py - cosf(rad) * SWING_REACH, px + sinf(rad) * in, py - cosf(rad) * in,
			 2, PIVOTHEAD_QUIET);
	}

	float rad = angle * (float)M_PI / 180.0f;
	float dx = sinf(rad), dy = -cosf(rad);
	line(layer, px, py, px + dx * ARM_LENGTH, py + dy * ARM_LENGTH, ARM_WIDTH, t->text_primary);
	float low = weight_at() - WEIGHT / 2.0f, high = low + WEIGHT;
	line(layer, px + dx * low, py + dy * low, px + dx * high, py + dy * high, WEIGHT, t->accent);

	// The bar, a part for each beat. The first is the accented one, if any is.
	int beats = metronome_beats();
	for (int i = 0; i < beats; i++) {
		int x = (width + BEAT_GAP) * i / beats;
		int w = (width + BEAT_GAP) * (i + 1) / beats - BEAT_GAP - x;
		bool lit = i == lit_beat;
		lv_color_t color = !lit ? t->text_secondary : i == 0 && beats > 1 ? t->accent : t->text_primary;
		block(layer, at.x1 + x, at.y1 + SWING_REACH, w, BEAT_HEIGHT, color, lit ? LV_OPA_COVER : LV_OPA_40);
	}
}

static void invalidate_arm(void) {
	lv_area_t at, box = arm_box;
	lv_obj_get_coords(swing, &at);
	lv_area_move(&box, at.x1, at.y1);
	lv_obj_invalidate_area(swing, &box);
}

// Draws the arm at `to`, or the weight where the tempo has put it: only what it
// covered and what it covers now, the slow core having to do it at every frame.
static void move_arm(float to) {
	invalidate_arm();
	angle = to;
	float rad = angle * (float)M_PI / 180.0f;
	float dx = sinf(rad), dy = -cosf(rad);
	float px = (float)lv_obj_get_width(swing) / 2.0f;
	float half = WEIGHT / 2.0f * (fabsf(dx) - dy) + 2.0f; // of the leaning weight, across and up
	float wx = dx * weight_at(), wy = dy * weight_at();
	float tx = dx * ARM_LENGTH, ty = dy * ARM_LENGTH;
	arm_box.x1 = (int32_t)floorf(px + LV_MIN3(-(float)ARM_WIDTH, tx - ARM_WIDTH, wx - half));
	arm_box.x2 = (int32_t)ceilf(px + LV_MAX3((float)ARM_WIDTH, tx + ARM_WIDTH, wx + half));
	arm_box.y1 = (int32_t)floorf(SWING_REACH + LV_MIN(ty - ARM_WIDTH, wy - half));
	arm_box.y2 = SWING_REACH + ARM_WIDTH;
	invalidate_arm();
}

static void light_beat(int beat) {
	lit_beat = beat;
	lv_area_t at;
	lv_obj_get_coords(swing, &at);
	at.y1 += SWING_REACH;
	lv_obj_invalidate_area(swing, &at);
}

static void dial_draw_cb(lv_event_t *e) {
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t at;
	lv_obj_get_coords(lv_event_get_current_target(e), &at);
	const theme_palette_t *t = theme();
	int middle = lv_area_get_width(&at) / 2;
	int bpm = metronome_bpm();
	int reach = middle / DIAL_STEP + 3; // and the numbers that are half off the screen
	int top = at.y1 + 10;

	lv_draw_label_dsc_t text;
	lv_draw_label_dsc_init(&text);
	text.color = t->text_secondary;
	text.font = fonts_metro(false);
	text.align = LV_TEXT_ALIGN_CENTER;
	text.text_local = true;
	for (int i = LV_MAX(bpm - reach, METRONOME_BPM_MIN); i <= LV_MIN(bpm + reach, METRONOME_BPM_MAX); i++) {
		int x = at.x1 + middle + (i - bpm) * DIAL_STEP;
		bool ten = i % 10 == 0;
		block(layer, x - 1, top, 2, ten ? 28 : i % 5 == 0 ? 18 : 12, ten ? t->text_primary : PIVOTHEAD_QUIET, LV_OPA_COVER);
		if (ten) {
			char number[12];
			snprintf(number, sizeof(number), "%d", i);
			text.text = number;
			lv_area_t area = {x - 30, top + 34, x + 29, at.y2};
			lv_draw_label(layer, &text, &area);
		}
	}
	block(layer, at.x1 + middle - 2, at.y1, 4, DIAL_NEEDLE, t->accent, LV_OPA_COVER);
}

// ---------------------------------------------------------------------------
// the controls
// ---------------------------------------------------------------------------

static void stand_on_line(lv_obj_t *label, int x) {
	const lv_font_t *font = lv_obj_get_style_text_font(label, 0);
	lv_obj_set_pos(label, x, TEMPO_BASELINE - (lv_font_get_line_height(font) - font->base_line));
}

static void show_tempo(void) {
	int bpm = metronome_bpm();
	lv_label_set_text_fmt(bpm_label, "%d", bpm);
	lv_obj_update_layout(bpm_label);
	int x = lv_obj_get_x(bpm_label) + lv_obj_get_width(bpm_label) + 8;
	metrolist_name(tempo_label, tempo_name(bpm), STEP_LEFT - 8 - x, 1);
	stand_on_line(tempo_label, x);
	lv_obj_invalidate(dial);
	move_arm(angle);
}

static void show_running(bool running) {
	shown_running = running;
	lv_image_set_src(play_glyph, running ? &icon_pause_large : &icon_play_large);
	// While it clicks the screen stays on: the beat is something to watch.
	power_hold_screen_for_view(running);
}

static void set_bpm(int bpm) {
	bpm = LV_CLAMP(METRONOME_BPM_MIN, bpm, METRONOME_BPM_MAX);
	if (bpm == metronome_bpm()) {
		return;
	}
	metronome_set_bpm(bpm);
	config_dirty = true;
	show_tempo();
}

static void stop(void) {
	metronome_stop();
	light_beat(-1);
	show_running(false);
}

// Anything sounding: a track, a station, a phone playing to the player over
// Bluetooth or AirPlay. The metronome never plays over it.
static bool something_playing(void) {
	if (audio_get_status() == AUDIO_STATUS_PLAYING || radio_is_playing() || radio_is_connecting() ||
		btreceiver_is_streaming()) {
		return true;
	}
	airplay_state_t airplay;
	if (airplay_running()) {
		airplay_get_state(&airplay);
		return airplay.playing;
	}
	return false;
}

static void play_cb(lv_event_t *e) {
	(void)e;
	if (metronome_running()) {
		stop();
		return;
	}
	if (something_playing()) {
		gui_notify_popup("metronome_stop_playback_first");
		return;
	}
	if (metronome_start()) {
		show_running(true);
	}
}

static void step_cb(lv_event_t *e) {
	set_bpm(metronome_bpm() + (int)(intptr_t)lv_event_get_user_data(e));
}

// The scale goes with the finger, a mark at a time. A tap moves nothing.
static void dial_cb(lv_event_t *e) {
	static int from_x, from_bpm;
	lv_point_t at;
	lv_indev_get_point(lv_indev_active(), &at);
	if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
		from_x = at.x;
		from_bpm = metronome_bpm();
		return;
	}
	int bpm = from_bpm + (from_x - at.x) / DIAL_STEP;
	set_bpm(bpm);
	if (bpm != metronome_bpm()) {
		// Past an end: a finger that turns round moves it from there at once.
		from_x = at.x;
		from_bpm = metronome_bpm();
	}
}

static void tap_cb(lv_event_t *e) {
	(void)e;
	uint32_t now = lv_tick_get();
	if (tap_count > 0 && lv_tick_diff(now, taps[tap_count - 1]) > TAP_RESET_MS) {
		tap_count = 0;
	}
	if (tap_count == TAP_KEEP) {
		for (int i = 1; i < TAP_KEEP; i++) {
			taps[i - 1] = taps[i];
		}
		tap_count--;
	}
	taps[tap_count++] = now;
	if (tap_count >= 2) {
		uint32_t span = lv_tick_diff(taps[tap_count - 1], taps[0]);
		if (span > 0) {
			set_bpm((int)lroundf(60000.0f * (float)(tap_count - 1) / (float)span));
		}
	}
}

static void beats_chosen(void *user) {
	int beats = (int)(intptr_t)user;
	if (beats != metronome_beats()) {
		metronome_set_beats(beats);
		config_dirty = true;
	}
	lv_label_set_text(beats_label, BEAT_NAMES[metronome_beats()]);
	light_beat(-1);
}

static void beats_cb(lv_event_t *e) {
	popover_item_t items[METRONOME_BEATS_MAX];
	for (int i = 0; i < METRONOME_BEATS_MAX; i++) {
		items[i] = (popover_item_t){BEAT_NAMES[i + 1], beats_chosen, (void *)(intptr_t)(i + 1), i + 1 == metronome_beats()};
	}
	popover_show(lv_event_get_current_target(e), items, METRONOME_BEATS_MAX);
}

// Moves the arm and the lit beat to where the sound is. Stopped, the arm
// settles back to upright instead of stopping where it was.
static void frame_cb(lv_timer_t *timer) {
	if (lv_screen_active() != metronomepage_screen) {
		lv_timer_pause(timer); // left while the screen was dark; opening the page starts it again
		return;
	}
	bool running = metronome_running();
	if (running != shown_running && !running) {
		// The output would not open, or something started playing and took
		// it: the metronome stops without a word.
		stop();
	}
	if (running) {
		// Again on every frame: the player lets go of the same hold when its
		// sheet closes over this page.
		power_hold_screen_for_view(true);
	}

	float target = angle;
	int beat = -1;
	uint32_t count = 0;
	float phase = 0.0f;
	if (running && metronome_position(&beat, &count, &phase)) {
		// Through the middle on every beat, out to one side and back between
		// them, the other side each time: the way a real one moves.
		target = SWING_DEG * sinf((float)M_PI * phase) * ((count & 1) ? -1.0f : 1.0f);
	} else if (!running) {
		target = fabsf(angle) < 0.3f ? 0.0f : angle * 0.7f;
	}
	if (target != angle) {
		move_arm(target);
	}
	if (metronome_beats() == 1 && phase >= 0.5f) {
		beat = -1; // the only one there is has to go out to be seen again
	}
	if (beat != lit_beat) {
		light_beat(beat);
	}
}

// A ring with a picture in it, white on the black page.
static lv_obj_t *ring(int x, int y, int size, int width, const lv_image_dsc_t *glyph, lv_obj_t **glyph_out) {
	lv_obj_t *btn = lv_btn_create(metronomepage_screen);
	lv_obj_remove_style_all(btn);
	lv_obj_set_pos(btn, x, y);
	lv_obj_set_size(btn, size, size);
	lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(btn, width, 0);
	lv_obj_set_style_border_color(btn, lv_color_white(), 0);
	lv_obj_t *icon = lv_image_create(btn);
	lv_image_set_src(icon, glyph);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
	if (glyph_out) {
		*glyph_out = icon;
	}
	return btn;
}

// A word either side of the play button, in the accent while a finger is on it:
// the whole corner is the button.
static lv_obj_t *corner_word(gui_config_t *cfg, bool right, lv_obj_t **label_out) {
	int width = ((int)cfg->screen_width - PLAY_BTN) / 2 - 12;
	lv_obj_t *btn = lv_btn_create(metronomepage_screen);
	lv_obj_remove_style_all(btn);
	lv_obj_set_pos(btn, right ? (int)cfg->screen_width - width : 0, FOOT_TOP);
	lv_obj_set_size(btn, width, (int)cfg->screen_height - FOOT_TOP);
	lv_obj_add_style(btn, &theme_style_text, 0);
	lv_obj_add_style(btn, &theme_style_accent_text, LV_STATE_PRESSED);
	lv_obj_t *label = lv_label_create(btn);
	lv_obj_align(label, right ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, right ? -SETTINGSROW_LEFT : SETTINGSROW_LEFT, 0);
	*label_out = label;
	return btn;
}

// Level with the play button, in the largest size that leaves it alone.
static void fit_corner_word(lv_obj_t *label) {
	const lv_font_t *const sizes[] = {fonts_metro_name(false), fonts_metro_row(), fonts_metro_line()};
	lv_obj_update_layout(label);
	int room = lv_obj_get_width(lv_obj_get_parent(label)) - SETTINGSROW_LEFT;
	const lv_font_t *font = NULL;
	for (int i = 0; i < 3; i++) {
		lv_point_t size;
		font = sizes[i];
		lv_text_get_size(&size, lv_label_get_text(label), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (size.x <= room) {
			break;
		}
	}
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_y(label, (PLAY_BTN - lv_font_get_line_height(font)) / 2);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "metronome"); // in the language of now
	settingsrow_set_name(tap_label, "metronome_tap");
	fit_corner_word(tap_label);
	lv_label_set_text(beats_label, BEAT_NAMES[metronome_beats()]);
	fit_corner_word(beats_label);
	tap_count = 0;
	angle = 0.0f;
	light_beat(-1);
	show_tempo();
	show_running(metronome_running());
	lv_timer_resume(frame_timer);
}

// Leaving stops it: the output goes back to the music.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(frame_timer);
	stop();
	if (config_dirty) {
		config_dirty = false;
		config_set_int("metronome", "bpm", metronome_bpm());
		config_set_int("metronome", "beats", metronome_beats());
		config_save();
	}
}

bool metronomepage_key(gui_key_t key) {
	if (!metronome_running()) {
		return false;
	}
	if (key == GUI_KEY_PLAY_PAUSE) {
		stop();
	}
	return true;
}

void metronomepage_init(gui_config_t *cfg) {
	metronome_set_bpm((int)config_get_int("metronome", "bpm", DEFAULT_BPM));
	metronome_set_beats((int)config_get_int("metronome", "beats", DEFAULT_BEATS));

	lv_obj_add_style(metronomepage_screen, &theme_style_screen, 0);
	lv_obj_set_scrollable(metronomepage_screen, false);
	pivothead_build(&head, metronomepage_screen, cfg, "metronome", cfg->screen_width - cfg->padding);
	pivothead_set_heading(&head, "metronome");
	lv_obj_set_clickable(head.strip, false); // no words on it: a swipe back may start there

	swing = lv_obj_create(metronomepage_screen);
	lv_obj_remove_style_all(swing);
	lv_obj_set_pos(swing, SETTINGSROW_LEFT, SWING_TOP);
	lv_obj_set_size(swing, (int32_t)cfg->screen_width - 2 * SETTINGSROW_LEFT, SWING_REACH + BEAT_HEIGHT);
	lv_obj_set_clickable(swing, false);
	lv_obj_add_event_cb(swing, swing_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

	bpm_label = lv_label_create(metronomepage_screen);
	lv_obj_add_style(bpm_label, &theme_style_text, 0);
	lv_obj_set_style_text_font(bpm_label, fonts_metro_clock(), 0);
	stand_on_line(bpm_label, 22);
	tempo_label = lv_label_create(metronomepage_screen);
	lv_obj_add_style(tempo_label, &theme_style_text, 0);

	for (int i = 0; i < 2; i++) {
		lv_obj_t *btn = ring(STEP_LEFT + i * (STEP_BTN + 8), STEP_TOP, STEP_BTN, 4, i ? &icon_plus : &icon_minus, NULL);
		void *step = (void *)(intptr_t)(i ? 1 : -1);
		lv_obj_add_event_cb(btn, step_cb, LV_EVENT_SHORT_CLICKED, step);
		lv_obj_add_event_cb(btn, step_cb, LV_EVENT_LONG_PRESSED, step);
		lv_obj_add_event_cb(btn, step_cb, LV_EVENT_LONG_PRESSED_REPEAT, step);
	}

	// It keeps its presses to itself: a drag on it is no swipe back.
	dial = lv_obj_create(metronomepage_screen);
	lv_obj_remove_style_all(dial);
	lv_obj_set_pos(dial, 0, DIAL_TOP);
	lv_obj_set_size(dial, cfg->screen_width, DIAL_HEIGHT);
	lv_obj_set_ext_click_area(dial, DIAL_TOUCH);
	lv_obj_set_scrollable(dial, false);
	lv_obj_add_event_cb(dial, dial_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
	lv_obj_add_event_cb(dial, dial_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(dial, dial_cb, LV_EVENT_PRESSING, NULL);

	// On the press, not the release: a tap is timed by when the finger lands.
	lv_obj_add_event_cb(corner_word(cfg, false, &tap_label), tap_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_t *play = ring(((int)cfg->screen_width - PLAY_BTN) / 2, FOOT_TOP, PLAY_BTN, 8, &icon_play_large, &play_glyph);
	lv_obj_add_event_cb(play, play_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(corner_word(cfg, true, &beats_label), beats_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_add_event_cb(metronomepage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(metronomepage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);

	frame_timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
	lv_timer_pause(frame_timer);
	power_pause_in_standby(frame_timer); // the clicks have a thread of their own
}
