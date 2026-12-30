#ifndef GUI_METROLIST_H
#define GUI_METROLIST_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"
#include "src/gui/shell/pivothead.h"

#include "lvgl/lvgl.h"

// The pieces of a long Metro list: rows without cards, a name in light type and
// a grey line under it, which a page binds to its entries as the list scrolls.
// Audiobooks, Radio and Podcasts are made of them.

#define METROLIST_GAP 14	// between what is side by side on a row
#define METROLIST_BUTTON 56 // a button in the page's corner

// The end of a drag across the page, which is no tap.
bool metrolist_dragged(void);

// A picture to tap in the top right corner; `slot` 0 is the one at the edge.
lv_obj_t *metrolist_button(lv_obj_t *screen, gui_config_t *cfg, int slot, const lv_image_dsc_t *icon,
						   lv_event_cb_t clicked);

// The list from `top` down: it scrolls `body_out`, which the page makes as tall
// as all its rows. `empty_out` is what it says without any, hidden to begin
// with. A sideways drag on it changes the word through `turn`, NULL for a page
// without words. `scrolled` may be NULL.
lv_obj_t *metrolist_create(lv_obj_t *screen, gui_config_t *cfg, int top, pivothead_turn_t turn, lv_event_cb_t scrolled,
						   lv_obj_t **body_out, lv_obj_t **empty_out);

// Moves a list, or any body that fills a page from `top` down, to another
// screen.
void metrolist_place(lv_obj_t *list, gui_config_t *cfg, lv_obj_t *screen, int top);

// A row, hidden until it is bound, and its two lines.
lv_obj_t *metrolist_row(lv_obj_t *body, int height, lv_event_cb_t clicked, void *user);
void metrolist_row_text(lv_obj_t *row, lv_obj_t **name_out, lv_obj_t **line_out);

// The three dots at the end of a row.
lv_obj_t *metrolist_row_menu(lv_obj_t *row, lv_event_cb_t clicked, void *user);

// The height of all the rows. A list that got shorter comes back to its end.
void metrolist_set_height(lv_obj_t *list, lv_obj_t *body, int height);

// A thin bar under a row's lines, for how far an episode has been heard; hidden
// when that is not known.
lv_obj_t *metrolist_row_bar(lv_obj_t *line);
void metrolist_bar_set(lv_obj_t *bar, double position, double duration);

// Writes a name. One too long for the large type goes smaller, and then has
// `lines` lines before it ends in dots.
void metrolist_name(lv_obj_t *label, const char *text, int width, int lines);

#endif
