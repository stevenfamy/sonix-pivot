#include "pageflip.h"

#include <string.h>

#include "lvgl/src/core/lv_obj_class_private.h"
#include "lvgl/src/core/lv_obj_private.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/animpark.h"
#include "src/gui/shell/flipmap.h"
#include "src/gui/shell/main_menu.h"
#include "src/gui/shell/metrohome.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/quickpanel.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/topbar.h"
#include "src/system/device/power.h"

// How far a page turns: at the end of it nothing is left to see (flipmap.h).
#define TURN_AWAY 1.36f
#define TURN_DARK 10 // of FLIP_FULL, as a page starts to come in
#define WORD_GROWTH 0.35f
#define STRIP_SLIDE 110 // how far from the right the section names come

// One after the other; which comes next is step_after()'s.
typedef enum {
	STEP_NONE,
	STEP_TURN_OUT,	 // the old page swings away
	STEP_TURN_IN,	 // the new one swings in
	STEP_LEAVE_WORD, // everything but the tapped word goes
	STEP_WORD_AWAY,	 // the word grows and goes as well
	STEP_PAGE_IN,	 // the new page appears
	STEP_WORD_GROW,	 // the word becomes the music page's heading
	STEP_STRIP_IN,	 // the section names slide in
	STEP_LIST_IN,	 // and the rest of that page appears
	STEP_LEAVE_HEAD, // the same backwards: everything but the heading goes
	STEP_HEAD_SHRINK,
	STEP_HOME_IN,
	STEP_FADE, // the quick panel or Home's side panel, by time or by finger
} step_t;

static const int STEP_MS[] = {
	[STEP_TURN_OUT] = 150,	 [STEP_TURN_IN] = 250,	 [STEP_LEAVE_WORD] = 80, [STEP_WORD_AWAY] = 160,
	[STEP_PAGE_IN] = 130,	 [STEP_WORD_GROW] = 240, [STEP_STRIP_IN] = 150,	 [STEP_LIST_IN] = 130,
	[STEP_LEAVE_HEAD] = 100, [STEP_HEAD_SHRINK] = 220, [STEP_HOME_IN] = 100, [STEP_FADE] = 180,
};

static step_t step;
static uint32_t step_start;
static int width, height;

static lv_obj_t *cover;		   // laid over the page; draws the frame of the moment
static float progress;		   // how far that is into the step, 0 to 1
static lv_draw_buf_t *picture; // the page being moved: the old one, then the new
static flip_column_t *columns; // for a turn
static uint16_t *line;		   // one row of the frame

// What has been asked for and not started yet.
static bool requested;
static lv_obj_t *requested_from;
static bool have_word, requested_word;
static pageflip_word_t word;	   // on Home
static pageflip_word_t head;	   // the heading of the page with sections
static int strip_top, strip_bottom; // and the rows of its section names

static lv_obj_t *fade_panel;
static bool fade_requested, fade_opening;
static lv_draw_buf_t *fade_page;
static void (*fade_done)(void);
static int fade_level, fade_from, fade_target; // the target -1 under a finger
static int fade_full;						   // the level of the panel
static int slide_push;						   // 0 for a fade

static bool glass_ready;  // a frame has been shown since the start
static bool glass_player; // and the last one was of the player
static bool glass_signs;  // the status bar was in it
static bool glass_moving; // or of a motion that has been cut short since

static int fade_mix(void) { return fade_level * FLIP_FULL / fade_full; }

static uint16_t *pixels(lv_draw_buf_t *buf) { return (uint16_t *)buf->data; }

static lv_draw_buf_t *new_picture(void) {
	lv_draw_buf_t *buf = lv_draw_buf_create((uint32_t)width, (uint32_t)height, LV_COLOR_FORMAT_RGB565, 0);
	if (buf && buf->header.stride != (uint32_t)width * 2) {
		lv_draw_buf_destroy(buf);
		return NULL;
	}
	return buf;
}

