#include "cassette.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl/src/misc/lv_area_private.h"

#include "src/gui/fonts/fonts.h"
#include "src/gui/nowplaying/player.h"
#include "src/gui/shell/corners.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/topbar.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"
#include "src/system/playback/device_state.h"

#define FRAME_MS (2 * LV_DEF_REFR_PERIOD)
#define CONTROL_HIT_PADDING 16
#define CONTROLS_MS 2500
#define CONTROLS_FADE_MS 250
#define TWO_PI 6.28318530718f
#define CASSETTE_TEETH 6
#define CASSETTE_ROTOR_FRAMES (360 / CASSETTE_TEETH)

static lv_obj_t *screen;
static lv_obj_t *close_button;
static lv_obj_t *settings_button;
static lv_obj_t *settings_screen;
static lv_timer_t *timer;
static uint32_t controls_at;

typedef struct {
	const char *label;
	const char *key;
	bool enabled;
} cassette_option_t;

static cassette_option_t cassette_blur = {"cassette_blur", "cassette_blur_cover", true};
static cassette_option_t cassette_hide_text = {"cassette_hide_text", "cassette_hide_label_text", false};

static lv_obj_t *cassette, *cassette_label, *cassette_art, *cassette_paper_shadow;
static lv_obj_t *cassette_text_group, *cassette_title, *cassette_artist, *cassette_title_shadow, *cassette_artist_shadow;
static lv_obj_t *cassette_cutout, *cassette_window, *cassette_reels[2];
static cover_image_t cassette_cover;
static unsigned cassette_art_revision = (unsigned)-1;
static uint32_t cassette_read_at;
static bool cassette_live_playing;
static uint32_t cassette_reel_at;
static bool cassette_spinning;
static uint32_t cassette_phase; // 1/10000 degree
static uint16_t cassette_angle;  // 1/10 degree, as used by LVGL
typedef struct {
	lv_image_dsc_t mask;
	lv_area_t teeth[CASSETTE_TEETH];
} cassette_rotor_frame_t;

static cassette_rotor_frame_t cassette_rotor_frames[CASSETTE_ROTOR_FRAMES];
static uint8_t *cassette_rotor_pixels;
static int cassette_tape_radius[2];
static int cassette_tape_core, cassette_tape_full;
static bool settings_dirty;

static unsigned rgb565(unsigned r, unsigned g, unsigned b) {
	return (r << 11) | (g << 5) | b;
}

static lv_obj_t *cassette_box(lv_obj_t *parent, int x, int y, int w, int h, int radius,
							 uint32_t fill, uint32_t edge) {
	lv_obj_t *box = lv_obj_create(parent);
	lv_obj_remove_style_all(box);
	lv_obj_set_pos(box, x, y);
	lv_obj_set_size(box, w, h);
	lv_obj_set_style_radius(box, radius, 0);
	lv_obj_set_style_bg_color(box, lv_color_hex(fill), 0);
	lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
	lv_obj_set_style_border_color(box, lv_color_hex(edge), 0);
	lv_obj_set_style_border_width(box, 1, 0);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_clickable(box, false);
	return box;
}

static void cassette_disc(lv_layer_t *layer, int x, int y, int radius, uint32_t color) {
	lv_draw_rect_dsc_t d;
	lv_draw_rect_dsc_init(&d);
	d.bg_color = lv_color_hex(color);
	d.radius = LV_RADIUS_CIRCLE;
	lv_area_t area = {x - radius, y - radius, x + radius, y + radius};
	lv_draw_rect(layer, &d, &area);
}

static void cassette_draw_rotor(lv_layer_t *layer, const lv_obj_t *obj, int x, int y) {
	if (!cassette_rotor_pixels) {
		return;
	}
	int angle = (cassette_angle + (obj == cassette_reels[1] ? 256 : 0) + 5) / 10 % 360;
	const cassette_rotor_frame_t *frame = &cassette_rotor_frames[angle % CASSETTE_ROTOR_FRAMES];
	int radius = frame->mask.header.w / 2;
	lv_area_t hub = {x - radius, y - radius, x + radius, y + radius};
	lv_draw_image_dsc_t draw;
	lv_draw_image_dsc_init(&draw);
	draw.src = &frame->mask;
	draw.recolor = lv_color_hex(0xded1b5);
	lv_draw_image(layer, &draw, &hub);

	// The marked tooth follows the full revolution while the common masks
	// repeat every sixty degrees.
	lv_area_t mark = frame->teeth[angle / CASSETTE_ROTOR_FRAMES];
	lv_area_move(&mark, x, y);
	lv_area_t clip = layer->_clip_area;
	if (lv_area_intersect(&layer->_clip_area, &clip, &mark)) {
		draw.recolor = lv_color_hex(0xa0977b);
		lv_draw_image(layer, &draw, &hub);
	}
	layer->_clip_area = clip;
}

