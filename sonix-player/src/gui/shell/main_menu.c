#include "main_menu.h"

#include "src/gui/settings/settings.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrohome.h"
#include "src/gui/shell/morepage.h"

lv_obj_t *main_menu_screen;
static lv_obj_t *words;

void main_menu_refresh_apps(void) {
	int count = tile_order_count(&app_tile_order, TILE_HOME);
	grid_entry_t entries[HOME_TILE_LIMIT + 2];
	for (int i = 0; i < count; i++) {
		int app = tile_order_at(&app_tile_order, TILE_HOME, i);
		entries[i] = app_tile_order.choices[app].entry;
	}
	entries[count++] = (grid_entry_t){"more", NULL, &morepage_screen, NULL};
	entries[count++] = (grid_entry_t){"settings", NULL, &settings_screen, NULL};
	metrohome_set_entries(words, entries, count);
}

void main_menu_init(gui_config_t *cfg) {
	words = metrohome_build(main_menu_screen, cfg);
	main_menu_refresh_apps();
}
