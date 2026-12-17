#include "main_menu.h"

#include "src/gui/settings/settings.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrohome.h"
#include "src/gui/shell/morepage.h"
#include "src/gui/shell/theme.h"

lv_obj_t *main_menu_screen;
static gui_config_t *grid_cfg;
static lv_obj_t *grid;
static lv_obj_t *metro; // the Metro theme's word list, in place of the grid

void main_menu_refresh_apps(void) {
	int count = tile_order_count(&app_tile_order, TILE_HOME);
	grid_entry_t entries[HOME_TILE_LIMIT + 2];
	for (int i = 0; i < count; i++) {
		int app = tile_order_at(&app_tile_order, TILE_HOME, i);
		entries[i] = app_tile_order.choices[app].entry;
	}
	entries[count++] = (grid_entry_t){"more", &icon_menu_more, &morepage_screen, NULL};
	entries[count++] = (grid_entry_t){"settings", &icon_menu_settings, &settings_screen, NULL};
	gridpage_set_entries(grid, grid_cfg, entries, count, 2, 3, false);
	metrohome_set_entries(metro, entries, count);
}

// Exactly one of the two home layouts is on screen, by theme.
static void main_menu_apply_style(void) {
	bool is_metro = theme_get_mode() == THEME_MODE_METRO;
	lv_obj_set_hidden(grid, is_metro);
	lv_obj_set_hidden(metro, !is_metro);
	metrohome_style_status_bar(is_metro);
}

void main_menu_init(gui_config_t *cfg) {
	grid_cfg = cfg;
	grid = gridpage_build(main_menu_screen, cfg, NULL, 0, 2, 3, false);
	metro = metrohome_build(main_menu_screen, cfg);
	main_menu_refresh_apps();
	main_menu_apply_style();
	theme_register_refresh(main_menu_apply_style);
}