static void cassette_reel_draw(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_target(e);
	lv_area_t a;
	lv_obj_get_coords(obj, &a);
	lv_layer_t *layer = lv_event_get_layer(e);
	int r = (lv_area_get_width(&a) - 1) / 2;
	int x = a.x1 + r, y = a.y1 + r;
	cassette_disc(layer, x, y, r, 0x46505a);
	cassette_disc(layer, x, y, r - 2, 0x07090d);
	cassette_disc(layer, x, y, r - 5, 0x70674f);
	cassette_disc(layer, x, y, r - 8, 0xcfc4a3);
	cassette_disc(layer, x, y, r - 15, 0x191d24);
	cassette_disc(layer, x, y, r - 20, 0x252931);
	cassette_draw_rotor(layer, obj, x, y);
}

// The six teeth repeat every sixty degrees. Supersample each pose once so a
// refresh only has to blend two fixed-size masks and their small accent clips.
static void cassette_make_rotor(int reel_radius) {
	if (cassette_rotor_pixels) {
		return;
	}
	int radius = reel_radius - 10;
	int size = 2 * radius + 1;
	int stride = (size + 3) & ~3;
	size_t plane = (size_t)stride * size;
	cassette_rotor_pixels = calloc(CASSETTE_ROTOR_FRAMES, plane);
	if (!cassette_rotor_pixels) {
		return;
	}
	float half_width = LV_MAX(5, reel_radius / 5) * .5f;
	float inner = reel_radius - 22;
	float outer = reel_radius - 12;
	float middle = (outer + inner) * .5f;
	for (int phase = 0; phase < CASSETTE_ROTOR_FRAMES; phase++) {
		cassette_rotor_frame_t *frame = &cassette_rotor_frames[phase];
		uint8_t *pixels = cassette_rotor_pixels + (size_t)phase * plane;
		frame->mask = (lv_image_dsc_t){
			.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_A8,
					   .w = size, .h = size, .stride = stride},
			.data_size = (uint32_t)plane,
			.data = pixels,
		};
		for (int tooth = 0; tooth < CASSETTE_TEETH; tooth++) {
			float angle = (phase + tooth * CASSETTE_ROTOR_FRAMES) * (TWO_PI / 360);
			float dx = cosf(angle), dy = sinf(angle);
			float cx = middle * dx, cy = middle * dy;
			float hx = fabsf(dx) * (outer - inner) * .5f + fabsf(dy) * half_width + 1;
			float hy = fabsf(dy) * (outer - inner) * .5f + fabsf(dx) * half_width + 1;
			lv_area_t bounds = {
				LV_MAX(-radius, (int)floorf(cx - hx)), LV_MAX(-radius, (int)floorf(cy - hy)),
				LV_MIN(radius, (int)ceilf(cx + hx)), LV_MIN(radius, (int)ceilf(cy + hy)),
			};
			frame->teeth[tooth] = bounds;
			for (int y = bounds.y1; y <= bounds.y2; y++) {
				for (int x = bounds.x1; x <= bounds.x2; x++) {
					int coverage = 0;
					for (int sy = 0; sy < 2; sy++) {
						for (int sx = 0; sx < 2; sx++) {
							float px = x + (sx ? .25f : -.25f);
							float py = y + (sy ? .25f : -.25f);
							float radial = px * dx + py * dy;
							float across = px * dy - py * dx;
							coverage += radial >= inner && radial <= outer && fabsf(across) < half_width;
						}
					}
					pixels[(size_t)(y + radius) * stride + x + radius] = coverage * 255 / 4;
				}
			}
		}
	}
}

static void cassette_pack(lv_layer_t *layer, int x, int y, int radius, int nearest) {
	static const uint32_t tape[] = {0x593e32, 0x392922, 0x4e362b, 0x3a2b24, 0x452f27};
	if (radius >= nearest) {
		// Only the parts of these concentric layers inside the glass are drawn.
		for (int band = radius; band >= nearest; band -= 3) {
			cassette_disc(layer, x, y, band, tape[(radius - band) / 3 % 5]);
		}
	}
}

