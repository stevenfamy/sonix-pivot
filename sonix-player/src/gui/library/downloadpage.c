#include "downloadpage.h"

#include <stdio.h>
#include <string.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/confirm.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/library/fetchall.h"
#include "src/system/net/wifi.h"

lv_obj_t *downloadpage_screen;

#define TICK_MS 500
#define ROW_GAP 14
#define BUTTON_MARGIN 20

static const char *const WORD_TAGS[FETCHALL_KINDS] = {"downloads_lyrics", "downloads_photos", "downloads_covers"};
static const char *const UNIT_TAGS[FETCHALL_KINDS] = {"downloads_songs", "downloads_artists", "downloads_albums"};
static const char *const NOTE_TAGS[FETCHALL_KINDS] = {"downloads_lyrics_note", "downloads_photos_note", "downloads_covers_note"};

static fetchall_kind_t lit = FETCHALL_LYRICS;
static pivothead_t head;
static lv_obj_t *body, *number, *caption, *bar, *note, *button;
static struct {
	lv_obj_t *box, *name, *line;
} rows[FETCHALL_RECENT];
static lv_timer_t *timer;
static bool card_away; // seen gone since the last count
static int row_width;

static bool can_stop(const fetchall_status_t *s) { return s->state != FETCHALL_IDLE; }

static const char *result_tag(fetchall_kind_t kind, fetchall_result_t result) {
	switch (result) {
	case FETCHALL_LOOKING:
		return "downloads_looking";
	case FETCHALL_SAVED:
		return kind == FETCHALL_LYRICS ? "lyrics_synced" : kind == FETCHALL_PHOTOS ? "downloads_photo_saved" : "downloads_cover_saved";
	case FETCHALL_SAVED_PLAIN:
		return "lyrics_plain";
	case FETCHALL_IN_FILE:
		return "downloads_in_file";
	case FETCHALL_INSTRUMENTAL:
		return "downloads_instrumental";
	case FETCHALL_NOT_FOUND:
		return "downloads_not_found";
	default:
		return "downloads_missed";
	}
}

// How the last run came to its end, "" when there was none.
static void end_text(const fetchall_status_t *s, char *out, size_t size) {
	switch (s->end) {
	case FETCHALL_DONE:
	case FETCHALL_STOPPED:
		snprintf(out, size, tr("downloads_saved"), s->saved);
		return;
	case FETCHALL_NO_WIFI:
		snprintf(out, size, "%s", tr("downloads_no_wifi"));
		return;
	case FETCHALL_NO_ANSWER:
		snprintf(out, size, "%s", tr("downloads_no_answer"));
		return;
	case FETCHALL_NO_CARD:
		snprintf(out, size, "%s", tr("downloads_no_card"));
		return;
	case FETCHALL_BATTERY:
		snprintf(out, size, "%s", tr("downloads_battery"));
		return;
	default:
		out[0] = '\0';
	}
}

// What the lit one waits for, which is the one under way.
static const char *queued_tag(void) {
	static const char *const tags[FETCHALL_KINDS] = {"downloads_queued", "downloads_queued_photos", "downloads_queued_covers"};
	int first = -1;
	for (int i = 0; i < FETCHALL_KINDS; i++) {
		fetchall_status_t other;
		fetchall_status((fetchall_kind_t)i, &other);
		if (i != (int)lit && (other.state == FETCHALL_RUNNING || other.state == FETCHALL_WAITING)) {
			return tags[i];
		}
		first = first < 0 && i != (int)lit && other.state == FETCHALL_QUEUED ? i : first;
	}
	return first < 0 ? NULL : tags[first];
}

static void state_text(const fetchall_status_t *s, char *out, size_t size) {
	switch (s->state) {
	case FETCHALL_QUEUED:
		snprintf(out, size, "%s", queued_tag() ? tr(queued_tag()) : ""); // "" between two of them
		return;
	case FETCHALL_WAITING:
		snprintf(out, size, "%s", tr("downloads_waiting"));
		return;
	case FETCHALL_RUNNING:
		out[0] = '\0';
		if (s->minutes_left >= 0) {
			snprintf(out, size, tr("downloads_minutes"), s->minutes_left);
		}
		return;
	default:
		end_text(s, out, size);
	}
}

