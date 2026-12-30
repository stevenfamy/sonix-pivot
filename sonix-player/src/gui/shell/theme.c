#include "theme.h"

#include "src/system/device/bootlogo.h"
#include "src/system/core/config.h"

#include <stdio.h>
#include <stdlib.h>

lv_style_t theme_style_screen;
lv_style_t theme_style_panel;
lv_style_t theme_style_card;
lv_style_t theme_style_card_pressed;
lv_style_t theme_style_text;
lv_style_t theme_style_text_dim;
lv_style_t theme_style_icon;
lv_style_t theme_style_switch;		   // switch track, off state
lv_style_t theme_style_switch_checked; // switch indicator, on state
lv_style_t theme_style_accent_bg;	   // anything that must follow the accent
lv_style_t theme_style_accent_text;	   // the names of groups of settings
lv_style_t theme_style_slider_track;   // a slider's unfilled part
lv_style_t theme_style_tile;		   // blocks to tap
lv_style_t theme_style_tile_pressed;

// Metro: the Zune's black, on every page. The cards that remain -- settings
// rows, dialogs -- stay just clear of it, in greys that stay grey in RGB565.
static theme_palette_t palette = {
	.screen_bg = LV_COLOR_MAKE(0, 0, 0),
	.surface = LV_COLOR_MAKE(33, 33, 33),
	.surface_pressed = LV_COLOR_MAKE(49, 49, 49),
	.panel = LV_COLOR_MAKE(0, 0, 0),
	.text_primary = LV_COLOR_MAKE(255, 255, 255),
	.text_secondary = LV_COLOR_MAKE(153, 153, 153),
	.accent = LV_COLOR_MAKE(53, 132, 228),
};

// The accent presets: Adwaita's named accents, then ten in the spirit of
// Windows Phone's. The index is what the config and the boot logo's marker hold,
// so new ones go at the end; appearance.c has the order they are shown in.
static const lv_color_t ACCENT_COLORS[THEME_ACCENT_COUNT] = {
	LV_COLOR_MAKE(53, 132, 228), // blue (#3584e4, the default)
	LV_COLOR_MAKE(255, 120, 0),  // orange (#ff7800)
	LV_COLOR_MAKE(229, 165, 10), // yellow (#e5a50a)
	LV_COLOR_MAKE(46, 194, 126), // green (#2ec27e)
	LV_COLOR_MAKE(145, 65, 172), // purple (#9141ac)
	LV_COLOR_MAKE(213, 97, 153), // pink (#d56199)
	LV_COLOR_MAKE(229, 20, 0),   // red (#e51400)
	LV_COLOR_MAKE(192, 26, 68),  // crimson (#c01a44)
	LV_COLOR_MAKE(204, 16, 128), // magenta (#cc1080)
	LV_COLOR_MAKE(214, 74, 245), // violet (#d64af5)
	LV_COLOR_MAKE(130, 80, 255), // indigo (#8250ff)
	LV_COLOR_MAKE(15, 76, 240),  // cobalt (#0f4cf0)
	LV_COLOR_MAKE(16, 160, 204), // cyan (#10a0cc)
	LV_COLOR_MAKE(0, 148, 140),  // teal (#00948c)
	LV_COLOR_MAKE(122, 154, 0),  // lime (#7a9a00)
	LV_COLOR_MAKE(154, 92, 42),  // brown (#9a5c2a)
};
static int accent_index;

lv_color_t theme_accent_preset(int index) {
	if (index < 0 || index >= THEME_ACCENT_COUNT) {
		index = 0;
	}
	return ACCENT_COLORS[index];
}

int theme_get_accent(void) { return accent_index; }

// Callers asking to be called back after a theme or accent change. The list
// grows on demand and has no fixed limit: a dropped registration shows up only
// as a page that keeps the colours it was built with, which is invisible until
// somebody changes the accent. A failed allocation is logged for the same
// reason.
static theme_refresh_cb_t *refresh_cbs;
static int refresh_cb_count;
static int refresh_cb_capacity;

