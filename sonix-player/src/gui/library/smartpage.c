#include "smartpage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pthread.h>
#include <unistd.h>

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/azindex.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/keyboard.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/popover.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/lang.h"
#include "src/system/core/utils.h"

lv_obj_t *smartpage_screen;
lv_obj_t *smartpick_screen;

#define LINES (LIBRARY_SMART_SETS + LIBRARY_SMART_PICKS)
#define OPTIONS_MAX 7
#define TEXT_MAX 160
#define MARGIN 20

// One line of the sentence each. The part between the asterisks is the one that
// changes, in the accent colour; the names go where its %s is.
static const char *const SET_TAGS[LIBRARY_SMART_SETS] = {"smart_in", "smart_by", "smart_from", "smart_folder"};
static const char *const ANY_TAGS[LIBRARY_SMART_SETS] = {"smart_in_any", "smart_by_any", "smart_from_any",
															"smart_folder_any"};
static const char *const TITLE_TAGS[] = {"music_genres", "artists", "music_year"};
static const char *const PICK_TAGS[LIBRARY_SMART_PICKS][OPTIONS_MAX + 1] = {
	[LIBRARY_SMART_FAVOURITE] = {"smart_fav_any", "smart_fav_only", "smart_fav_not"},
	[LIBRARY_SMART_QUALITY] = {"smart_quality_any", "smart_quality_hires", "smart_quality_lossless",
							   "smart_quality_lossy"},
	[LIBRARY_SMART_PLAYED] = {"smart_played_any", "smart_played_never", "smart_played_often", "smart_played_week",
							  "smart_played_month", "smart_played_half"},
	[LIBRARY_SMART_ADDED] = {"smart_added_any", "smart_added_week", "smart_added_month", "smart_added_quarter",
							 "smart_added_year"},
	[LIBRARY_SMART_ORDER] = {"smart_by_title", "smart_by_album", "smart_newest", "smart_most_played",
							 "smart_least_played", "smart_longest_ago", "smart_random"},
	[LIBRARY_SMART_LIMIT] = {"smart_limit_any", "smart_limit", "smart_limit", "smart_limit", "smart_limit",
							 "smart_limit"},
};

static gui_config_t *config;
static library_smart_t rules;
static lv_obj_t *title, *body, *number, *caption;
static struct {
	lv_obj_t *text;
	lv_span_t *parts[3];
} lines[LINES];

const char *smartpage_name(const library_smart_t *list) {
	return list->name[0] == LIBRARY_SMART_GIVEN ? tr(list->name + 1) : list->name;
}

// ---------------------------------------------------------------------------
// The names of a set
// ---------------------------------------------------------------------------

// Where `name` is in the set, or NULL.
static char *set_find(char *set, const char *name) {
	size_t length = strlen(name);
	for (char *at = set; *at;) {
		size_t here = strcspn(at, (char[]){LIBRARY_SMART_SEP, 0});
		if (here == length && !strncmp(at, name, length)) {
			return at;
		}
		at += here + (at[here] ? 1 : 0);
	}
	return NULL;
}

static void set_toggle(char *set, size_t size, const char *name) {
	char *at = set_find(set, name);
	size_t length = strlen(name), used = strlen(set);
	if (at) {
		char *next = at + length + (at[length] ? 1 : 0);
		memmove(at, next, strlen(next) + 1);
		used = strlen(set);
		if (used && set[used - 1] == LIBRARY_SMART_SEP) {
			set[used - 1] = '\0'; // it was the last one
		}
	} else if (used + length + 2 <= size) {
		snprintf(set + used, size - used, "%s%s", used ? (char[]){LIBRARY_SMART_SEP, 0} : "", name);
	} else {
		gui_notify_popup("smart_full");
	}
}

// A decade is kept as its first year.
static const char *shown_name(int set, const char *name, char *out, size_t size) {
	if (set != LIBRARY_SMART_DECADE) {
		return name;
	}
	snprintf(out, size, tr("smart_decade"), atoi(name));
	return out;
}

#define NAMES_SHOWN 3