static void free_picture(lv_draw_buf_t **buf) {
	if (*buf) lv_draw_buf_destroy(*buf);
	*buf = NULL;
}

// Takes an object out of the drawing without touching anything else about it:
// it keeps its place, its state and the finger on it.
static void conceal(lv_obj_t *obj, bool on) {
	if (!obj) return;
	if (on) {
		lv_obj_set_style_opa_layered(obj, LV_OPA_TRANSP, 0);
	} else {
		lv_obj_remove_local_style_prop(obj, LV_STYLE_OPA_LAYERED, 0);
	}
}

// The ring is one floating button for every page. On a picture it belongs
// to the page.
static void draw_chevron(uint16_t *on) {
	lv_obj_t *button = back_btn_object();
	if (!button || lv_obj_is_hidden(button)) return;
	lv_obj_update_layout(button);
	lv_draw_buf_t *shot = lv_snapshot_take(button, LV_COLOR_FORMAT_ARGB8888);
	if (!shot) return;
	lv_area_t at;
	lv_obj_get_coords(button, &at);
	int edge = ((int)shot->header.w - lv_area_get_width(&at)) / 2;
	for (int y = 0; y < (int)shot->header.h; y++) {
		const lv_color32_t *row = (const lv_color32_t *)(shot->data + (size_t)y * shot->header.stride);
		int to_y = at.y1 - edge + y;
		if (to_y < 0 || to_y >= height) continue;
		for (int x = 0; x < (int)shot->header.w; x++) {
			int to_x = at.x1 - edge + x;
			if (to_x < 0 || to_x >= width || !row[x].alpha) continue;
			uint16_t *to = on + to_y * width + to_x;
			uint16_t ink = lv_color_to_u16(lv_color_make(row[x].red, row[x].green, row[x].blue));
			flip_mix(to, &ink, to, 1, (row[x].alpha + 4) / 8);
		}
	}
	lv_draw_buf_destroy(shot);
}

// What is on the glass, without the signs of the status bar: those stay where
// they are over every frame, and would be there twice. What the page has behind
// them is not known; the row goes on as it was up to them.
static bool copy_glass(lv_draw_buf_t *into) {
	if (!display_copy_frame(pixels(into), width, height)) return false;
	lv_area_t signs;
	if (!glass_signs || !topbar_signs(&signs) || signs.x1 < 1) return true;
	for (int y = LV_MAX(signs.y1, 0); y <= LV_MIN(signs.y2, height - 1); y++) {
		uint16_t *row = pixels(into) + y * width;
		for (int x = signs.x1; x <= LV_MIN(signs.x2, width - 1); x++) row[x] = row[signs.x1 - 1];
	}
	return true;
}

// The page as it is now, whether or not it can be seen.
static bool take_page(lv_draw_buf_t *into) {
	lv_obj_t *page = player_sheet_is_open() ? player_screen : lv_screen_active();
	if (cover) lv_obj_set_hidden(cover, true);
	// Titles and spinners are parked out of sight; here they must look awake.
	animpark_wake(page);
	bool taken = lv_snapshot_take_to_draw_buf(page, LV_COLOR_FORMAT_RGB565, into) == LV_RESULT_OK &&
				 (int)into->header.w == width && (int)into->header.h == height;
	if (cover) lv_obj_set_hidden(cover, false);
	if (taken) draw_chevron(pixels(into));
	return taken;
}

// ---------------------------------------------------------------------------
// the frames
// ---------------------------------------------------------------------------

// Row by row, straight into what LVGL is drawing on: on the R1 that is the page
// of the display that is out of sight. By way of `line`, because that memory is
// slow to reach and a loop's many small writes are quicker in the cache.

