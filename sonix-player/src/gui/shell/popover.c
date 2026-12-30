#include "popover.h"

#include <string.h>

#include "src/gui/shell/dialog.h"

#define POPOVER_MAX_ITEMS 10
#define POPOVER_MARGIN 10 // gap between the anchor and the menu, and to screen edges

static lv_obj_t *veil; // full-screen, catches the tap that dismisses
static lv_obj_t *card;

static popover_item_t items_copy[POPOVER_MAX_ITEMS];
static int items_count;

void popover_close(void) {
	if (veil) {
		lv_obj_set_hidden(veil, true);
	}
}

static void veil_clicked_cb(lv_event_t *e) {
	(void)e;
	popover_close();
}

static void item_clicked_cb(lv_event_t *e) {
	int index = (int)(intptr_t)lv_event_get_user_data(e);
	if (index < 0 || index >= items_count) {
		return;
	}

	// Close first: the action may well open another page, and the veil must
	// not linger over it.
	popover_item_t item = items_copy[index];
	popover_close();

	if (item.action) {
		item.action(item.user);
	}
}

void popover_init(void) {
	if (veil) {
		return;
	}

	veil = lv_obj_create(lv_layer_top());
	dialog_veil(veil); // heavy dim: the menu owns the screen
	lv_obj_add_event_cb(veil, veil_clicked_cb, LV_EVENT_CLICKED, NULL);

	card = lv_obj_create(veil);
	dialog_menu(card);
}

void popover_show(lv_obj_t *anchor, const popover_item_t *items, int count) {
	if (!veil || !items || count <= 0) {
		return;
	}
	if (count > POPOVER_MAX_ITEMS) {
		count = POPOVER_MAX_ITEMS;
	}

	memcpy(items_copy, items, (size_t)count * sizeof(items[0]));
	items_count = count;

	// Rebuild the rows.
	lv_obj_clean(card);
	for (int i = 0; i < count; i++) {
		dialog_menu_row(card, items[i].label, items[i].checked, item_clicked_cb, (void *)(intptr_t)i);
	}

	// Place the card next to the anchor: below it when there is room, above
	// otherwise; slid horizontally to stay on screen.
	lv_area_t a;
	lv_obj_get_coords(anchor, &a);
	lv_obj_update_layout(card);

	int screen_w = lv_obj_get_width(veil);
	int screen_h = lv_obj_get_height(veil);
	int card_h = lv_obj_get_height(card);
	int card_w = lv_obj_get_width(card);

	int x = a.x1 + (a.x2 - a.x1) / 2 - card_w / 2;
	if (x < POPOVER_MARGIN) {
		x = POPOVER_MARGIN;
	}
	if (x + card_w > screen_w - POPOVER_MARGIN) {
		x = screen_w - POPOVER_MARGIN - card_w;
	}

	int y = a.y2 + POPOVER_MARGIN; // preferred: right under the control
	if (y + card_h > screen_h - POPOVER_MARGIN) {
		y = a.y1 - POPOVER_MARGIN - card_h; // no room: above it
	}
	if (y < POPOVER_MARGIN) {
		y = POPOVER_MARGIN;
	}

	lv_obj_set_pos(card, x, y);
	lv_obj_scroll_to_y(card, 0, LV_ANIM_OFF);

	lv_obj_set_hidden(veil, false);
	lv_obj_move_foreground(veil);
}
