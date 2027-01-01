#ifndef GUI_HOMEPANEL_H
#define GUI_HOMEPANEL_H

#include <stdbool.h>

#include "lvgl/lvgl.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/popover.h"
#include "src/system/library/library.h"

// The panel beside Home: what is playing, what the user has pinned, and the
// albums played last. Home slid to the right pulls it in; the start of Home's
// words stays in sight beside it.

// `view` is Home itself. Before the player's drag is attached to it, which is
// to hear of a finger only after this has.
void homepanel_build(lv_obj_t *screen, lv_obj_t *view, gui_config_t *cfg);

// Home has come on screen.
void homepanel_shown(void);

// A cover was put on the card: the squares without one look again.
void homepanel_covers_added(void);

bool homepanel_is_open(void);

// Until the tap a drag ends with is over, as player_sheet_drag_active(). It is
// in switcher_back_drag_active(), so nobody else has to ask.
bool homepanel_drag_active(void);

// The entry of a menu that pins this to Home, or takes it off again.
popover_item_t homepanel_pin_item(library_pin_kind_t kind, const char *value, const char *name);

#endif