// The picture at `level`, but for `keep` and the rows from `row1` to `row2`,
// which stay as they are.
static void row_all_but(int y, const lv_area_t *keep, int row1, int row2, int level) {
	const uint16_t *src = pixels(picture) + y * width;
	if (y >= row1 && y < row2) level = FLIP_FULL;
	if (y < keep->y1 || y > keep->y2) {
		flip_shade(src, line, width, level);
		return;
	}
	int after = keep->x2 + 1;
	flip_shade(src, line, keep->x1, level);
	flip_shade(src + keep->x1, line + keep->x1, after - keep->x1, FLIP_FULL);
	flip_shade(src + after, line + after, width - after, level);
}

// One of the words of the picture, alone on black.
static void row_word(int y, const pageflip_word_t *from, float to_x, float to_y, float scale, int level) {
	flip_rect_t part = {from->area.x1, from->area.y1, lv_area_get_width(&from->area), lv_area_get_height(&from->area)};
	memset(line, 0, (size_t)width * sizeof(*line));
	flip_scale_row(pixels(picture), line, width, y, part, to_x + (float)(part.x - from->x) * scale,
				   to_y + (float)(part.y - from->y) * scale, scale, level);
}

// The heading on its way from the word on Home (0) to its own place (1).
static void row_heading(int y, float k) {
	float small = head.width > 0 ? (float)word.width / (float)head.width : 1;
	row_word(y, &head, (float)word.x + (float)(head.x - word.x) * k, (float)word.y + (float)(head.y - word.y) * k,
			 small + (1 - small) * k, FLIP_FULL);
}

static void row_strip(int y, float k) {
	row_word(y, &head, (float)head.x, (float)head.y, 1, FLIP_FULL);
	if (y >= strip_top && y < strip_bottom) {
		int off = (int)((1 - k) * STRIP_SLIDE);
		flip_shade(pixels(picture) + y * width, line + off, width - off, (int)(k * FLIP_FULL));
	}
}

// The panel's right edge stands at the level, and the page starts there.
static void row_slide(int y) {
	int edge = fade_level;
	int dark = fade_level * FLIP_FULL * PAGEFLIP_SLIDE_DARK / LV_OPA_COVER / fade_full;
	memcpy(line, pixels(picture) + y * width + fade_full - edge, (size_t)edge * sizeof(*line));
	flip_shade(pixels(fade_page) + y * width + edge - edge * slide_push / fade_full, line + edge, width - edge,
			   FLIP_FULL - dark);
}

static void draw_frame(lv_layer_t *layer) {
	const lv_area_t *clip = &layer->_clip_area;
	uint8_t *to = lv_draw_buf_goto_xy(layer->draw_buf, (uint32_t)(clip->x1 - layer->buf_area.x1),
									  (uint32_t)(clip->y1 - layer->buf_area.y1));
	size_t bytes = (size_t)lv_area_get_width(clip) * sizeof(*line);
	float k = progress;
	float settle = 1 - (1 - k) * (1 - k) * (1 - k); // quick at first
	int level = (int)(k * FLIP_FULL), shown = 0;
	const uint16_t *src = pixels(picture);

	if (step == STEP_TURN_OUT) {
		shown = flip_turn_start(columns, width, height, TURN_AWAY * k * k, clip->y1);
		level = FLIP_FULL;
	} else if (step == STEP_TURN_IN) {
		shown = flip_turn_start(columns, width, height, TURN_AWAY * (1 - settle), clip->y1);
		level = TURN_DARK + (int)((float)(FLIP_FULL - TURN_DARK) * settle);
	}
	for (int y = clip->y1; y <= clip->y2; y++, to += layer->draw_buf->header.stride) {
		switch (step) {
		case STEP_TURN_OUT:
		case STEP_TURN_IN:
			flip_turn_row(src, line, width, shown, level, columns);
			break;
		case STEP_LEAVE_WORD:
			row_all_but(y, &word.area, 0, 0, FLIP_FULL - level);
			break;
		case STEP_WORD_AWAY:
			row_word(y, &word, (float)word.x, (float)word.y, 1 + WORD_GROWTH * settle, FLIP_FULL - level);
			break;
		case STEP_PAGE_IN:
			flip_shade(src + y * width, line, width, level);
			break;
		case STEP_WORD_GROW:
			row_heading(y, settle);
			break;
		case STEP_STRIP_IN:
			row_strip(y, settle);
			break;
		case STEP_LIST_IN:
			row_all_but(y, &head.area, strip_top, strip_bottom, level);
			break;
		case STEP_LEAVE_HEAD:
			row_all_but(y, &head.area, 0, 0, FLIP_FULL - level);
			break;
		case STEP_HEAD_SHRINK:
			row_heading(y, 1 - settle);
			break;
		case STEP_HOME_IN:
			row_all_but(y, &word.area, 0, 0, level);
			break;
		case STEP_FADE:
			if (slide_push) {
				row_slide(y);
				break;
			}
			flip_mix(pixels(fade_page) + y * width, src + y * width, line, width, fade_mix());
			break;
		case STEP_NONE:
			return;
		}
		memcpy(to, line + clip->x1, bytes);
	}
}

