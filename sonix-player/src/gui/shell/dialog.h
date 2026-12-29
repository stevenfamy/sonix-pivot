#ifndef DIALOG_H
#define DIALOG_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// What every pop-up is made of, in the Metro look: flat, square and with
// nothing around it. A menu is a stack of blocks like the quick panel's tiles;
// a question or a notice is a band across the page.

// The dimmed page behind one: covers its parent, hidden, takes every tap.
void dialog_veil(lv_obj_t *veil);

// A band across the page, for a title, a text and buttons under each other.
void dialog_band(lv_obj_t *band);

// Its title, in lowercase when it is a language tag, and the text under it.
lv_obj_t *dialog_title(lv_obj_t *band, const char *text);
lv_obj_t *dialog_text(lv_obj_t *band, const char *text);

// A row for the band's buttons, which share its width, and a button: as wide as
// what it stands in, also on a page.
lv_obj_t *dialog_buttons(lv_obj_t *band);
lv_obj_t *dialog_button(lv_obj_t *parent, const char *text, bool accent, lv_event_cb_t cb, void *user);

// A band for a short message beside a picture, which the caller adds first.
void dialog_notice(lv_obj_t *band);
lv_obj_t *dialog_notice_text(lv_obj_t *band);

// Gives a bar the look of the sliders: thin, square, filled with the accent.
void dialog_bar(lv_obj_t *bar);

// The block alone, for a button that is built or painted elsewhere. `dialog_block`
// clears what the button had; `dialog_block_accent` only changes the colour.
void dialog_block(lv_obj_t *button, bool accent);
void dialog_block_accent(lv_obj_t *button, bool accent);

// The words on a block, centred; its child 0.
lv_obj_t *dialog_block_label(lv_obj_t *button, const char *text);

// A stack of blocks, and a block in it. `chosen` fills it with the accent, for
// a menu that is a choice rather than a list of actions.
void dialog_menu(lv_obj_t *menu);
lv_obj_t *dialog_menu_row(lv_obj_t *menu, const char *text, bool chosen, lv_event_cb_t cb, void *user);

#endif /* DIALOG_H */