// "jazz or soul", and how many more there are after the third.
static void set_text(int set, char *out, size_t size) {
	char copy[sizeof(rules.sets[0])];
	snprintf(copy, sizeof(copy), "%s", rules.sets[set]);
	out[0] = '\0';
	int count = 0;
	char *rest = NULL;
	for (char *name = strtok_r(copy, (char[]){LIBRARY_SMART_SEP, 0}, &rest); name;
		 name = strtok_r(NULL, (char[]){LIBRARY_SMART_SEP, 0}, &rest)) {
		if (count++ < NAMES_SHOWN) {
			char decade[48];
			size_t used = strlen(out);
			snprintf(out + used, size - used, "%s%s%s", used ? " " : "", used ? tr("smart_or") : "", used ? " " : "");
			used = strlen(out);
			snprintf(out + used, size - used, "%s", shown_name(set, name, decade, sizeof(decade)));
		}
	}
	if (count > NAMES_SHOWN) {
		size_t used = strlen(out);
		snprintf(out + used, size - used, " +%d", count - NAMES_SHOWN);
	}
}

// ---------------------------------------------------------------------------
// The sentence
// ---------------------------------------------------------------------------

typedef struct {
	char before[TEXT_MAX], change[4 * TEXT_MAX], after[TEXT_MAX];
} line_t;

// A tag's text in its three parts, with `names` or `value` where it has a place
// for one.
static void line_read(const char *tag, const char *names, int value, line_t *out) {
	char text[TEXT_MAX];
	snprintf(text, sizeof(text), "%s", tr(tag));
	char *from = strchr(text, '*'), *to = from ? strchr(from + 1, '*') : NULL;
	memset(out, 0, sizeof(*out));
	if (!to) {
		snprintf(out->change, sizeof(out->change), "%s", text);
		return;
	}
	*from = *to = '\0';
	snprintf(out->before, sizeof(out->before), "%s", text);
	snprintf(out->after, sizeof(out->after), "%s", to + 1);
	const char *change = from + 1, *place = strchr(change, '%');
	if (!place) {
		snprintf(out->change, sizeof(out->change), "%s", change);
	} else if (names) {
		snprintf(out->change, sizeof(out->change), "%.*s%s%s", (int)(place - change), change, names, place + 2);
	} else {
		snprintf(out->change, sizeof(out->change), "%.*s%d%s", (int)(place - change), change, value, place + 2);
	}
}

static void option_read(int pick, int option, line_t *out) {
	line_read(PICK_TAGS[pick][option], NULL, pick == LIBRARY_SMART_LIMIT ? library_smart_limits[option] : 0, out);
}

static int option_count(int pick) {
	int count = 0;
	while (PICK_TAGS[pick][count]) {
		count++;
	}
	return count;
}

static void paint_line(int line) {
	line_t text;
	int pick = line - LIBRARY_SMART_SETS;
	if (pick >= 0) {
		option_read(pick, rules.picks[pick], &text);
	} else if (rules.sets[line][0]) {
		char names[3 * TEXT_MAX];
		set_text(line, names, sizeof(names));
		line_read(SET_TAGS[line], names, 0, &text);
	} else {
		line_read(ANY_TAGS[line], NULL, 0, &text);
	}
	const char *const parts[] = {text.before, text.change, text.after};
	for (int i = 0; i < 3; i++) {
		lv_span_set_text(lines[line].parts[i], parts[i]);
		lv_style_set_text_color(lv_span_get_style(lines[line].parts[i]),
								i == 1 ? theme()->accent : theme()->text_primary);
	}
	lv_spangroup_refresh(lines[line].text);
}

// Counting goes over the whole library, on a thread of its own: one at a time,
// and again when the rules changed meanwhile.
typedef struct {
	library_smart_t rules;
	int count;
} count_job_t;

static bool counting, count_again;

static void paint_count(void);

static void counted_cb(void *user) {
	count_job_t *job = user;
	counting = false;
	if (count_again) {
		paint_count();
	} else {
		lv_label_set_text_fmt(number, "%d", job->count);
		lv_label_set_text(caption, tr(job->count == 1 ? "smart_match_one" : "smart_match"));
	}
	free(job);
}