// Only what is new, or the page is drawn again twice a second.
static void set_text(lv_obj_t *label, const char *text) {
	if (strcmp(lv_label_get_text(label), text) != 0) {
		lv_label_set_text(label, text);
	}
}

static void paint(bool again) {
	static fetchall_item_t shown[FETCHALL_RECENT];
	static bool was_stop, was_enabled;
	fetchall_status_t s;
	fetchall_status(lit, &s);
	bool card = gui_card_available();
	bool counted = card && s.missing >= 0;

	char text[320], detail[200];
	snprintf(text, sizeof(text), counted ? "%d" : "\xE2\x80\xA6", s.missing);
	set_text(number, text);
	state_text(&s, detail, sizeof(detail));
	if (!card) {
		snprintf(text, sizeof(text), "%s", tr("sd_card_missing"));
	} else {
		snprintf(text, sizeof(text), "%s%s%s", tr(UNIT_TAGS[lit]), detail[0] ? " \xC2\xB7 " : "", detail);
		lv_point_t size;
		lv_text_get_size(&size, text, fonts_metro_line(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
		if (detail[0] && size.x > row_width) { // on one line, or the list below moves
			snprintf(text, sizeof(text), "%s", detail);
		}
	}
	set_text(caption, text);
	lv_obj_set_hidden(bar, !s.todo);
	if (s.todo && lv_bar_get_value(bar) != s.done * 1000 / s.todo) {
		lv_bar_set_value(bar, s.done * 1000 / s.todo, LV_ANIM_OFF);
	}

	lv_obj_set_hidden(note, s.recent_count > 0);
	for (int i = 0; i < FETCHALL_RECENT; i++) {
		lv_obj_set_hidden(rows[i].box, i >= s.recent_count);
		if (i >= s.recent_count || (!again && s.recent[i].result == shown[i].result && strcmp(s.recent[i].name, shown[i].name) == 0)) {
			continue;
		}
		shown[i] = s.recent[i];
		metrolist_name(rows[i].name, s.recent[i].name, row_width, 1);
		lv_label_set_text(rows[i].line, tr(result_tag(lit, s.recent[i].result)));
		bool saved = s.recent[i].result == FETCHALL_SAVED || s.recent[i].result == FETCHALL_SAVED_PLAIN;
		lv_obj_remove_style(rows[i].line, &theme_style_accent_text, 0);
		lv_obj_remove_style(rows[i].line, &theme_style_text_dim, 0);
		lv_obj_add_style(rows[i].line, saved ? &theme_style_accent_text : &theme_style_text_dim, 0);
	}

	bool stop = can_stop(&s), enabled = card && (stop || s.missing > 0);
	if (again || stop != was_stop) {
		settingsrow_set_name(lv_obj_get_child(button, 0), stop ? "downloads_stop" : "podcast_download");
		dialog_block_accent(button, !stop);
	}
	if (again || enabled != was_enabled) {
		lv_obj_set_clickable(button, enabled);
		lv_obj_set_style_opa(button, enabled ? LV_OPA_COVER : LV_OPA_40, 0);
	}
	was_stop = stop, was_enabled = enabled;
}

static void tick_cb(lv_timer_t *t) {
	if (lv_screen_active() != downloadpage_screen) {
		lv_timer_pause(t); // the end of standby starts it wherever the user is
		return;
	}
	if (gui_card_available()) {
		if (card_away) {
			card_away = false;
			fetchall_count();
		}
	} else {
		card_away = true;
	}
	if (!player_sheet_is_open()) {
		paint(false);
	}
}

static void show_word(int word, bool slide) {
	lit = (fetchall_kind_t)word;
	pivothead_light(&head, WORD_TAGS, word, slide);
	lv_label_set_text(note, tr(NOTE_TAGS[lit]));
	paint(true);
}

static bool turn(int step, bool now) {
	int to = (int)lit + step;
	bool there = to >= 0 && to < FETCHALL_KINDS;
	if (there && now) {
		show_word(to, true);
		pivothead_slide(body, step * lv_obj_get_width(body) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!metrolist_dragged() && word != (int)lit) {
		turn(word - (int)lit, true);
	}
}

static void wifi_on_cb(void *kind) {
	wifi_set_enabled(true);
	fetchall_start((fetchall_kind_t)(intptr_t)kind); // it waits for the network
	paint(true);
}

static void button_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	fetchall_status_t s;
	fetchall_status(lit, &s);
	if (can_stop(&s)) {
		fetchall_stop(lit);
	} else if (!wifi_get_enabled() && wifi_available()) {
		confirm_show("lyrics_enable_wifi", "downloads_wifi_note", "lyrics_enable_wifi", wifi_on_cb, (void *)(intptr_t)lit);
		return;
	} else {
		fetchall_start(lit);
	}
	paint(true);
}

// Said wherever the user is by then, but not over the page that shows it.
static void ended_cb(void *user) {
	fetchall_kind_t kind = (fetchall_kind_t)(intptr_t)user;
	if (lv_screen_active() == downloadpage_screen && !player_sheet_is_open()) {
		paint(false);
		return;
	}
	fetchall_status_t s;
	char how[200], text[260];
	fetchall_status(kind, &s);
	end_text(&s, how, sizeof(how));
	snprintf(text, sizeof(text), "%s: %s", tr(WORD_TAGS[kind]), how);
	(s.end == FETCHALL_DONE ? toast_success : toast_error)(text);
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "downloads"); // in the language of now
	fetchall_count();
	show_word((int)lit, false);
	lv_timer_resume(timer);
}

static void unload_cb(lv_event_t *e) {
	(void)e;
	lv_timer_pause(timer);
	pivothead_slide(body, 0);
}

static lv_obj_t *line_label(lv_obj_t *parent, const lv_font_t *font) {
	lv_obj_t *label = lv_label_create(parent);
	lv_obj_set_width(label, lv_pct(100));
	lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
	lv_obj_add_style(label, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(label, font, 0);
	lv_label_set_text(label, "");
	return label;
}

void downloadpage_init(gui_config_t *cfg) {
	int top = settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT;
	row_width = cfg->screen_width - 2 * SETTINGSROW_LEFT;
	downloadpage_screen = lv_obj_create(NULL);
	lv_obj_set_scrollable(downloadpage_screen, false); // or a page swiped right takes its heading along
	body = settingsrow_body(downloadpage_screen, cfg, top);
	pivothead_build(&head, downloadpage_screen, cfg, "downloads", cfg->screen_width);
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < FETCHALL_KINDS; i++) {
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)i);
	}

	button = dialog_button(downloadpage_screen, "podcast_download", true, button_cb, NULL);
	lv_obj_set_width(button, row_width);
	lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -BUTTON_MARGIN);
	lv_obj_update_layout(button);
	lv_obj_set_height(body, cfg->screen_height - top - lv_obj_get_height(button) - 2 * BUTTON_MARGIN);
	lv_obj_set_style_pad_ver(body, 0, 0);
	lv_obj_set_style_pad_row(body, 0, 0);
	player_sheet_attach_drag(body, true);
	pivothead_swipe(body, turn);

	number = line_label(body, fonts_metro(true));
	lv_obj_remove_style(number, &theme_style_text_dim, 0);
	lv_obj_add_style(number, &theme_style_text, 0);
	caption = line_label(body, fonts_metro_line());
	bar = lv_bar_create(body);
	dialog_bar(bar);
	lv_obj_set_style_margin_top(bar, 12, 0);
	lv_obj_set_clickable(bar, false);
	lv_bar_set_range(bar, 0, 1000);
	note = line_label(body, fonts_metro_line());
	lv_obj_set_style_margin_top(note, 24, 0);
	for (int i = 0; i < FETCHALL_RECENT; i++) {
		lv_obj_t *box = rows[i].box = lv_obj_create(body);
		lv_obj_remove_style_all(box);
		lv_obj_set_size(box, lv_pct(100), LV_SIZE_CONTENT);
		lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
		lv_obj_set_style_margin_top(box, ROW_GAP, 0);
		lv_obj_set_scrollable(box, false);
		lv_obj_set_clickable(box, false);
		metrolist_row_text(box, &rows[i].name, &rows[i].line);
		lv_obj_add_style(rows[i].name, &theme_style_text, 0);
	}

	timer = lv_timer_create(tick_cb, TICK_MS, NULL);
	lv_timer_pause(timer);
	power_pause_in_standby(timer);
	fetchall_set_ended(ended_cb);
	lv_obj_add_event_cb(downloadpage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(downloadpage_screen, unload_cb, LV_EVENT_SCREEN_UNLOAD_START, NULL);
}