// A bare object that hides everything under it and draws itself.
static void cover_event_cb(const lv_obj_class_t *class_p, lv_event_t *e) {
	(void)class_p;
	switch (lv_event_get_code(e)) {
	case LV_EVENT_COVER_CHECK: // it covers; the plain object would say it does not
		break;
	case LV_EVENT_DRAW_MAIN:
		draw_frame(lv_event_get_layer(e));
		break;
	case LV_EVENT_DELETE:
		cover = NULL; // with its page, perhaps: nothing is left to draw on
		break;
	default:
		break;
	}
}

static const lv_obj_class_t cover_class = {
	.base_class = &lv_obj_class,
	.event_cb = cover_event_cb,
	.instance_size = sizeof(lv_obj_t),
	.name = "pageflip",
};

// ---------------------------------------------------------------------------
// running
// ---------------------------------------------------------------------------

static void give_up(void) {
	free_picture(&picture);
	lv_free(columns);
	columns = NULL;
	lv_free(line);
	line = NULL;
}

void pageflip_finish(void) {
	if (step == STEP_NONE) return;
	bool fade = step == STEP_FADE;
	glass_moving = true;
	step = STEP_NONE;
	if (cover) lv_obj_delete(cover);
	give_up();
	conceal(player_screen, false);
	conceal(back_btn_object(), false);
	if (fade) {
		conceal(fade_panel, false);
		fade_done();
	}
}

// The step after this one, with the pictures it needs.
static step_t step_after(void) {
	switch (step) {
	case STEP_TURN_OUT:
		return take_page(picture) ? STEP_TURN_IN : STEP_NONE;
	case STEP_LEAVE_WORD:
		if (!pivothead_read(lv_screen_active(), &head, &strip_top, &strip_bottom) || player_sheet_is_open()) {
			return STEP_WORD_AWAY;
		}
		return take_page(picture) ? STEP_WORD_GROW : STEP_NONE;
	case STEP_WORD_AWAY:
		return take_page(picture) ? STEP_PAGE_IN : STEP_NONE;
	case STEP_WORD_GROW:
		return STEP_STRIP_IN;
	case STEP_STRIP_IN:
		return STEP_LIST_IN;
	case STEP_LEAVE_HEAD:
		return STEP_HEAD_SHRINK;
	case STEP_HEAD_SHRINK:
		return take_page(picture) ? STEP_HOME_IN : STEP_NONE;
	default:
		return STEP_NONE;
	}
}

// Where the motion is by now, before every frame.
static void advance(void) {
	if (!cover) {
		pageflip_finish();
		return;
	}
	if (step == STEP_FADE && fade_target < 0) return; // the finger's
	progress = (float)lv_tick_elaps(step_start) / (float)STEP_MS[step];
	if (step == STEP_FADE) {
		float k = progress > 1 ? 1 : progress;
		fade_level = fade_from + (int)((float)(fade_target - fade_from) * (1 - (1 - k) * (1 - k)));
	}
	if (progress >= 1) {
		step_t next = step_after();
		if (next == STEP_NONE) {
			pageflip_finish();
			return;
		}
		step = next;
		step_start = lv_tick_get(); // after the picture, which takes its time
		progress = 0;
	}
}