static void *count_worker(void *user) {
	count_job_t *job = user;
	thread_be_low_priority("smart count");
	job->count = library_smart_count(&job->rules);
	while (!gui_post(counted_cb, job)) {
		usleep(50 * 1000);
	}
	return NULL;
}

static void paint_count(void) {
	count_again = counting;
	if (counting) {
		return;
	}
	count_job_t *job = calloc(1, sizeof(*job));
	pthread_t thread;
	if (!job) {
		return;
	}
	job->rules = rules;
	if (pthread_create(&thread, NULL, count_worker, job) != 0) {
		free(job);
		return;
	}
	pthread_detach(thread);
	counting = true;
}

static int asked; // the rule the menu is open for

static void option_chosen(void *user) {
	rules.picks[asked] = (int)(intptr_t)user;
	paint_line(LIBRARY_SMART_SETS + asked);
	paint_count();
}

static void pick_open(int set);

// Over the page, for the one rule that is typed.
static lv_obj_t *type_layer, *type_field;
static keyboard_t *type_keyboard;

static void type_show(bool shown) {
	lv_obj_set_hidden(type_layer, !shown);
	back_btn_hide_on_screen(smartpage_screen, shown); // it has a close button
}

static void type_open(void) {
	lv_textarea_set_text(type_field, rules.sets[LIBRARY_SMART_FOLDER]);
	keyboard_reset(type_keyboard);
	// Nothing taps the field, and the caret only blinks in one with the focus.
	lv_obj_add_state(type_field, LV_STATE_FOCUSED);
	lv_obj_send_event(type_field, LV_EVENT_FOCUSED, NULL);
	type_show(true);
}

static void type_cancel_cb(lv_event_t *e) {
	(void)e;
	type_show(false);
}

// Nothing typed is any folder.
static void type_accept_cb(lv_event_t *e) {
	(void)e;
	char *word = rules.sets[LIBRARY_SMART_FOLDER];
	const char *typed = lv_textarea_get_text(type_field);
	snprintf(word, sizeof(rules.sets[0]), "%s", typed + strspn(typed, " "));
	for (size_t length = strlen(word); length && word[length - 1] == ' ';) {
		word[--length] = '\0';
	}
	type_show(false);
	paint_line(LIBRARY_SMART_FOLDER);
	paint_count();
}

static void line_clicked_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	int line = (int)(intptr_t)lv_event_get_user_data(e);
	if (line == LIBRARY_SMART_FOLDER) {
		type_open();
		return;
	}
	if (line < LIBRARY_SMART_SETS) {
		pick_open(line);
		return;
	}
	asked = line - LIBRARY_SMART_SETS;
	static char labels[OPTIONS_MAX][3 * TEXT_MAX];
	popover_item_t items[OPTIONS_MAX];
	int count = option_count(asked);
	for (int i = 0; i < count; i++) {
		line_t text;
		option_read(asked, i, &text);
		snprintf(labels[i], sizeof(labels[i]), "%s%.*s%s", text.before, TEXT_MAX - 1, text.change, text.after);
		items[i] = (popover_item_t){labels[i], option_chosen, (void *)(intptr_t)i, i == rules.picks[asked]};
	}
	popover_show(lv_event_get_current_target(e), items, count);
}

static void save_cb(lv_event_t *e) {
	(void)e;
	if (metrolist_dragged()) {
		return;
	}
	if (library_smart_save(&rules)) {
		back_btn_cb(NULL);
	} else {
		gui_notify_popup("playlist_cannot_create_the_playlist");
	}
}

void smartpage_open(const library_smart_t *list) {
	rules = *list;
	for (int i = 0; i < LIBRARY_SMART_PICKS; i++) {
		if (rules.picks[i] < 0 || rules.picks[i] >= option_count(i)) {
			rules.picks[i] = 0;
		}
	}
	for (int i = 0; i < LINES; i++) {
		paint_line(i);
	}
	paint_count();
	type_show(false);
	settingsrow_set_name(title, smartpage_name(&rules));
	lv_obj_scroll_to_y(body, 0, LV_ANIM_OFF);
	switch_screen(smartpage_screen);
}

