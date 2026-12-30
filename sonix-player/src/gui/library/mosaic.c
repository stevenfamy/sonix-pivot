#include "mosaic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/gui/nowplaying/coverloader.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/theme.h"
#include "src/system/library/library.h"

#define SLEEVES 4

typedef struct {
	int size, slot;
	char playlist[256];
	bool asked;		   // the playlist has been read
	unsigned shown;	   // which sleeves those are, to tell a change
	unsigned awaited;  // a bit for each still to come
	lv_obj_t *cells[SLEEVES];
	cover_image_t covers[SLEEVES];
} mosaic_t;

static void drop(mosaic_t *m) {
	for (int i = 0; i < SLEEVES; i++) {
		if (m->awaited & (1u << i)) {
			coverloader_release(m->slot + i);
		}
		lv_image_set_src(m->cells[i], NULL); // before the pixels go
		cover_free(&m->covers[i]);
	}
	m->awaited = 0;
}

static void deleted_cb(lv_event_t *e) {
	mosaic_t *m = lv_event_get_user_data(e);
	drop(m); // its cells are deleted after it
	free(m);
}

lv_obj_t *mosaic_create(lv_obj_t *parent, int size, const char *playlist, int slot) {
	mosaic_t *m = calloc(1, sizeof(*m));
	if (!m) {
		return NULL;
	}
	m->size = size;
	m->slot = slot;
	snprintf(m->playlist, sizeof(m->playlist), "%s", playlist);

	// The glyph on a plain square until the sleeves come, and for good where
	// there are none.
	lv_obj_t *box = lv_image_create(parent);
	lv_obj_set_size(box, size, size);
	lv_obj_add_style(box, &theme_style_tile, 0);
	lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
	lv_obj_add_style(box, &theme_style_icon, 0);
	lv_obj_set_style_image_recolor_opa(box, LV_OPA_COVER, 0);
	lv_image_set_inner_align(box, LV_IMAGE_ALIGN_CENTER);
	lv_image_set_src(box, &icon_list_music);
	for (int i = 0; i < SLEEVES; i++) {
		m->cells[i] = lv_image_create(box);
		lv_obj_set_pos(m->cells[i], i % 2 * (size / 2), i / 2 * (size / 2));
	}
	lv_obj_set_user_data(box, m);
	lv_obj_add_event_cb(box, deleted_cb, LV_EVENT_DELETE, m);
	return box;
}

static void ask(mosaic_t *m) {
	char paths[SLEEVES][512];
	int count = library_playlist_sleeves(m->playlist, paths, SLEEVES);
	if (count < SLEEVES && count > 1) {
		count = 1;
	}
	unsigned sum = 2166136261u; // FNV-1a
	for (int i = 0; i < count; i++) {
		for (const char *c = paths[i]; *c; c++) {
			sum = (sum ^ (unsigned char)*c) * 16777619u;
		}
	}
	m->asked = true;
	if (sum == m->shown) {
		return;
	}
	drop(m);
	m->shown = sum;
	for (int i = 0; i < count; i++) {
		coverloader_request(m->slot + i, paths[i], count == 1 ? m->size : m->size / 2);
		m->awaited |= 1u << i;
	}
}

bool mosaic_poll(lv_obj_t *mosaic) {
	mosaic_t *m = lv_obj_get_user_data(mosaic);
	if (!m->asked) {
		ask(m);
	}
	for (int i = 0; i < SLEEVES; i++) {
		bool finished = false;
		if (!(m->awaited & (1u << i))) {
			continue;
		}
		if (coverloader_take(m->slot + i, &m->covers[i], &finished)) {
			m->covers[i].dsc.data = m->covers[i].pixels;
			lv_image_set_src(m->cells[i], &m->covers[i].dsc);
		}
		if (finished) {
			m->awaited &= ~(1u << i);
		}
	}
	return m->awaited != 0;
}

void mosaic_refresh(lv_obj_t *mosaic, const char *playlist) {
	mosaic_t *m = lv_obj_get_user_data(mosaic);
	snprintf(m->playlist, sizeof(m->playlist), "%s", playlist);
	m->asked = false;
}
