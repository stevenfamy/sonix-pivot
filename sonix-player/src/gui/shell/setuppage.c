#include "setuppage.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/theme.h"

lv_obj_t *setuppage_create(gui_config_t *cfg) {
	lv_obj_t *page = lv_obj_create(lv_layer_top());
	lv_obj_remove_style_all(page);
	lv_obj_set_size(page, cfg->screen_width, cfg->screen_height);
	lv_obj_add_style(page, &theme_style_screen, 0);
	lv_obj_set_style_pad_all(page, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_top(page, cfg->padding + cfg->top_bar_height, 0);
	lv_obj_set_style_pad_row(page, 14, 0);
	lv_obj_set_scrollable(page, false);
	lv_obj_set_hidden(page, true);
	lv_obj_set_flex_flow(page, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_flex_align(page, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
	return page;
}

lv_obj_t *setuppage_heading(lv_obj_t *page, const char *tag) {
	lv_obj_t *heading = lv_label_create(page);
	lv_obj_set_width(heading, lv_pct(100));
	lv_obj_add_style(heading, &theme_style_text, 0);
	lv_obj_set_style_text_font(heading, fonts_metro_fit(), 0);
	settingsrow_set_name(heading, tag);
	return heading;
}

lv_obj_t *setuppage_list(lv_obj_t *page) {
	lv_obj_t *list = lv_obj_create(page);
	lv_obj_remove_style_all(list);
	lv_obj_set_width(list, lv_pct(100));
	lv_obj_set_flex_grow(list, 1);
	lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scroll_dir(list, LV_DIR_VER);
	return list;
}