// Lays the first frame over the page. The picture, or both for a fade, is ready.
static void start(step_t first) {
	lv_obj_t *page = lv_screen_active();
	cover = lv_obj_class_create_obj(&cover_class, page);
	lv_obj_class_init_obj(cover);
	lv_obj_remove_style_all(cover);
	lv_obj_set_floating(cover, true); // no layout and no scrolling moves it
	lv_obj_set_clickable(cover, false);
	lv_obj_set_size(cover, width, height);
	lv_obj_update_layout(page);
	lv_area_t at;
	lv_obj_get_coords(cover, &at);
	lv_obj_set_pos(cover, -at.x1, -at.y1); // over the page's padding too

	conceal(player_screen, true);
	conceal(back_btn_object(), true);
	step = first;
	step_start = lv_tick_get();
	progress = 0;
}

static void begin_page_change(void) {
	lv_obj_t *page = lv_screen_active();
	bool player = player_sheet_is_open();
	if (!copy_glass(picture)) {
		give_up();
		return;
	}
	if (requested_word) {
		start(STEP_LEAVE_WORD);
	} else if (!player && !glass_player && page == main_menu_screen && requested_from &&
			   pivothead_read(requested_from, &head, &strip_top, &strip_bottom) &&
			   pivothead_home(requested_from) && metrohome_word(pivothead_home(requested_from), &word)) {
		start(STEP_LEAVE_HEAD);
	} else {
		start(STEP_TURN_OUT);
	}
}

// The panel goes straight to where it was going, over black if it never got its
// picture of the page.
static void no_fade(void) {
	give_up();
	if (fade_opening) memset(fade_page->data, 0, (size_t)width * (size_t)height * 2);
	fade_done();
}

static void begin_fade(void) {
	// The glass shows one of the two pictures; the other is drawn out of sight.
	lv_draw_buf_t *seen = fade_opening ? fade_page : picture;
	conceal(fade_panel, true); // which may be a part of the page
	bool ready = fade_opening && glass_moving ? take_page(seen) : copy_glass(seen);
	if (ready && fade_opening) {
		conceal(fade_panel, false);
		lv_obj_update_layout(fade_panel);
		ready = lv_snapshot_take_to_draw_buf(fade_panel, LV_COLOR_FORMAT_RGB565, picture) == LV_RESULT_OK;
	} else if (ready) {
		ready = take_page(fade_page);
	}
	if (!ready) {
		conceal(fade_panel, false);
		no_fade();
		return;
	}
	conceal(fade_panel, true);
	fade_from = fade_level;
	start(STEP_FADE);
}

// Nothing has been drawn since the request: the glass still has the old page.
static void refresh_start_cb(lv_event_t *e) {
	(void)e;
	if (step != STEP_NONE) advance();
	if (!requested && !fade_requested) return;
	bool page_change = requested;
	bool panel_away = fade_requested && requested; // with the page it was over
	requested = false;
	fade_requested = false;
	if (panel_away) fade_done();

	picture = new_picture();
	columns = lv_malloc((size_t)width * sizeof(*columns));
	line = lv_malloc((size_t)width * sizeof(*line));
	if (!picture || !columns || !line) {
		page_change ? give_up() : no_fade();
		return;
	}
	page_change ? begin_page_change() : begin_fade();
}

static void refresh_done_cb(lv_event_t *e) {
	(void)e;
	glass_ready = true;
	glass_moving = false;
	glass_player = player_sheet_is_open();
	glass_signs = !topbar_is_hidden();
	// And on to the next frame, as soon as the display has taken this one.
	if (step != STEP_NONE && cover && !(step == STEP_FADE && fade_target < 0)) lv_obj_invalidate(cover);
}