// Pushes the palette into the shared styles.
static void apply_palette(void) {
	lv_style_set_bg_color(&theme_style_screen, palette.screen_bg);

	lv_style_set_bg_color(&theme_style_panel, palette.panel);

	lv_style_set_bg_color(&theme_style_card, palette.surface);
	lv_style_set_text_color(&theme_style_card, palette.text_primary);

	lv_style_set_bg_color(&theme_style_card_pressed, palette.surface_pressed);

	lv_style_set_text_color(&theme_style_text, palette.text_primary);
	lv_style_set_text_color(&theme_style_text_dim, palette.text_secondary);

	lv_style_set_image_recolor(&theme_style_icon, palette.text_primary);

	lv_style_set_bg_color(&theme_style_switch, palette.surface_pressed);
	lv_style_set_bg_color(&theme_style_switch_checked, palette.accent);

	lv_style_set_bg_color(&theme_style_accent_bg, palette.accent);
	lv_style_set_text_color(&theme_style_accent_text, palette.accent);
	lv_style_set_bg_color(&theme_style_slider_track, palette.text_secondary);
}

void theme_init(void) {
	lv_style_init(&theme_style_screen);
	lv_style_set_bg_opa(&theme_style_screen, LV_OPA_COVER);

	lv_style_init(&theme_style_panel);
	lv_style_set_bg_opa(&theme_style_panel, LV_OPA_COVER);

	lv_style_init(&theme_style_card);
	lv_style_set_bg_opa(&theme_style_card, LV_OPA_COVER);

	lv_style_init(&theme_style_card_pressed);
	lv_style_set_bg_opa(&theme_style_card_pressed, LV_OPA_COVER);
	// The default theme grows a pressed button by a few pixels; on a list of
	// cards that reads as the row jumping out of the list, so pin it flat.
	lv_style_set_transform_width(&theme_style_card_pressed, 0);
	lv_style_set_transform_height(&theme_style_card_pressed, 0);

	lv_style_init(&theme_style_text);
	lv_style_init(&theme_style_text_dim);

	lv_style_init(&theme_style_icon);
	lv_style_set_image_recolor_opa(&theme_style_icon, LV_OPA_COVER);

	lv_style_init(&theme_style_switch);
	lv_style_set_bg_opa(&theme_style_switch, LV_OPA_COVER);
	lv_style_init(&theme_style_switch_checked);
	lv_style_set_bg_opa(&theme_style_switch_checked, LV_OPA_COVER);

	lv_style_init(&theme_style_accent_bg);
	lv_style_set_bg_opa(&theme_style_accent_bg, LV_OPA_COVER);
	lv_style_init(&theme_style_accent_text);
	lv_style_init(&theme_style_tile);
	lv_style_set_bg_opa(&theme_style_tile, LV_OPA_COVER);
	lv_style_set_bg_color(&theme_style_tile, lv_color_hex(0x4b5058));
	lv_style_init(&theme_style_tile_pressed);
	lv_style_set_bg_opa(&theme_style_tile_pressed, LV_OPA_COVER);
	lv_style_set_bg_color(&theme_style_tile_pressed, lv_color_hex(0x6b7078));
	lv_style_init(&theme_style_slider_track);
	lv_style_set_bg_opa(&theme_style_slider_track, LV_OPA_40);

	// The accent as it was left.
	accent_index = (int)config_get_int("ui", "accent", 0);
	if (accent_index < 0 || accent_index >= THEME_ACCENT_COUNT) {
		accent_index = 0;
	}
	palette.accent = ACCENT_COLORS[accent_index];

	apply_palette();

	// The marker on the flash may be missing or older than these settings.
	bootlogo_follow(accent_index);
}

void theme_apply_slider_knob(lv_obj_t *slider) {
	lv_obj_set_style_border_color(slider, lv_color_black(), LV_PART_KNOB);
	lv_obj_set_style_border_opa(slider, LV_OPA_10, LV_PART_KNOB);
	lv_obj_set_style_border_width(slider, 1, LV_PART_KNOB);
}

