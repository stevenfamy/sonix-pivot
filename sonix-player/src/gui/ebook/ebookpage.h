#ifndef EBOOKPAGE_H
#define EBOOKPAGE_H

#include "src/gui/shell/gui.h"

#include "lvgl/lvgl.h"

extern lv_obj_t *ebookpage_screen;

// A book in the Ebook folder, for as long as the page is up. Only the file name
// is kept: the folder is the same for all of them.
typedef struct {
	char file[256];
	char name[256]; // the file name, until the book says what it is called
} ebook_entry_t;

void ebookpage_init(gui_config_t *cfg);

// Opens the page on the shelf. What the word on More and on Home calls.
void ebookpage_open(void);

#endif /* EBOOKPAGE_H */
