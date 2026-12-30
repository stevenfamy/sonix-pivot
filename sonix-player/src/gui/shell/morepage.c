#include "morepage.h"

#include "src/gui/audio/dacpage.h"
#include "src/gui/audio/metronomepage.h"
#include "src/gui/ebook/ebookpage.h"
#include "src/gui/flappybird/flappybird.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/gearboy/gearboypage.h"
#include "src/gui/library/audiobooks.h"
#include "src/gui/library/downloadpage.h"
#include "src/gui/library/filespage.h"
#include "src/gui/library/music.h"
#include "src/gui/library/statspage.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/settings/musictiles.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/stopwatch.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/streaming/podcastpage.h"
#include "src/gui/streaming/radiopage.h"
#include "src/gui/wireless/wifisettings.h"

lv_obj_t *morepage_screen;

#define ROW_HEIGHT 66 // eight of them on the R1 without scrolling
#define EDIT_SIZE 56

// The groups with something in them, in this order; the first also with nothing.
static const struct {
	tile_group_t group;
	const char *name;
} SECTIONS[] = {{TILE_VISIBLE, "more_apps"}, {TILE_STREAMING, "streaming"}};
#define SECTION_COUNT ((int)(sizeof(SECTIONS) / sizeof(SECTIONS[0])))

static lv_obj_t *editor_screen, *bodies[SECTION_COUNT];
static pivothead_t head;
static gui_config_t *page_cfg;
static int words[SECTION_COUNT], word_count, lit; // the sections of the words, and the word that is lit

static const tile_choice_t tiles[] = {
	{"dac", {"dac", NULL, &dacpage_screen, NULL}},
	{"books", {"books", NULL, NULL, ebookpage_open}},
	{"audiobooks", {"audiobooks", NULL, NULL, audiobooks_open}},
#if GB_CORE
	{"gearboy", {"gearboy", NULL, NULL, gearboypage_open}},
#endif
	{"files", {"file_explorer", NULL, NULL, filespage_open}},
	{"downloads", {"downloads", NULL, &downloadpage_screen, NULL}},
	{"flappybird", {"flappy_bird", NULL, NULL, flappybird_open}},
	{"metronome", {"metronome", NULL, &metronomepage_screen, NULL}},
	{"stopwatch", {"stopwatch", NULL, &stopwatch_screen, NULL}},
	{"music", {"music", NULL, NULL, music_open}},
	{"stats", {"stats", NULL, &statspage_screen, NULL}},
	{"wireless", {"wireless", NULL, &wifisettings_screen, NULL}},
	{"radio", {"radio", NULL, NULL, radiopage_open}, true},
	{"podcasts", {"podcasts", NULL, NULL, podcastpage_open}, true},
};

static void rebuild(void);

tile_order_t app_tile_order = {
	.section = "more", .choices = tiles, .count = sizeof(tiles) / sizeof(tiles[0]),
	.default_home = "music,stats,wireless", .has_streaming = true, .changed = rebuild,
};

static bool dragged(void) {
	return pivothead_swiped() || player_sheet_drag_active() || switcher_back_drag_active();
}

static void row_clicked_cb(lv_event_t *e) {
	if (dragged()) return;
	const grid_entry_t *entry = lv_event_get_user_data(e);
	if (entry->target) {
		switch_screen(*entry->target);
	} else {
		entry->action();
	}
}

static void show(int word, bool slide) {
	const char *names[SECTION_COUNT];
	for (int i = 0; i < word_count; i++) names[i] = SECTIONS[words[i]].name;
	lit = word;
	pivothead_light(&head, names, word, slide);
	for (int i = 0; i < SECTION_COUNT; i++) lv_obj_set_hidden(bodies[i], i != words[word]);
}