void theme_register_refresh(theme_refresh_cb_t cb) {
	if (!cb) {
		return;
	}

	if (refresh_cb_count == refresh_cb_capacity) {
		int wanted = refresh_cb_capacity ? refresh_cb_capacity * 2 : 16;
		theme_refresh_cb_t *grown = realloc(refresh_cbs, (size_t)wanted * sizeof(*grown));
		if (!grown) {
			// A device that cannot find a few dozen bytes has bigger problems,
			// but a registration must never be lost unnoticed.
			fprintf(stderr, "theme: out of memory for refresh callback number %d\n",
					refresh_cb_count + 1);
			return;
		}
		refresh_cbs = grown;
		refresh_cb_capacity = wanted;
	}

	refresh_cbs[refresh_cb_count++] = cb;
}

const theme_palette_t *theme(void) { return &palette; }

// Which palette the pages on screen were last walked for.
//
// lv_obj_report_style_change(NULL) walks every object of every screen and
// refreshes each one against its whole subtree. The pages here are built at
// startup and stay built, so that is the entire interface -- thousands of
// objects -- for a change that moves nothing but colours, and it takes far
// longer than a frame: the finger is still on the switch when it starts.
//
// A colour is read out of the style at draw time, so the page in front of the
// user is the only one that has to be walked at the moment of the change. The
// pages behind it are walked the first time they are shown again, which is
// where a redraw was going to happen anyway.
static unsigned palette_generation = 1;

static struct screen_generation {
	lv_obj_t *screen;
	unsigned generation;
} *screen_gens;
static int screen_gen_count;
static int screen_gen_capacity;

// True when `screen` still carries an older palette than the one in force, and
// records it as walked for this one. A screen this has never seen is taken as
// current: it was built from the styles as they stand.
//
// An allocation that fails costs a walk per page change rather than a page
// with the wrong colours, which is why the failure is silent here.
static bool screen_is_stale(lv_obj_t *screen) {
	for (int i = 0; i < screen_gen_count; i++) {
		if (screen_gens[i].screen != screen) {
			continue;
		}
		if (screen_gens[i].generation == palette_generation) {
			return false;
		}
		screen_gens[i].generation = palette_generation;
		return true;
	}

	if (screen_gen_count == screen_gen_capacity) {
		int wanted = screen_gen_capacity ? screen_gen_capacity * 2 : 32;
		struct screen_generation *grown = realloc(screen_gens, (size_t)wanted * sizeof(*grown));
		if (!grown) {
			return true;
		}
		screen_gens = grown;
		screen_gen_capacity = wanted;
	}

	screen_gens[screen_gen_count].screen = screen;
	screen_gens[screen_gen_count].generation = palette_generation;
	screen_gen_count++;
	return false;
}

// One tree, refreshed against the styles it carries. LV_STYLE_PROP_ANY takes
// the object's own properties and recurses into its children.
static void refresh_tree(lv_obj_t *obj) {
	if (obj) {
		lv_obj_refresh_style(obj, LV_PART_ANY, LV_STYLE_PROP_ANY);
	}
}

void theme_notify_screen_shown(lv_obj_t *screen) {
	if (screen && screen_is_stale(screen)) {
		refresh_tree(screen);
	}
}

// Repaints after a palette change: the page on screen and the three layers the
// status bar, the player sheet and the popups live on, then the callbacks,
// which catch what cannot be expressed as a shared style -- an icon recoloured
// at runtime, the blurred artwork behind the controls. Those run for every
// page, on screen or not, and cost about as much as one frame in total.
static void refresh_all(void) {
	palette_generation++;

	lv_obj_t *screen = lv_screen_active();
	screen_is_stale(screen);
	refresh_tree(screen);
	refresh_tree(lv_layer_top());
	refresh_tree(lv_layer_sys());
	refresh_tree(lv_layer_bottom());

	for (int i = 0; i < refresh_cb_count; i++) {
		refresh_cbs[i]();
	}
}

void theme_set_accent(int index) {
	if (index < 0 || index >= THEME_ACCENT_COUNT) {
		index = 0;
	}
	accent_index = index;
	palette.accent = ACCENT_COLORS[index];
	apply_palette();

	config_set_int("ui", "accent", index);
	config_save();

	bootlogo_follow(accent_index);

	refresh_all();
}