// ---------------------------------------------------------------------------
// Choosing genres, artists or years
//
// Any number of them, and the library may have thousands: a handful of rows go
// round as the list moves, as in the music lists.
// ---------------------------------------------------------------------------

#define PICK_ROW 60
#define PICK_POOL 16
#define DECADES_MAX 24

static lv_obj_t *pick_title, *pick_list, *pick_body, *pick_empty;
static azindex_t *pick_letters;
static int pick_set, pick_count; // the rows, the one for "any" among them
static library_index_t *pick_ix;
static int decades[DECADES_MAX];
static struct {
	lv_obj_t *box, *tick, *name;
	int index;
	char value[256];
} pick_rows[PICK_POOL];

static void pick_paint_tick(int r) {
	bool on = pick_rows[r].index == 0 ? !rules.sets[pick_set][0]
									  : set_find(rules.sets[pick_set], pick_rows[r].value) != NULL;
	lv_obj_set_style_image_recolor(pick_rows[r].tick, theme()->accent, 0);
	lv_obj_set_style_opa(pick_rows[r].tick, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
	lv_obj_set_style_text_color(pick_rows[r].name, on ? theme()->accent : theme()->text_primary, 0);
}

static bool pick_name_cb(const char *name, const char *path, const char *artist, void *user) {
	(void)path;
	(void)artist;
	snprintf(user, sizeof(pick_rows[0].value), "%s", name ? name : "");
	return false;
}

static void pick_bind(int r, int index) {
	pick_rows[r].index = index;
	char *value = pick_rows[r].value;
	value[0] = '\0';
	lv_obj_set_hidden(pick_rows[r].box, index >= pick_count);
	if (index >= pick_count) {
		return;
	}
	char text[sizeof(pick_rows[0].value)];
	const char *shown = value;
	if (index == 0) {
		line_t any;
		line_read(ANY_TAGS[pick_set], NULL, 0, &any);
		snprintf(text, sizeof(text), "%.*s", (int)sizeof(text) - 1, any.change);
		shown = text;
	} else if (pick_set == LIBRARY_SMART_DECADE) {
		snprintf(value, sizeof(pick_rows[r].value), "%d", decades[index - 1]);
		shown = shown_name(pick_set, value, text, sizeof(text));
	} else {
		library_index_window(pick_ix, index - 1, 1, pick_name_cb, value);
	}
	metrolist_name(pick_rows[r].name, shown,
				   (int)config->screen_width - 2 * SETTINGSROW_LEFT - icon_check.header.w - METROLIST_GAP, 1);
	lv_obj_set_y(pick_rows[r].box, index * PICK_ROW);
	pick_paint_tick(r);
}

static void pick_update(void) {
	int first = LV_MAX(lv_obj_get_scroll_y(pick_list), 0) / PICK_ROW;
	for (int i = first; i < first + PICK_POOL; i++) {
		if (pick_rows[i % PICK_POOL].index != i) {
			pick_bind(i % PICK_POOL, i);
		}
	}
}

static void pick_scrolled_cb(lv_event_t *e) {
	(void)e;
	pick_update();
	azindex_flash(pick_letters, (lv_obj_get_scroll_y(pick_list) + PICK_ROW / 2) / PICK_ROW);
}

static void pick_letter_cb(void *user, int bucket) {
	(void)user;
	int first[LIBRARY_INDEX_BUCKETS];
	if (library_index_bucket_rows(pick_ix, first) && first[bucket] >= 0) {
		lv_obj_scroll_to_y(pick_list, (first[bucket] + 1) * PICK_ROW, LV_ANIM_OFF);
	}
	pick_update();
}

static void pick_clicked_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	int r = (int)(intptr_t)lv_event_get_user_data(e);
	char *set = rules.sets[pick_set];
	if (pick_rows[r].index == 0) {
		set[0] = '\0';
	} else if (pick_rows[r].value[0]) {
		set_toggle(set, sizeof(rules.sets[0]), pick_rows[r].value);
	}
	for (int i = 0; i < PICK_POOL; i++) {
		pick_paint_tick(i);
	}
	paint_line(pick_set);
}

