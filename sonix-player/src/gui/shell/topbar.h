#ifndef TOPBAR_H
#define TOPBAR_H

#include <stdbool.h>

#include "src/gui/shell/gui.h"

void topbar_init(gui_config_t *cfg);

// Repaints the clock. Called by the timer, and by the time setter the moment
// the user confirms a new time.
void topbar_refresh_clock(void);

// Repaints the play/pause indicator. The battery poll only comes round every
// five seconds, so the player calls this the moment the transport state
// changes rather than letting the glyph lag behind the button.
void topbar_refresh_playback(void);

// Repaints the two radio glyphs. Each appears only while its radio is on, and is
// drawn dimmed while that radio is up but connected to nothing -- the same
// reading as iOS's. Called on its own timer, and straight away by the pages that
// switch a radio.
void topbar_refresh_radios(void);

// The signs in `ink` while `screen` is the page shown, for a page painted in a
// colour of its own. Pass false with the same
// screen to give them back their theme colour; a call naming another screen
// than the one recorded changes nothing.
void topbar_tint_on_screen(lv_obj_t *screen, bool on, lv_color_t ink);

// Which page is being shown, so the tint above follows it. Called as each page
// is loaded.
void topbar_page_shown(lv_obj_t *screen);

// The control centre over the page: the bar is part of the sheet while it is
// open, so it wears the theme's colours whatever the page under it is painted
// in. Held from the moment the sheet starts coming down until it has gone, and
// then the page's tint, if it has one, is back.
void topbar_tint_hold(bool held);

// The player is on the screen, or part of it, and no tint is wanted.
void topbar_over_player(bool over);

// Lets a drag down from `obj`, which stands in front of the bar, pull the control
// centre in as one from the bar does. topbar_pulled() then says, until the next
// press, that this one was no tap.
void topbar_attach_pull(lv_obj_t *obj);
bool topbar_pulled(void);

// Where on the screen the signs are. False while the bar is hidden.
bool topbar_signs(lv_area_t *area);

// Shows or hides the status bar. Pages that want the full screen height hide it
// on entry.
void topbar_set_hidden(bool hidden);

bool topbar_is_hidden(void);

// Draws the bar above everything else on the top layer. The control centre
// asks for this on the way in: its sheet covers the whole screen, and the
// clock and the rest have to stay readable over it.
void topbar_bring_to_front(void);

#endif // TOPBAR_H