static bool able(void) {
	static bool listening;
	lv_display_t *display = lv_display_get_default();
	if (!listening) {
		listening = true;
		lv_display_add_event_cb(display, refresh_start_cb, LV_EVENT_REFR_START, NULL);
		lv_display_add_event_cb(display, refresh_done_cb, LV_EVENT_REFR_READY, NULL);
		theme_register_refresh(pageflip_finish);
	}
	width = lv_display_get_horizontal_resolution(NULL);
	height = lv_display_get_vertical_resolution(NULL);
	return glass_ready && width < height &&
		   lv_display_get_color_format(display) == LV_COLOR_FORMAT_RGB565 && power_screen_is_on();
}

bool pageflip_possible(void) { return able() && !quickpanel_is_open(); }

bool pageflip_request(lv_obj_t *from) {
	pageflip_finish();
	if (!pageflip_possible()) return false;
	if (!requested) {
		requested = true;
		requested_from = from;
		requested_word = have_word;
	}
	lv_obj_invalidate(lv_screen_active()); // so that there is a refresh
	return true;
}

void pageflip_drop(void) { requested = false; }

bool pageflip_word_read(lv_obj_t *label, int top, pageflip_word_t *out) {
	lv_obj_update_layout(label);
	lv_area_t at;
	lv_obj_get_coords(label, &at);
	lv_point_t size;
	lv_text_get_size(&size, lv_label_get_text(label), lv_obj_get_style_text_font(label, 0), 0, 0, LV_COORD_MAX,
					 LV_TEXT_FLAG_NONE);
	out->x = at.x1;
	out->y = at.y1;
	out->width = size.x;
	if (at.x2 > at.x1 + size.x - 1) at.x2 = at.x1 + size.x - 1;
	out->area.x1 = LV_MAX(at.x1, 0);
	out->area.y1 = LV_MAX(at.y1, top);
	out->area.x2 = LV_MIN(at.x2, lv_display_get_horizontal_resolution(NULL) - 1);
	out->area.y2 = LV_MIN(at.y2, lv_display_get_vertical_resolution(NULL) - 1);
	return out->area.x1 <= out->area.x2 && out->area.y1 <= out->area.y2;
}

void pageflip_from_word(const pageflip_word_t *from) {
	have_word = from != NULL;
	if (from) word = *from;
}

static bool request_fade(lv_obj_t *panel, int full, int push, bool opening, lv_draw_buf_t *page, void (*done)(void)) {
	if ((fade_requested || step == STEP_FADE) && fade_panel == panel) return true; // on its way already: it turns round
	if (fade_requested) return false;
	pageflip_finish();
	if (!able() || !page) return false;
	fade_requested = true;
	fade_panel = panel;
	fade_opening = opening;
	fade_page = page;
	fade_done = done;
	fade_full = full;
	slide_push = push;
	fade_level = opening ? 0 : full;
	fade_target = -1;
	lv_obj_invalidate(panel);
	return true;
}

bool pageflip_fade(lv_obj_t *panel, bool opening, lv_draw_buf_t *page, void (*done)(void)) {
	return request_fade(panel, PAGEFLIP_FADE_FULL, 0, opening, page, done);
}

bool pageflip_slide(lv_obj_t *panel, int travel, int push, bool opening, lv_draw_buf_t *page, void (*done)(void)) {
	return request_fade(panel, travel, push, opening, page, done);
}

void pageflip_fade_to(int level) {
	if (!fade_full) return; // no fade has been asked for yet: the first had no memory
	int before = slide_push ? fade_level : fade_mix();
	fade_level = level < 0 ? 0 : level > fade_full ? fade_full : level;
	fade_target = -1;
	// This comes with every reading of the finger, whether or not it moved.
	if (step == STEP_FADE && cover && (slide_push ? fade_level : fade_mix()) != before) lv_obj_invalidate(cover);
}

void pageflip_fade_run(bool in) {
	fade_target = in ? fade_full : 0;
	fade_from = fade_level;
	step_start = lv_tick_get();
	if (step == STEP_FADE && cover) lv_obj_invalidate(cover);
}