static void pick_unloaded_cb(lv_event_t *e) {
	(void)e;
	paint_count();
	library_index_close(pick_ix);
	pick_ix = NULL;
}

// Reads the names there are, and puts the rows where the list is.
static void pick_fill(void) {
	int set = pick_set;
	library_index_close(pick_ix);
	pick_ix = NULL;
	int first[LIBRARY_INDEX_BUCKETS];
	bool letters = false;
	if (set == LIBRARY_SMART_DECADE) {
		pick_count = 1 + library_decades(decades, DECADES_MAX);
	} else {
		pick_ix = library_index_open(set == LIBRARY_SMART_GENRE ? LIBRARY_LIST_GENRES : LIBRARY_LIST_ARTISTS,
									 LIBRARY_FILTER_NONE, NULL, LIBRARY_ORDER_DEFAULT, false);
		pick_count = 1 + library_index_count(pick_ix);
		letters = library_index_bucket_rows(pick_ix, first);
		for (int i = 0; letters && i < LIBRARY_INDEX_BUCKETS; i++) {
			first[i] += first[i] >= 0; // after the row for "any"
		}
	}
	metrolist_set_height(pick_list, pick_body, pick_count * PICK_ROW + MARGIN);
	for (int i = 0; i < PICK_POOL; i++) {
		pick_rows[i].index = -1;
	}
	pick_update();
	azindex_set_rows(pick_letters, letters ? first : NULL, pick_count);
}

static void pick_open(int set) {
	pick_set = set;
	settingsrow_set_name(pick_title, TITLE_TAGS[set]);
	lv_obj_scroll_to_y(pick_list, 0, LV_ANIM_OFF);
	pick_fill();
	switch_screen(smartpick_screen);
}

// Come back to from another page than the rules, or after a scan.
static void pick_loaded_cb(lv_event_t *e) {
	(void)e;
	if (pick_set != LIBRARY_SMART_DECADE && library_index_stale(pick_ix)) {
		pick_fill();
	}
}

// ---------------------------------------------------------------------------