static void cassette_tape_draw(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_target(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t glass;
	lv_obj_get_coords(obj, &glass);
	lv_area_increase(&glass, -3, -3);
	lv_area_t original = layer->_clip_area;
	if (!lv_area_intersect(&layer->_clip_area, &original, &glass)) {
		layer->_clip_area = original;
		return;
	}

	for (int side = 0; side < 2; side++) {
		lv_area_t reel;
		lv_obj_get_coords(cassette_reels[side], &reel);
		int x = (reel.x1 + reel.x2) / 2, y = (reel.y1 + reel.y2) / 2;
		int nearest = side ? x - glass.x2 : glass.x1 - x;
		cassette_pack(layer, x, y, cassette_tape_radius[side], nearest);
	}
	layer->_clip_area = original;
}

static void cassette_line(lv_layer_t *layer, lv_point_precise_t a, lv_point_precise_t b,
						  int width, uint32_t color, lv_opa_t opa) {
	lv_draw_line_dsc_t d;
	lv_draw_line_dsc_init(&d);
	d.p1 = a;
	d.p2 = b;
	d.width = width;
	d.color = lv_color_hex(color);
	d.opa = opa;
	lv_draw_line(layer, &d);
}

static void cassette_rim(lv_obj_t *parent, int x, int y, int w, int h, int radius,
						 uint32_t color, lv_opa_t opa) {
	lv_obj_t *rim = cassette_box(parent, x, y, w, h, radius, 0, color);
	lv_obj_set_style_bg_opa(rim, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_opa(rim, opa, 0);
}

static void cassette_shell_draw(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_target(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	lv_area_t shell;
	lv_obj_get_coords(obj, &shell);

	// The clear outer case exposes the tape packs where the sticker ends.
	for (int side = 0; side < 2; side++) {
		lv_area_t reel;
		lv_obj_get_coords(cassette_reels[side], &reel);
		int x = (reel.x1 + reel.x2) / 2, y = (reel.y1 + reel.y2) / 2;
		int r = cassette_tape_radius[side];
		if (r > 4) {
			cassette_disc(layer, x, y, r + 2, 0x5b605b);
			cassette_disc(layer, x, y, r, 0x302721);
			cassette_disc(layer, x, y, r - 2, 0x211e1c);
			cassette_disc(layer, x, y, r - 9, 0x2a2521);
			cassette_disc(layer, x, y, r - 13, 0x211f1e);
		}
	}

	int w = lv_area_get_width(&shell), h = lv_area_get_height(&shell);
	int y = shell.y1 + h * 78 / 100;
	cassette_line(layer, (lv_point_precise_t){shell.x1 + w / 14, y},
				  (lv_point_precise_t){shell.x2 - w / 14, y}, 2, 0xaeb9b3, LV_OPA_30);
	y += 5;
	cassette_line(layer, (lv_point_precise_t){shell.x1 + w / 14, y},
				  (lv_point_precise_t){shell.x2 - w / 14, y}, 1, 0xaeb9b3, LV_OPA_20);
}

static void cassette_base_draw(lv_event_t *e) {
	lv_area_t area;
	lv_obj_get_coords(lv_event_get_target(e), &area);
	lv_layer_t *layer = lv_event_get_layer(e);
	int slant = lv_area_get_height(&area) * 36 / 100;
	lv_point_precise_t top_l = {area.x1 + slant, area.y1 + 1};
	lv_point_precise_t top_r = {area.x2 - slant, area.y1 + 1};
	lv_point_precise_t bottom_l = {area.x1 + 1, area.y2 - 1};
	lv_point_precise_t bottom_r = {area.x2 - 1, area.y2 - 1};
	// Draw each band once so the clear plastic has even opacity across
	// the face. The molded outline follows the exact angle of the sides.
	lv_draw_rect_dsc_t fill;
	lv_draw_rect_dsc_init(&fill);
	fill.bg_color = lv_color_hex(0x353c3b);
	fill.bg_opa = LV_OPA_60;
	for (int y = area.y1 + 1; y < area.y2; y += 3) {
		int inset = slant * (area.y2 - 1 - y) / (area.y2 - area.y1 - 2);
		lv_area_t band = {area.x1 + 1 + inset, y, area.x2 - 1 - inset, LV_MIN(y + 2, area.y2 - 1)};
		lv_draw_rect(layer, &fill, &band);
	}
	cassette_line(layer, top_l, top_r, 2, 0xb0b8af, LV_OPA_60);
	cassette_line(layer, top_l, bottom_l, 2, 0x99a6a0, LV_OPA_60);
	cassette_line(layer, top_r, bottom_r, 2, 0x99a6a0, LV_OPA_50);
	cassette_line(layer, bottom_l, bottom_r, 2, 0x586461, LV_OPA_70);
}

#define CASSETTE_LABEL_INSET 26

static lv_obj_t *cassette_text(lv_obj_t *label, const lv_font_t *font, uint32_t color) {
	lv_obj_t *text = lv_label_create(label);
	lv_obj_set_width(text, lv_pct(100));
	lv_obj_set_style_pad_hor(text, CASSETTE_LABEL_INSET, 0);
	lv_obj_set_style_text_font(text, font, 0);
	lv_obj_set_style_text_color(text, lv_color_hex(color), 0);
	lv_label_set_long_mode(text, LV_LABEL_LONG_DOT);
	lv_label_set_text(text, "");
	return text;
}

static void cassette_label_layout(const char *title, const char *artist) {
	lv_obj_update_layout(cassette_label);
	int available = lv_obj_get_y(cassette_cutout);
	int label_w = lv_obj_get_width(cassette_art);
	const lv_font_t *title_face = lv_obj_get_style_text_font(cassette_title, 0);
	const lv_font_t *artist_face = lv_obj_get_style_text_font(cassette_artist, 0);
	int title_line = lv_font_get_line_height(title_face);
	int artist_line = artist[0] ? lv_font_get_line_height(artist_face) : 0;
	int gap = artist_line ? 5 : 0;
	lv_point_t natural;
	lv_text_get_size(&natural, title, title_face, 0, 0,
					 LV_MAX(1, label_w - 2 * CASSETTE_LABEL_INSET), LV_TEXT_FLAG_NONE);
	int title_h = title_line;
	if (natural.y > title_line && available >= 2 * title_line + artist_line + gap + 10) {
		title_h += title_line;
	}
	int top = (available - title_h - artist_line - gap) / 2;
	lv_obj_set_y(cassette_title, top + 7);
	lv_obj_set_y(cassette_title_shadow, top + 9);
	lv_obj_set_height(cassette_title, title_h);
	lv_obj_set_height(cassette_title_shadow, title_h);
	int artist_top = top + title_h + gap;
	lv_obj_set_y(cassette_artist, artist_top);
	lv_obj_set_y(cassette_artist_shadow, artist_top + 2);
	lv_obj_set_height(cassette_artist, artist_line);
	lv_obj_set_height(cassette_artist_shadow, artist_line);
}

static void cassette_screw_draw(lv_event_t *e) {
	lv_area_t head;
	lv_obj_get_coords(lv_event_get_target(e), &head);
	lv_layer_t *layer = lv_event_get_layer(e);
	int d = lv_area_get_width(&head);
	int arm = (d / 2) & ~1;
	int thickness = d >= 20 ? 4 : 2;
	int start = (d - arm) / 2, middle = (d - thickness) / 2;

	lv_area_t horizontal = {head.x1 + start, head.y1 + middle,
							head.x2 - start, head.y2 - middle};
	lv_area_t vertical = {head.x1 + middle, head.y1 + start,
						  head.x2 - middle, head.y2 - start};
	lv_draw_rect_dsc_t slot;
	lv_draw_rect_dsc_init(&slot);
	slot.bg_color = lv_color_hex(0x25292a);
	lv_draw_rect(layer, &slot, &horizontal);
	lv_draw_rect(layer, &slot, &vertical);
}

static void cassette_screw(lv_obj_t *parent, int x, int y, int d) {
	lv_obj_t *screw = cassette_box(parent, x, y, d, d, LV_RADIUS_CIRCLE, 0xa59a83, 0x333b3d);
	lv_obj_set_style_bg_grad_color(screw, lv_color_hex(0x65645c), 0);
	lv_obj_set_style_bg_grad_dir(screw, LV_GRAD_DIR_VER, 0);
	lv_obj_add_event_cb(screw, cassette_screw_draw, LV_EVENT_DRAW_MAIN_END, NULL);
}

static lv_obj_t *cassette_sticker_image(lv_obj_t *parent, int w, int h) {
	lv_obj_t *art = lv_image_create(parent);
	lv_obj_set_size(art, w, h);
	lv_image_set_inner_align(art, LV_IMAGE_ALIGN_STRETCH);
	lv_obj_set_clickable(art, false);
	return art;
}

static void cassette_shell_gradient(lv_obj_t *shell, int height) {
	// A wider tile keeps the same 4px dither and reduces the number of
	// image regions LVGL visits when repainting a reel or tape pack.
	enum { TILE_WIDTH = 64 };
	static lv_image_dsc_t gradient;
	uint16_t *tile = malloc((size_t)TILE_WIDTH * height * sizeof(*tile));
	if (!tile) {
		lv_obj_set_style_bg_grad_color(shell, lv_color_hex(0x111618), 0);
		lv_obj_set_style_bg_grad_dir(shell, LV_GRAD_DIR_VER, 0);
		return;
	}
	static const int8_t dither[4][4] = {
		{-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2},
	};
	for (int y = 0; y < height; y++) {
		int r = 50 - 33 * y / (height - 1);
		int g = 59 - 37 * y / (height - 1);
		int b = 59 - 35 * y / (height - 1);
		for (int x = 0; x < TILE_WIDTH; x++) {
			int noise = dither[y & 3][x & 3];
			tile[y * TILE_WIDTH + x] = (uint16_t)rgb565((r + noise) >> 3, (g + noise / 2) >> 2,
													 (b + noise) >> 3);
		}
	}
	gradient = (lv_image_dsc_t){
		.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565,
				   .w = TILE_WIDTH, .h = height, .stride = TILE_WIDTH * 2},
		.data_size = (uint32_t)(TILE_WIDTH * height * sizeof(*tile)),
		.data = (const uint8_t *)tile,
	};
	lv_obj_set_style_bg_image_src(shell, &gradient, 0);
	lv_obj_set_style_bg_image_tiled(shell, true, 0);
}

static void cassette_build(gui_config_t *cfg) {
	int w = cfg->screen_height, h = cfg->screen_width;
	cassette = cassette_box(screen, 1, 1, w - 2, h - 2, h / 26, 0x323b3b, 0x9baba7);
	cassette_shell_gradient(cassette, h - 2);
	lv_obj_set_style_border_width(cassette, 2, 0);
	lv_obj_add_event_cb(cassette, cassette_shell_draw, LV_EVENT_DRAW_MAIN_END, NULL);
	cassette_rim(cassette, 3, 3, w - 12, h - 12, h / 29, 0xd3ded6, LV_OPA_70);
	cassette_rim(cassette, 8, 8, w - 22, h - 22, h / 34, 0x82a199, LV_OPA_40);
	cassette_rim(cassette, 14, 12, w - 34, h - 30, h / 41, 0x839590, LV_OPA_30);

	int label_x = w * 7 / 100, label_y = h * 9 / 100;
	int label_w = w - 2 * label_x, label_h = h * 61 / 100;
	cassette_label = cassette_box(cassette, label_x - 3, label_y - 3, label_w + 2, label_h + 4, 0, 0, 0);
	lv_obj_set_style_bg_opa(cassette_label, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(cassette_label, 0, 0);
	cassette_paper_shadow = cassette_sticker_image(cassette_label, label_w, label_h);
	lv_obj_set_pos(cassette_paper_shadow, 1, 3);
	lv_obj_set_style_image_recolor(cassette_paper_shadow, lv_color_black(), 0);
	lv_obj_set_style_image_recolor_opa(cassette_paper_shadow, LV_OPA_COVER, 0);
	lv_obj_set_style_image_opa(cassette_paper_shadow, LV_OPA_50, 0);
	cassette_art = cassette_sticker_image(cassette_label, label_w, label_h);

	cassette_text_group = cassette_box(cassette_label, 0, 0, label_w, label_h, 0, 0, 0);
	lv_obj_set_style_bg_opa(cassette_text_group, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(cassette_text_group, 0, 0);
	const lv_font_t *title_face = fonts_cassette_label(true);
	const lv_font_t *artist_face = fonts_cassette_label(false);
	cassette_title_shadow = cassette_text(cassette_text_group, title_face, 0x080706);
	cassette_artist_shadow = cassette_text(cassette_text_group, artist_face, 0x080706);
	lv_obj_set_x(cassette_title_shadow, 2);
	lv_obj_set_x(cassette_artist_shadow, 2);
	lv_obj_set_style_text_opa(cassette_title_shadow, LV_OPA_60, 0);
	lv_obj_set_style_text_opa(cassette_artist_shadow, LV_OPA_60, 0);
	cassette_title = cassette_text(cassette_text_group, title_face, 0xfff1d2);
	cassette_artist = cassette_text(cassette_text_group, artist_face, 0xe5d3b5);

	int cut_w = w * 58 / 100, cut_h = h * 28 / 100, cut_y = h * 22 / 100;
	cassette_cutout = cassette_box(cassette_label, (label_w - cut_w) / 2 - 1, cut_y,
								   cut_w, cut_h, cut_h / 2, 0x1b2020, 0x838d84);
	lv_obj_set_style_border_width(cassette_cutout, 2, 0);
	lv_obj_set_style_bg_grad_color(cassette_cutout, lv_color_hex(0x121517), 0);
	lv_obj_set_style_bg_grad_dir(cassette_cutout, LV_GRAD_DIR_VER, 0);
	int reel_d = cut_h * 77 / 100;
	int glass_w = w * 22 / 100, glass_h = cut_h * 68 / 100;
	cassette_window = cassette_box(cassette_cutout, (cut_w - glass_w) / 2 - 2, (cut_h - glass_h) / 2 - 2,
								   glass_w, glass_h, 5, 0x0d1015, 0x7f8084);
	lv_obj_set_style_border_width(cassette_window, 2, 0);
	lv_obj_add_event_cb(cassette_window, cassette_tape_draw, LV_EVENT_DRAW_MAIN_END, NULL);

	int reel_margin = (cut_h - reel_d) / 2;
	cassette_tape_core = reel_d / 2;
	cassette_tape_full = (cut_w - glass_w - reel_d) / 2 - reel_margin + glass_w * 72 / 100;
	for (int side = 0; side < 2; side++) {
		int x = side ? cut_w - reel_margin - reel_d - 4 : reel_margin;
		cassette_reels[side] = cassette_box(cassette_cutout, x, reel_margin - 2, reel_d, reel_d,
										  LV_RADIUS_CIRCLE, 0x080a0c, 0x353a42);
		lv_obj_add_event_cb(cassette_reels[side], cassette_reel_draw, LV_EVENT_DRAW_MAIN_END, NULL);
	}

	int base_w = w * 69 / 100, base_h = h * 23 / 100;
	lv_obj_t *base = cassette_box(cassette, (w - base_w) / 2 - 3, h - base_h - 13, base_w, base_h, 0, 0, 0);
	lv_obj_set_style_bg_opa(base, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(base, 0, 0);
	lv_obj_add_event_cb(base, cassette_base_draw, LV_EVENT_DRAW_MAIN_END, NULL);
	cassette_screw(base, base_w / 2 - 10, base_h / 9, 18);
	for (int side = 0; side < 2; side++) {
		int x = side ? w - 45 : 18;
		cassette_rim(cassette, x - 4, 12, 30, 30, 15, 0xd5dacf, LV_OPA_50);
		cassette_rim(cassette, x - 4, h - 49, 30, 30, 15, 0xd5dacf, LV_OPA_50);
		cassette_screw(cassette, x, 16, 22);
		cassette_screw(cassette, x, h - 45, 22);
		int hole_x = side ? base_w * 84 / 100 : base_w * 16 / 100 - 12;
		cassette_box(base, hole_x, base_h * 57 / 100, 25, 24, 12, 0x070809, 0x3a3d44);
	}
}

static void cassette_release_art(void) {
	lv_image_set_src(cassette_art, NULL);
	lv_image_set_src(cassette_paper_shadow, NULL);
	cover_free(&cassette_cover);
	cassette_art_revision = (unsigned)-1;
}

static lv_area_t cassette_reel_area(int side, int radius) {
	lv_area_t reel;
	lv_obj_get_coords(cassette_reels[side], &reel);
	int x = (reel.x1 + reel.x2) / 2;
	int y = (reel.y1 + reel.y2) / 2;
	return (lv_area_t){x - radius, y - radius, x + radius, y + radius};
}

static void cassette_wind(float progress) {
	int core_area = cassette_tape_core * cassette_tape_core;
	int tape_area = cassette_tape_full * cassette_tape_full - core_area;
	// Wound area is proportional to length. Both packs share a fixed length.
	int radius[] = {
		(int)sqrtf(core_area + (1.0f - progress) * tape_area),
		(int)sqrtf(core_area + progress * tape_area),
	};
	for (int side = 0; side < 2; side++) {
		int previous = cassette_tape_radius[side];
		if (radius[side] != previous) {
			cassette_tape_radius[side] = radius[side];
			lv_area_t pack = cassette_reel_area(side, LV_MAX(radius[side], previous) + 3);
			lv_obj_invalidate_area(cassette, &pack);
		}
	}
}

static bool cassette_playing(void) {
	return cassette_live_playing || audio_get_status() == AUDIO_STATUS_PLAYING;
}

static void cassette_refresh_cb(lv_event_t *e) {
	if (lv_screen_active() != screen || lv_obj_is_hidden(cassette)) {
		return;
	}
	if (!cassette_playing() || !cassette_rotor_pixels) {
		cassette_spinning = false;
		return;
	}

	// Advance on the display's clock so a separate animation timer can't
	// miss a refresh or deliver two angles for the same frame.
	uint32_t now = lv_tick_get();
	uint32_t elapsed = now - cassette_reel_at;
	cassette_reel_at = now;
	if (cassette_spinning && elapsed < 250) {
		cassette_phase = (cassette_phase + elapsed * 2592) % 3600000;
		uint16_t angle = ((cassette_phase + 500) / 1000) % 3600;
		if (angle != cassette_angle) {
			cassette_angle = angle;
			for (int side = 0; side < 2; side++) {
				lv_area_t hub = cassette_reel_area(side, cassette_rotor_frames[0].mask.header.w / 2);
				lv_obj_invalidate_area(cassette_reels[side], &hub);
			}
		}
	}
	cassette_spinning = true;
	// LVGL pauses its refresh timer on entry. Keep it running even on the
	// first refresh after playback resumes, when the angle has yet to change.
	lv_display_t *display = lv_event_get_current_target(e);
	lv_timer_resume(lv_display_get_refr_timer(display));
}

static void cassette_update(uint32_t now) {
	if (now - cassette_read_at >= 125) {
		cassette_read_at = now;
		device_state_t state;
		device_state_get_playback(&state);
		cassette_live_playing = state.live && state.status == AUDIO_STATUS_PLAYING;
		const char *file = strrchr(state.current_file, '/');
		const char *title = state.metadata.title[0] ? state.metadata.title : file ? file + 1 : state.current_file;
		const char *artist = metadata_shown_artist(&state.metadata);
		if (strcmp(lv_label_get_text(cassette_title), title) || strcmp(lv_label_get_text(cassette_artist), artist)) {
			cassette_label_layout(title, artist);
			lv_label_set_text(cassette_title, title);
			lv_label_set_text(cassette_artist, artist);
			lv_label_set_text(cassette_title_shadow, title);
			lv_label_set_text(cassette_artist_shadow, artist);
		}
		float progress = state.progress_total_secs > 0 ? state.progress_current_secs / state.progress_total_secs : 0;
		cassette_wind(LV_CLAMP(0.0f, progress, 1.0f));

		unsigned revision = player_cover_revision();
		if (cassette_art_revision != revision) {
			cassette_release_art();
			cassette_art_revision = revision;
			lv_obj_update_layout(cassette_label);
			int w = lv_obj_get_width(cassette_art), h = lv_obj_get_height(cassette_art);
			if (player_cassette_label(w / 2, h / 2, cassette_blur.enabled, &cassette_cover)) {
				lv_image_set_src(cassette_art, &cassette_cover.dsc);
				lv_image_set_src(cassette_paper_shadow, &cassette_cover.dsc);
			}
		}
	}
	if (!cassette_spinning && cassette_playing() && cassette_rotor_pixels) {
		lv_timer_resume(lv_display_get_refr_timer(lv_obj_get_display(screen)));
	}
}

static void set_controls_opacity(lv_opa_t opacity) {
	lv_obj_set_style_opa(close_button, opacity, 0);
	lv_obj_set_style_opa(settings_button, opacity, 0);
	lv_obj_set_hidden(close_button, opacity == LV_OPA_TRANSP);
	lv_obj_set_hidden(settings_button, opacity == LV_OPA_TRANSP);
}

static void reveal_controls(void) {
	controls_at = lv_tick_get();
	set_controls_opacity(LV_OPA_COVER);
}

static void reveal_cb(lv_event_t *e) {
	(void)e;
	reveal_controls();
}

static void close_cb(lv_event_t *e) {
	(void)e;
	back_btn_cb(NULL);
}

static void settings_unloaded(lv_event_t *e) {
	(void)e;
	if (settings_dirty && config_save()) {
		settings_dirty = false;
	}
	if (lv_screen_active() != screen) {
		cassette_release_art();
	}
}

static void settings_cb(lv_event_t *e) {
	(void)e;
	switch_screen(settings_screen);
}

static void option_changed(lv_event_t *e) {
	cassette_option_t *option = lv_event_get_user_data(e);
	option->enabled = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
	if (option == &cassette_blur) {
		cassette_art_revision = (unsigned)-1;
	} else if (option == &cassette_hide_text) {
		lv_obj_set_hidden(cassette_text_group, option->enabled);
	}
	config_set_bool("visualiser", option->key, option->enabled);
	settings_dirty = true;
}

static void add_option_toggle(lv_obj_t *panel, cassette_option_t *option) {
	lv_obj_t *toggle;
	lv_obj_t *card = settingsrow_toggle(panel, option->label, &toggle, NULL);
	lv_obj_set_height(card, 76);
	option->enabled = config_get_bool("visualiser", option->key, option->enabled);
	if (option->enabled) {
		lv_obj_add_state(toggle, LV_STATE_CHECKED);
	}
	lv_obj_add_event_cb(toggle, option_changed, LV_EVENT_VALUE_CHANGED, option);
}

static void build_settings(gui_config_t *cfg) {
	settings_screen = lv_obj_create(NULL);
	lv_obj_t *panel = settingsrow_page(settings_screen, cfg, "trackmenu_cassette");
	settingsrow_title_corner_slots(settingsrow_page_title(settings_screen), cfg, 0);
	lv_obj_set_scroll_dir(panel, LV_DIR_VER);
	switcher_attach_back_gesture(settings_screen);
	lv_obj_add_event_cb(settings_screen, settings_unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);

	add_option_toggle(panel, &cassette_blur);
	add_option_toggle(panel, &cassette_hide_text);
	lv_obj_set_hidden(cassette_text_group, cassette_hide_text.enabled);
}

static void frame_cb(lv_timer_t *t) {
	if (lv_screen_active() != screen) {
		lv_timer_pause(t);
		return;
	}
	cassette_update(lv_tick_get());

	uint32_t controls_elapsed = lv_tick_elaps(controls_at);
	if (controls_elapsed >= CONTROLS_MS + CONTROLS_FADE_MS) {
		if (!lv_obj_is_hidden(close_button)) {
			set_controls_opacity(LV_OPA_TRANSP);
		}
	} else if (controls_elapsed >= CONTROLS_MS) {
		set_controls_opacity((lv_opa_t)((CONTROLS_MS + CONTROLS_FADE_MS - controls_elapsed) *
									  LV_OPA_COVER / CONTROLS_FADE_MS));
	}
}

static void screen_loaded(lv_event_t *e) {
	(void)e;
	back_btn_hide_on_screen(screen, true);
	topbar_set_hidden(true);
	reveal_controls();
	if (!display_set_landscape(true)) {
		// Keep the navigation controls available if the staging allocation
		// fails; no sideways artwork can fit the portrait display.
		lv_obj_set_hidden(cassette, true);
		return;
	}
	lv_obj_set_hidden(cassette, false);
	power_hold_screen_for_cassette(true);
	lv_obj_update_layout(cassette_reels[0]);
	cassette_make_rotor((lv_obj_get_width(cassette_reels[0]) - 1) / 2);
	cassette_read_at = lv_tick_get() - 125;
	frame_cb(timer);
	lv_timer_reset(timer);
	lv_timer_resume(timer);
}

static void screen_unload_start(lv_event_t *e) {
	(void)e;
	lv_timer_pause(timer);
	cassette_spinning = false;
	display_set_landscape(false);
}

static void screen_unloaded(lv_event_t *e) {
	(void)e;
	power_hold_screen_for_cassette(false);
	if (lv_screen_active() != settings_screen) {
		free(cassette_rotor_pixels);
		cassette_rotor_pixels = NULL;
		cassette_release_art();
	}
	back_btn_hide_on_screen(screen, false);
}

static lv_obj_t *build_button(lv_align_t align, int padding, const lv_image_dsc_t *icon, lv_event_cb_t cb) {
	lv_obj_t *button = lv_button_create(screen);
	lv_obj_set_size(button, 56, 56);
	lv_obj_set_ext_click_area(button, CONTROL_HIT_PADDING);
	lv_obj_align(button, align, align == LV_ALIGN_TOP_LEFT ? padding : -padding, padding);
	lv_obj_set_style_bg_color(button, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(button, LV_OPA_70, 0);
	lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_shadow_width(button, 0, 0);
	lv_obj_add_event_cb(button, cb, LV_EVENT_CLICKED, NULL);
	lv_obj_t *glyph = lv_image_create(button);
	lv_image_set_src(glyph, icon);
	lv_obj_set_style_image_recolor(glyph, lv_color_white(), 0);
	lv_obj_set_style_image_recolor_opa(glyph, LV_OPA_COVER, 0);
	lv_obj_set_clickable(glyph, false);
	lv_obj_center(glyph);
	return button;
}

static void build(gui_config_t *cfg) {
	screen = lv_obj_create(NULL);
	lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(screen, 0, 0);
	lv_obj_set_scrollable(screen, false);
	lv_obj_set_clickable(screen, true);
	lv_obj_add_event_cb(screen, reveal_cb, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(screen, screen_loaded, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(screen, screen_unload_start, LV_EVENT_SCREEN_UNLOAD_START, NULL);
	lv_obj_add_event_cb(screen, screen_unloaded, LV_EVENT_SCREEN_UNLOADED, NULL);

	cassette_build(cfg);
	corners_suppress_on_screen(screen, true);
	lv_display_add_event_cb(lv_obj_get_display(screen), cassette_refresh_cb, LV_EVENT_REFR_START, NULL);
	build_settings(cfg);
	close_button = build_button(LV_ALIGN_TOP_LEFT, cfg->padding, &icon_close, close_cb);
	settings_button = build_button(LV_ALIGN_TOP_RIGHT, cfg->padding, &icon_music_settings, settings_cb);

	timer = lv_timer_create(frame_cb, FRAME_MS, NULL);
	power_pause_in_standby(timer);
	lv_timer_pause(timer);
}

void cassette_open(gui_config_t *cfg) {
	if (!screen) {
		build(cfg);
	}
	if (lv_screen_active() == screen) {
		return;
	}
	player_sheet_close(false);
	back_btn_hide_on_screen(screen, true);
	switch_screen(screen);
	switcher_set_player_return(screen);
}
