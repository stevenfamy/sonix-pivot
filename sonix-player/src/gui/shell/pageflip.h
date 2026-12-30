#ifndef GUI_PAGEFLIP_H
#define GUI_PAGEFLIP_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The Metro theme's motion: pages that turn on their left edge, Home words
// that grow into the page they open, and the quick panel's fade.
//
// A page change is made at once, as in every other theme, and asks for a
// picture of it here. At the start of the next refresh the glass still shows
// the old page: that is copied, laid over the new page, and moved away; the
// new page's own picture then comes in, and in the end the page itself is
// uncovered. Whatever happens in between, pageflip_finish() uncovers it early.

// Asks for the change that has just been made (or is about to be, in the same
// event) to be shown as motion. `from` is the page being left, NULL for the
// player. False, and nothing to undo, in other themes or when it cannot be.
bool pageflip_request(lv_obj_t *from);
bool pageflip_possible(void); // whether it would be granted

// Takes that back: the finger has already carried the page over.
void pageflip_drop(void);

// Ends what is running, now.
void pageflip_finish(void);

// A Metro word on the screen: where it stands, and what of it can be seen.
typedef struct {
	lv_area_t area; // the visible part
	int x, y;		// the top left corner of the whole word
	int width;		// the whole word's
} pageflip_word_t;

// Reads that off a one-line label. False when no part of it is on the screen.
bool pageflip_word_read(lv_obj_t *label, int top, pageflip_word_t *word);

// The word whose tap is being handled, for the page it is about to open; NULL
// once the tap is over.
void pageflip_from_word(const pageflip_word_t *word);

// Fades between the page and `panel`, a full-screen object on the top layer
// that stays visible to LVGL throughout. `page` is the caller's w x h RGB565
// picture, filled here with the page underneath, for the panel to stand on.
// Then either pageflip_fade_to() with every move of the finger, or
// pageflip_fade_run() to the end; `done` is called when it gets there, or is
// made to. False when there is no fade to be had: the caller shows or hides
// the panel itself.
#define PAGEFLIP_FADE_FULL 256
bool pageflip_fade(lv_obj_t *panel, bool opening, lv_draw_buf_t *page, void (*done)(void));
void pageflip_fade_to(int level); // 0 is the page, PAGEFLIP_FADE_FULL the panel
void pageflip_fade_run(bool in);

// The same for a panel that comes in from the left, `travel` px of it, and
// pushes the page `push` px aside into the dark. The level is then in px, up to
// `travel`. The page is to be in its own place, and the caller moves it aside
// once the panel is in.
bool pageflip_slide(lv_obj_t *panel, int travel, int push, bool opening, lv_draw_buf_t *page, void (*done)(void));
#define PAGEFLIP_SLIDE_DARK LV_OPA_50 // how dark it gets

#endif