static void pick_init(gui_config_t *cfg) {
	smartpick_screen = lv_obj_create(NULL);
	lv_obj_add_style(smartpick_screen, &theme_style_screen, 0);
	pick_title = settingsrow_title(smartpick_screen, cfg, TITLE_TAGS[0]);
	pick_list = metrolist_create(smartpick_screen, cfg, settingsrow_content_top(cfg), NULL, pick_scrolled_cb,
								 &pick_body, &pick_empty);
	for (int i = 0; i < PICK_POOL; i++) {
		lv_obj_t *box = pick_rows[i].box = metrolist_row(pick_body, PICK_ROW, pick_clicked_cb, (void *)(intptr_t)i);
		lv_obj_t *tick = pick_rows[i].tick = lv_image_create(box);
		lv_image_set_src(tick, &icon_check);
		lv_obj_set_style_image_recolor_opa(tick, LV_OPA_COVER, 0);
		lv_obj_t *name = pick_rows[i].name = lv_label_create(box);
		lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
		lv_obj_set_flex_grow(name, 1);
	}
	pick_letters = azindex_create(pick_list, pick_letter_cb, NULL);
	switcher_attach_back_gesture(smartpick_screen);
	player_sheet_attach_drag(smartpick_screen, true);
	lv_obj_add_event_cb(smartpick_screen, pick_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(smartpick_screen, pick_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}

static void type_init(gui_config_t *cfg) {
	type_layer = lv_obj_create(smartpage_screen);
	lv_obj_remove_style_all(type_layer);
	lv_obj_set_size(type_layer, cfg->screen_width, cfg->screen_height);
	lv_obj_add_style(type_layer, &theme_style_screen, 0);
	lv_obj_set_style_bg_opa(type_layer, LV_OPA_COVER, 0);
	lv_obj_set_clickable(type_layer, true); // the page under it is not to be touched
	lv_obj_set_scrollable(type_layer, false);
	lv_obj_set_x(settingsrow_title(type_layer, cfg, "smart_folder_title"), SETTINGSROW_LEFT);
	metrolist_button(type_layer, cfg, 0, &icon_close, type_cancel_cb);

	type_field = lv_textarea_create(type_layer);
	lv_textarea_set_one_line(type_field, true);
	lv_textarea_set_max_length(type_field, 60);
	lv_textarea_set_placeholder_text(type_field, tr("smart_folder_hint"));
	lv_obj_set_size(type_field, cfg->screen_width - 2 * cfg->padding, 62);
	lv_obj_set_scrollbar_mode(type_field, LV_SCROLLBAR_MODE_OFF);
	lv_obj_align(type_field, LV_ALIGN_TOP_LEFT, cfg->padding, cfg->padding + cfg->top_bar_height + 60);
	lv_obj_add_style(type_field, &theme_style_card, 0);
	lv_obj_set_style_radius(type_field, 0, 0);
	lv_obj_set_style_shadow_width(type_field, 0, 0);
	lv_obj_set_style_pad_all(type_field, 14, 0);
	lv_obj_set_style_text_font(type_field, &font_ui_24, 0);
	keyboard_style_caret(type_field);
	type_keyboard = keyboard_create(type_layer, cfg->screen_width, 316, type_field, NULL, "ok", type_accept_cb, NULL);
}

void smartpage_init(gui_config_t *cfg) {
	config = cfg;
	int top = settingsrow_content_top(cfg);
	smartpage_screen = lv_obj_create(NULL);
	lv_obj_set_scrollable(smartpage_screen, false);
	title = settingsrow_title(smartpage_screen, cfg, "smart_playlist");
	settingsrow_title_corner_slots(title, cfg, 0);
	body = settingsrow_body(smartpage_screen, cfg, top);

	lv_obj_t *button = dialog_button(smartpage_screen, "smart_save", true, save_cb, NULL);
	lv_obj_set_width(button, cfg->screen_width - 2 * SETTINGSROW_LEFT);
	lv_obj_align(button, LV_ALIGN_BOTTOM_MID, 0, -MARGIN);
	lv_obj_update_layout(button);

	int count_height = lv_font_get_line_height(fonts_metro(true));
	lv_obj_t *box = lv_obj_create(smartpage_screen);
	lv_obj_remove_style_all(box);
	lv_obj_set_size(box, cfg->screen_width - 2 * SETTINGSROW_LEFT, count_height);
	lv_obj_align(box, LV_ALIGN_BOTTOM_MID, 0, -2 * MARGIN - lv_obj_get_height(button));
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(box, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(box, METROLIST_GAP, 0);
	lv_obj_set_scrollable(box, false);
	number = lv_label_create(box);
	lv_obj_add_style(number, &theme_style_text, 0);
	lv_obj_set_style_text_font(number, fonts_metro(true), 0);
	caption = lv_label_create(box);
	lv_obj_add_style(caption, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(caption, fonts_metro_line(), 0);
	lv_label_set_long_mode(caption, LV_LABEL_LONG_WRAP);
	lv_obj_set_flex_grow(caption, 1);

	lv_obj_set_height(body, cfg->screen_height - top - count_height - lv_obj_get_height(button) - 3 * MARGIN);
	lv_obj_set_style_pad_ver(body, 0, 0);
	lv_obj_set_style_pad_row(body, 0, 0);
	player_sheet_attach_drag(body, true);
	for (int i = 0; i < LINES; i++) {
		lv_obj_t *row = lv_button_create(body);
		settingsrow_plain(row);
		lv_obj_set_style_pad_ver(row, 3, 0); // all of it on the page, in most languages
		lv_obj_add_event_cb(row, line_clicked_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
		lv_obj_t *text = lines[i].text = lv_spangroup_create(row);
		lv_obj_set_clickable(text, false);
		lv_obj_set_size(text, lv_pct(100), LV_SIZE_CONTENT);
		lv_obj_set_style_text_font(text, fonts_metro_row(), 0);
		for (int part = 0; part < 3; part++) {
			lines[i].parts[part] = lv_spangroup_add_span(text);
		}
	}
	type_init(cfg);
	pick_init(cfg);
}
