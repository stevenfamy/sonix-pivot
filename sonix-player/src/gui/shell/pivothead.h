#ifndef GUI_PIVOTHEAD_H
#define GUI_PIVOTHEAD_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"
#include "src/gui/shell/pageflip.h"

#include "lvgl/lvgl.h"

// The top of a Metro page with sections: its name in very large type, which is
// also the way back in place of the ring, and under it the words of the
// sections, one of them lit. Music, Stats, More, Audiobooks, Radio, Podcasts,
// Wireless and the settings have one.

// The words that are not lit.
#define PIVOTHEAD_QUIET lv_color_hex(0x6e6e6e)

// Down to where the page's own content starts, from settingsrow_content_top().
#define PIVOTHEAD_HEIGHT 104

typedef struct {
	lv_obj_t *heading, *strip;
	const char *home; // the label of the Home word that opens it, NULL for none
	int right;		  // how far the heading may reach
	int bar_height;
	int lower; // how much further down than on other pages, set before it is built
} pivothead_t;

// Builds it on `screen`, which can be changed with pivothead_move(). The struct
// stays the caller's and must not go away.
void pivothead_build(pivothead_t *head, lv_obj_t *screen, gui_config_t *cfg, const char *home, int right);
void pivothead_move(pivothead_t *head, lv_obj_t *screen);
void pivothead_set_hidden(pivothead_t *head, bool hidden);

// The heading, a language tag, in the largest size that has room.
void pivothead_set_heading(pivothead_t *head, const char *tag);

// The same with a name, which is no tag and not for the very largest size. One
// too long for the smallest as well ends in dots.
void pivothead_set_name(pivothead_t *head, const char *name);

// Adds a word at the end of the strip. Its text comes with pivothead_light().
void pivothead_add_word(pivothead_t *head, lv_event_cb_t clicked, void *user);

// Writes the words, from their language tags, and brings `lit` to the left edge.
void pivothead_light(pivothead_t *head, const char *const *tags, int lit, bool slide);

// Lets a sideways drag on `body`, the scrolling part of a page, change the word.
// Called after the body has its other gestures. The body follows the finger;
// turn(1) and turn(-1) change to the next word or the one before when `now`, and
// say in either case whether there is one. Where there is none the swipes of
// every other page are left alone: back, and the player.
typedef bool (*pivothead_turn_t)(int step, bool now);
void pivothead_swipe(lv_obj_t *body, pivothead_turn_t turn);

// Whether the press that is ending was such a drag, and no tap.
bool pivothead_swiped(void);

// Moves a body in from `from` pixels to the side; 0 puts it where it belongs.
void pivothead_slide(lv_obj_t *body, int from);

// Whether `screen` has a heading on show, and where that and the rows of the
// words are, for the motion between it and Home (pageflip.h). Each may be NULL.
bool pivothead_read(lv_obj_t *screen, pageflip_word_t *word, int *strip_top, int *strip_bottom);

// The Home word of the page on `screen`, NULL for none.
const char *pivothead_home(lv_obj_t *screen);

#endif
