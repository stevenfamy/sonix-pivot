#ifndef SMARTPAGE_H
#define SMARTPAGE_H

#include "src/gui/shell/gui.h"
#include "src/system/library/library.h"

#include "lvgl/lvgl.h"

// The rules of a smart playlist, read as a sentence: a tap on a line of it
// changes that rule. Under it how many songs match, and the button that saves.

extern lv_obj_t *smartpage_screen; // the sentence
extern lv_obj_t *smartpick_screen; // the genres, artists or years one is made of

void smartpage_init(gui_config_t *cfg);

// Opens it on a copy of `list`. Nothing is written before the button is pressed.
void smartpage_open(const library_smart_t *list);

// What one is called: its own name, or the one in the language of now that the
// player gave it.
const char *smartpage_name(const library_smart_t *list);

#endif /* SMARTPAGE_H */