static bool turn(int step, bool now) {
	int to = lit + step;
	bool there = to >= 0 && to < word_count;
	if (there && now) {
		show(to, true);
		lv_obj_t *body = bodies[words[to]];
		pivothead_slide(body, step * lv_obj_get_width(body) / 3);
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int word = (int)(intptr_t)lv_event_get_user_data(e);
	if (!dragged() && word != lit) turn(word - lit, true);
}

// The name in the size that has room for it, also after a change of language.
static void fit_row(lv_obj_t *label) {
	lv_point_t size;
	lv_text_get_size(&size, lv_label_get_text(label), fonts_metro_heading_least(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
	bool fits = size.x <= page_cfg->screen_width - 2 * SETTINGSROW_LEFT;
	lv_obj_set_style_text_font(label, fits ? fonts_metro_heading_least() : fonts_metro_row(), 0);
}

static void add_row(lv_obj_t *body, const grid_entry_t *entry) {
	lv_obj_t *row = lv_button_create(body);
	settingsrow_plain(row);
	lv_obj_set_height(row, ROW_HEIGHT);
	lv_obj_set_style_pad_ver(row, 0, 0);
	lv_obj_add_event_cb(row, row_clicked_cb, LV_EVENT_CLICKED, (void *)entry);
	lv_obj_set_user_data(row, (void *)entry->label);
	lv_obj_t *label = lv_label_create(row);
	settingsrow_set_name(label, entry->label);
	fit_row(label);
	lv_obj_align(label, LV_ALIGN_LEFT_MID, 0, 0);
}

static void rebuild(void) {
	lv_obj_clean(head.strip);
	word_count = 0;
	for (int i = 0; i < SECTION_COUNT; i++) {
		int count = tile_order_count(&app_tile_order, SECTIONS[i].group);
		lv_obj_clean(bodies[i]);
		for (int j = 0; j < count; j++) {
			add_row(bodies[i], &tiles[tile_order_at(&app_tile_order, SECTIONS[i].group, j)].entry);
		}
		if (!count && (i || tile_order_count(&app_tile_order, TILE_STREAMING))) continue;
		pivothead_add_word(&head, word_clicked_cb, (void *)(intptr_t)word_count);
		words[word_count++] = i;
	}
	show(0, false);
	main_menu_refresh_apps();
}

static void loaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_set_heading(&head, "more"); // in the language of now
	show(lit, false);
	for (int i = 0; i < SECTION_COUNT; i++) {
		for (uint32_t j = 0; j < lv_obj_get_child_count(bodies[i]); j++) {
			// From its tag again: a change of language goes by the text, which two tags may share.
			lv_obj_t *row = lv_obj_get_child(bodies[i], j), *label = lv_obj_get_child(row, 0);
			settingsrow_set_name(label, lv_obj_get_user_data(row));
			fit_row(label);
		}
	}
}

// From Home it opens on the first word; back from an app, where it was left.
static void unloaded_cb(lv_event_t *e) {
	(void)e;
	pivothead_slide(bodies[words[lit]], 0);
	if (lv_screen_active() == main_menu_screen) show(0, false);
}

static void edit_cb(lv_event_t *e) {
	(void)e;
	if (editor_screen && !dragged()) switch_screen(editor_screen);
}

static void add_rearrange(gui_config_t *cfg) {
	lv_obj_t *edit = lv_button_create(morepage_screen);
	lv_obj_set_size(edit, EDIT_SIZE, EDIT_SIZE);
	lv_obj_set_style_bg_opa(edit, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(edit, 0, 0);
	lv_obj_set_style_shadow_width(edit, 0, 0);
	lv_obj_set_style_pad_all(edit, 0, 0);
	lv_obj_align(edit, LV_ALIGN_TOP_RIGHT, -cfg->padding, cfg->padding + cfg->top_bar_height);
	lv_obj_add_event_cb(edit, edit_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *icon = lv_image_create(edit);
	lv_image_set_src(icon, &icon_reorder);
	lv_obj_add_style(icon, &theme_style_icon, 0);
	lv_obj_center(icon);
}

void morepage_init(gui_config_t *cfg) {
	page_cfg = cfg;
	lv_obj_set_scrollable(morepage_screen, false); // or a page swiped right takes its heading along
	pivothead_build(&head, morepage_screen, cfg, "more", cfg->screen_width - cfg->padding - EDIT_SIZE - 8);
	pivothead_set_heading(&head, "more");
	player_sheet_attach_drag(head.heading, true);
	for (int i = 0; i < SECTION_COUNT; i++) {
		bodies[i] = settingsrow_body(morepage_screen, cfg, settingsrow_content_top(cfg) + PIVOTHEAD_HEIGHT);
		lv_obj_set_style_pad_ver(bodies[i], 0, 0);
		player_sheet_attach_drag(bodies[i], true);
		pivothead_swipe(bodies[i], turn);
	}
	tile_order_leave_home_once(&app_tile_order, "audiobooks", 2);
	rebuild();
	lv_obj_add_event_cb(morepage_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(morepage_screen, unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);

	editor_screen = tile_editor_create(cfg, &app_tile_order, "more_rearrange");
	add_rearrange(cfg);
}
