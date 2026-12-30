#ifndef SETUPPAGE_H
#define SETUPPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// What the pages of the first start stand on: the whole screen, status bar
// included, everything at the left edge, and the button a caller adds last at
// the bottom. Hidden until the caller shows it.
lv_obj_t *setuppage_create(gui_config_t *cfg);

// The name of the page, large, from a language tag.
lv_obj_t *setuppage_heading(lv_obj_t *page, const char *tag);

// The part between the two that scrolls, one row under the other.
lv_obj_t *setuppage_list(lv_obj_t *page);

#endif /* SETUPPAGE_H */
