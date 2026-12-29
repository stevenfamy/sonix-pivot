#ifndef WIRELESS_H
#define WIRELESS_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

// The Wireless page: its name in large type, and under it a word for each of
// Wi-Fi, Bluetooth, AirPlay, Wi-Fi transfer, SonixLink and DLNA. Each word keeps
// a screen of its own, which the rest of the player opens by name.

// The scrolling part of a word's page, under the heading, on the word's screen.
lv_obj_t *wireless_body(gui_config_t *cfg, lv_obj_t *screen);

// A button beside the heading, counted from the right edge.
lv_obj_t *wireless_corner_button(lv_obj_t *screen, gui_config_t *cfg, int slot, const lv_image_dsc_t *glyph,
								 lv_obj_t **icon_out);

// The name of a network or a device, as its owner wrote it, and under it its
// state, already translated or NULL; `lit` for the one in use. The row's first
// child, with whatever is added next to the right of it.
void wireless_row_text(lv_obj_t *row, const char *name, const char *state, bool lit);

// Opens a screen; one of the words from another of them as a change of word,
// which leaves the way back as it was.
void wireless_open(lv_obj_t *screen);

#endif /* WIRELESS_H */
