#include "gearboysettings.h"

#include "lvgl/lvgl.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/system/core/config.h"
#include "src/system/gearboy/gearboy.h"
#include "src/system/core/lang.h"

#include <stdint.h>

lv_obj_t *gearboysettings_body;

static lv_obj_t *settings_screen;
static gui_config_t *g_cfg;

// The two choices: 5 palettes and 4 shaders.
static lv_obj_t *palette_pills[5];
static lv_obj_t *shader_pills[4];
static lv_obj_t *correction_switch;
static lv_obj_t *bootrom_switch;

static const char *const PALETTE_NAMES[5] = {
	"gearboy_palette_original", "gearboy_palette_sharp", "gearboy_palette_bw", "gearboy_palette_autumn", "gearboy_palette_soft",
};
static const char *const SHADER_NAMES[4] = {
	"Pixel perfect", "GBC", "GBC Dot matrix", "GB Dot matrix",
};

// Lights the chosen words.
static void refresh_pills(void) {
	int pal = (int)config_get_int("gearboy", "palette", 0);
	int sh = (int)config_get_int("gearboy", "shader", 0);
	for (int i = 0; i < 5; i++) {
		if (!palette_pills[i]) {
			continue;
		}
		settingsrow_pill_active(palette_pills[i], i == pal);
	}
	for (int i = 0; i < 4; i++) {
		if (!shader_pills[i]) {
			continue;
		}
		settingsrow_pill_active(shader_pills[i], i == sh);
	}
}

static void palette_pick_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	config_set_int("gearboy", "palette", (int)(intptr_t)lv_event_get_user_data(e));
	config_save();
	gearboy_refresh_video_settings();
	refresh_pills();
}

static void shader_pick_cb(lv_event_t *e) {
	if (metrolist_dragged()) {
		return;
	}
	config_set_int("gearboy", "shader", (int)(intptr_t)lv_event_get_user_data(e));
	config_save();
	gearboy_refresh_video_settings();
	refresh_pills();
}

static void correction_toggle_cb(lv_event_t *e) {
	(void)e;
	config_set_int("gearboy", "gbc_correction", lv_obj_has_state(correction_switch, LV_STATE_CHECKED) ? 1 : 0);
	config_save();
	gearboy_refresh_video_settings();
}

static void bootrom_toggle_cb(lv_event_t *e) {
	(void)e;
	config_set_int("gearboy", "bootrom", lv_obj_has_state(bootrom_switch, LV_STATE_CHECKED) ? 1 : 0);
	config_save();
	// No refresh: the boot ROMs are only consulted when a game starts.
}

static lv_obj_t *make_choices(lv_obj_t *parent, const char *title) {
	lv_obj_t *choices;
	settingsrow_pills(parent, title, &choices);
	return choices;
}

// Takes the rows back from the Gearboy page.
static void take_body(void) {
	metrolist_place(gearboysettings_body, g_cfg, settings_screen, settingsrow_content_top(g_cfg));
	lv_obj_set_hidden(gearboysettings_body, false);
}

// Come back to after the page has had them.
static void loaded_cb(lv_event_t *e) {
	(void)e;
	take_body();
}

void gearboysettings_open(void) {
	take_body();
	switch_screen(settings_screen);
}

void gearboysettings_init(gui_config_t *cfg) {
	g_cfg = cfg;
	settings_screen = lv_obj_create(NULL);
	lv_obj_t *container = settingsrow_page(settings_screen, cfg, "gearboy_settings");
	gearboysettings_body = container;

	// Palette: applies to original Game Boy games only, since GBC titles carry
	// their own colours.
	lv_obj_t *pal_pills = make_choices(container, "gearboy_palette");
	for (int i = 0; i < 5; i++) {
		palette_pills[i] = settingsrow_pill(pal_pills, PALETTE_NAMES[i], i, palette_pick_cb);
		lv_obj_set_event_bubble(palette_pills[i], true); // a swipe may start on it
	}

	// Shaders: the real panels' grid, drawn inside the 3x upscale.
	lv_obj_t *sh_pills = make_choices(container, "gearboy_shaders");
	for (int i = 0; i < 4; i++) {
		shader_pills[i] = settingsrow_pill(sh_pills, SHADER_NAMES[i], i, shader_pick_cb);
		lv_obj_set_event_bubble(shader_pills[i], true);
	}

	settingsrow_toggle(container, "gearboy_gbc_color_correction", &correction_switch, correction_toggle_cb);
	if (config_get_int("gearboy", "gbc_correction", 1) != 0) {
		lv_obj_add_state(correction_switch, LV_STATE_CHECKED);
	}

	// Boot ROMs: the logo scrolling down at start-up, as on the real machine.
	// The toggle carries its instructions underneath, because without the two
	// files it does nothing and the user has to be told where to put them.
	settingsrow_toggle(container, "gearboy_show_boot_rom", &bootrom_switch, bootrom_toggle_cb);
	if (config_get_int("gearboy", "bootrom", 0) != 0) {
		lv_obj_add_state(bootrom_switch, LV_STATE_CHECKED);
	}
	lv_obj_t *note = lv_label_create(container);
	lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
	lv_obj_set_width(note, lv_pct(100));
	lv_obj_add_style(note, &theme_style_text_dim, 0);
	lv_obj_set_style_text_font(note, fonts_metro_line(), 0);
	lv_label_set_text(note, tr("gearboy_boot_rom_note"));

	refresh_pills();
	theme_register_refresh(refresh_pills);
	lv_obj_add_event_cb(settings_screen, loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	switcher_attach_back_gesture(settings_screen);
}
