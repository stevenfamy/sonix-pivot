#include "ebookreader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/ebook/bookmarks.h"
#include "src/system/ebook/ebook.h"
#include "src/gui/nowplaying/cover.h"
#include "src/gui/ebook/ebookbar.h"
#include "src/gui/ebook/ebookfonts.h"
#include "src/gui/fonts/fonts.h"
#include "src/gui/shell/dialog.h"
#include "src/gui/shell/icons.h"
#include "src/gui/shell/metrolist.h"
#include "src/gui/shell/metrotext.h"
#include "src/gui/shell/pivothead.h"
#include "src/gui/shell/settingsrow.h"
#include "src/gui/shell/switcher.h"
#include "src/gui/shell/theme.h"
#include "src/gui/shell/toast.h"
#include "src/gui/shell/topbar.h"
#include "src/system/core/config.h"
#include "src/system/core/lang.h"
#include "src/system/device/power.h"

lv_obj_t *ebookreader_screen;

// ---------------------------------------------------------------------------
// A page of a book
//
// The chapter is in memory as blocks of styled text (see ebook.h); a page is
// however many of those blocks fit on the screen, and the reader keeps only
// the one page. Turning a page lays out the next one and throws the old
// objects away, so a chapter of four hundred paragraphs costs one screenful of
// LVGL objects rather than four hundred.
//
// Where a page ends is found by measuring, not guessed: each block is built as
// a spangroup, asked how tall it would be at the page's width, and added while
// there is room. A block taller than what is left is cut at the last word that
// fits, which is a short binary search over the same measurement -- a handful
// of measurements per page, which is nothing next to drawing it.
//
// What is remembered between pages is a position and not a picture: which
// block, and how far into it. That is twelve bytes, it survives a font-size
// change, and it is what gets written to the config so the book opens where it
// was left.
// ---------------------------------------------------------------------------

#define READER_MARGIN_MIN 8
#define READER_MARGIN_MAX 40
#define READER_SIZE_MIN 14
#define READER_SIZE_MAX 50
#define READER_LINE_MIN 0	// extra pixels between lines
#define READER_LINE_MAX 16
// Word spacing, in thin spaces added after every space. LVGL styles a line's
// letters and its lines but not its words, so this is done in the text itself:
// see widen_spaces().
#define READER_WORD_MIN 0
#define READER_WORD_MAX 6

// How many page starts are remembered so that going back a page does not mean
// laying the chapter out again from its beginning. Five hundred pages is more
// than any chapter has; at eight bytes each the whole stack is four kilobytes.
#define PAGE_STACK_MAX 512

// The three ways a book can be lit. The publisher's own colours are ignored on
// purpose -- see the markdown: a book should look like the rest of the player,
// not like whichever stylesheet its converter emitted.
typedef enum {
	THEME_LIGHT = 0,
	THEME_SEPIA,
	THEME_DARK,
} reader_theme_t;

// How a page gives way to the next one.
//
//   INSTANT   the new page is simply there: one layout, one redraw.
//   SLIDE     the old page leaves and the new one arrives with it, the way the
//             player's pages do under a swipe -- except in both directions.
//             Two pages are laid out and drawn at once for the length of the
//             animation, which is what it costs.
//   VERTICAL  no pages at all: the whole chapter is one list and it scrolls.
typedef enum {
	TURN_INSTANT = 0,
	TURN_SLIDE,
	TURN_VERTICAL,
} turn_mode_t;

// How long the slide takes. Short enough not to be waited for, long enough to
// say which way the page went.
#define TURN_ANIM_MS 220

static gui_config_t *g_cfg;

static ebook_t *book;
// Two boxes, not one: the slide needs the page it is leaving and the page it is
// arriving at on screen together. `page_box` is always the one being read;
// `page_spare` is the other, empty and parked off-screen between turns. In the
// other two modes the spare is simply never used.
static lv_obj_t *page_box;
static lv_obj_t *page_spare;
static bool turning; // an animation is running: gestures wait for it
static ebookbar_t status_bar; // what the reader chose to see along the bottom

// Where the current page starts, and the trail of the pages before it.
static uint32_t page_block, page_offset;
static struct {
	uint32_t block, offset;
} page_stack[PAGE_STACK_MAX];
static int page_stack_depth;

// Where the page after this one starts. Worked out while laying this one out.
static uint32_t next_block, next_offset;
static bool at_chapter_end;

// Which page of the chapter is on screen, counted from one. Zero means nobody
// knows -- the reader arrived somewhere without walking there, which is what
// restoring a position, following a bookmark or changing the font all do.
//
// A page number cannot be remembered between one visit and the next, for the
// reason load_chapter_at_end() gives about the last page: how the chapter falls
// into pages depends on the font, the spacing and the margins. So it is either
// counted while reading, which is free, or worked out by the count further down,
// which lays the chapter out from its beginning a page at a time and is only
// started when the strip is actually showing the number.
static int page_number;

// And how many pages of the book lie before this chapter, so the strip can show
// the page of the BOOK. See anchor_pages_before(): guessed once on arrival, then
// moved by the pages really counted at every boundary crossed from there.
static int pages_before;

// The settings, read from the config once and written back when they change.
static int opt_size = 20;
static int opt_line = 4;
static int opt_margin = 20;
static int opt_word = 0;
static reader_theme_t opt_theme = THEME_LIGHT;
static turn_mode_t opt_turn = TURN_INSTANT;

// How much of the page the strip along the bottom takes, plus the gap that
// keeps the last line off it. Not a constant: the reader chooses what is on the
// strip, and a strip with nothing on it reserves no room.
static int32_t bar_space(void) { return ebookbar_height() + 6; }

static void show_page(void);
static void menu_open(void);
static void update_status(void);
static void position_save(void);
static bool load_chapter(uint32_t spine, uint32_t block, uint32_t offset);
static bool load_chapter_dir(uint32_t spine, uint32_t block, uint32_t offset, int direction);
static bool load_chapter_at_end(uint32_t spine);
static void present(int direction);

// ---------------------------------------------------------------------------
// the look
// ---------------------------------------------------------------------------

static lv_color_t paper_colour(void) {
	switch (opt_theme) {
	case THEME_SEPIA:
		return lv_color_hex(0xF3E9D2);
	case THEME_DARK:
		return lv_color_hex(0x14140F);
	case THEME_LIGHT:
	default:
		return lv_color_hex(0xFBFBF8);
	}
}

static lv_color_t ink_colour(void) {
	switch (opt_theme) {
	case THEME_SEPIA:
		return lv_color_hex(0x40352A);
	case THEME_DARK:
		return lv_color_hex(0xC8C6BE);
	case THEME_LIGHT:
	default:
		return lv_color_hex(0x1A1A18);
	}
}

static void apply_colours(void) {
	if (!ebookreader_screen) {
		return;
	}
	lv_obj_set_style_bg_color(ebookreader_screen, paper_colour(), 0);
	lv_obj_set_style_bg_opa(ebookreader_screen, LV_OPA_COVER, 0);
	update_status();
}

// ---------------------------------------------------------------------------
// where the reading was left
// ---------------------------------------------------------------------------

// A book is remembered by its path, and the path is turned into a key short
// enough to be a config key. Two books with the same hash would share a
// position, which costs a page of scrolling once in several billion books.
static void position_key(const char *path, char *out, size_t size) {
	uint64_t h = 1469598103934665603ull;
	for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
		h ^= *p;
		h *= 1099511628211ull;
	}
	snprintf(out, size, "pos_%08x%08x", (unsigned)(h >> 32), (unsigned)(h & 0xFFFFFFFFu));
}

static void position_save(void) {
	if (!book) {
		return;
	}
	char key[32], value[64];
	position_key(ebook_path(book), key, sizeof(key));
	snprintf(value, sizeof(value), "%u:%u:%u", ebook_chapter_index(book), page_block, page_offset);
	config_store_set(config_ebook_store(), "ebook", key, value);
	config_store_save(config_ebook_store());
}

static void position_load(const char *path, uint32_t *spine, uint32_t *block, uint32_t *offset) {
	*spine = *block = *offset = 0;
	char key[32];
	position_key(path, key, sizeof(key));
	const char *value = config_store_get(config_ebook_store(), "ebook", key, "");
	if (value && value[0]) {
		unsigned a = 0, b = 0, c = 0;
		if (sscanf(value, "%u:%u:%u", &a, &b, &c) == 3) {
			*spine = a;
			*block = b;
			*offset = c;
		}
	}
}

// ---------------------------------------------------------------------------
// laying a page out
// ---------------------------------------------------------------------------

// A heading is bold and centred, and the same size as the text around it.
//
// Not because that is prettier but because a FreeType face carries its size:
// six heading levels at their own sizes would be six more faces open at once,
// each with its own glyph cache, and the whole point of loading the faces from
// the card is that the reader holds as few of them as it can. Weight and
// centring carry the heading well enough at 480 px.

// The air a block asks for above and below itself. Two functions rather than
// two numbers written twice, because build_block() styles with them and
// render_page() measures with them: if the two drift apart, a page overflows by
// exactly the difference.
static int32_t block_margin_top(const ebook_block_t *b) {
	if (b->type == EBOOK_BLOCK_RULE || b->type == EBOOK_BLOCK_HEADING || b->type == EBOOK_BLOCK_IMAGE) {
		return opt_size / 2;
	}
	return 0;
}

static int32_t block_margin_bottom(const ebook_block_t *b) {
	if (b->type == EBOOK_BLOCK_RULE || b->type == EBOOK_BLOCK_IMAGE) {
		return opt_size / 2;
	}
	// A whole line under a heading, two thirds of one between paragraphs: with
	// only a third they read as one wall of text, with a whole one a page holds
	// noticeably less.
	return b->type == EBOOK_BLOCK_HEADING ? opt_size : opt_size * 2 / 3;
}

// ---------------------------------------------------------------------------
// pictures
//
// A picture is its own block, so pagination can measure it like any other and a
// page can be the picture alone when that is all that fits.
//
// Decoded straight to the size it is drawn at, which is the same thing the shelf
// does with covers: a 2000 px illustration never exists at 2000 px anywhere in
// this process. What is decoded belongs to the LVGL object that shows it and
// goes when that object does -- hooked to LV_EVENT_DELETE rather than tracked in
// a list here, because the objects of a page are deleted by lv_obj_clean() in
// four different places and a list would have to be right in all of them.
// ---------------------------------------------------------------------------

// How tall a picture is allowed to be, as a fraction of the page. A picture
// taller than the page cannot be paginated around: it would be a page that
// shows nothing but a clipped picture with no way to see the rest of it.
#define IMAGE_MAX_HEIGHT_NUM 3
#define IMAGE_MAX_HEIGHT_DEN 4

static void image_deleted_cb(lv_event_t *e) {
	cover_image_t *img = lv_event_get_user_data(e);
	if (img) {
		cover_free(img);
		free(img);
	}
}

// The path inside the book of the picture `b` names, "" for none.
static void image_path(const ebook_block_t *b, char *out, size_t size) {
	out[0] = '\0';
	if (b->span_count) {
		const ebook_span_t *sp = ebook_span(book, b->first_span);
		snprintf(out, size, "%.*s", (int)sp->length, ebook_chapter_text(book) + sp->offset);
	}
}

// Builds the picture named by `b`, or NULL when the book does not have it or it
// is not a format the decoder knows.
static lv_obj_t *build_image(lv_obj_t *parent, const ebook_block_t *b, int width) {
	char path[512];
	image_path(b, path, sizeof(path));

	uint32_t size = 0;
	void *bytes = ebook_load_image(book, path, &size);
	if (!bytes || !size) {
		free(bytes);
		return NULL;
	}

	cover_image_t *img = calloc(1, sizeof(*img));
	if (!img) {
		free(bytes);
		return NULL;
	}
	int box_h = (int)g_cfg->screen_height * IMAGE_MAX_HEIGHT_NUM / IMAGE_MAX_HEIGHT_DEN;
	// CONTAIN and not COVER: an illustration cropped to fill a box is an
	// illustration with its edges cut off, which for a diagram or a map is the
	// part that mattered.
	bool ok = cover_load_image_memory(bytes, size, width, box_h, COVER_FIT_CONTAIN, img);
	free(bytes);
	if (!ok) {
		free(img);
		return NULL;
	}

	lv_obj_t *obj = lv_image_create(parent);
	lv_image_set_src(obj, &img->dsc);
	lv_obj_set_clickable(obj, false);
	lv_obj_set_style_margin_top(obj, block_margin_top(b), 0);
	lv_obj_set_style_margin_bottom(obj, block_margin_bottom(b), 0);
	lv_obj_add_event_cb(obj, image_deleted_cb, LV_EVENT_DELETE, img);
	return obj;
}

// Wider gaps between words.
//
// LVGL styles the space between a line's letters and between its lines, but not
// between its words, so this is done in the text handed to the span rather than
// in a style: every space is followed by `opt_word` copies of a space that is
// narrower than a real one.
//
// Which narrow space depends on the font, asked rather than assumed. U+2009 THIN
// SPACE is a fifth of an em, which makes a sensible step; a face without it
// would draw LVGL's missing-glyph box after every word, so a face that does not
// have it gets U+00A0 instead -- a full-width space every font has, coarse but
// never wrong. The answer is worked out once per book, when the faces change.
#define THIN_SPACE "\xE2\x80\x89"	  // U+2009
#define NBSP_SPACE "\xC2\xA0"		  // U+00A0

static const char *gap_text = THIN_SPACE;
static size_t gap_len = 3;

static void choose_word_gap(void) {
	const lv_font_t *face = ebookfonts_face(false, false);
	lv_font_glyph_dsc_t dsc;
	bool thin = face && lv_font_get_glyph_dsc(face, &dsc, 0x2009, 0);
	gap_text = thin ? THIN_SPACE : NBSP_SPACE;
	gap_len = thin ? 3u : 2u;
}

// Copies `len` bytes of `src` into a new string, putting `opt_word` gaps after
// every space. The caller frees it. Returns NULL only if there is no memory.
static char *widen_spaces(const char *src, size_t len) {
	if (opt_word <= 0) {
		char *plain = malloc(len + 1u);
		if (plain) {
			memcpy(plain, src, len);
			plain[len] = '\0';
		}
		return plain;
	}

	size_t spaces = 0;
	for (size_t i = 0; i < len; i++) {
		if (src[i] == ' ') {
			spaces++;
		}
	}
	char *out = malloc(len + spaces * gap_len * (size_t)opt_word + 1u);
	if (!out) {
		return NULL;
	}
	size_t w = 0;
	for (size_t i = 0; i < len; i++) {
		out[w++] = src[i];
		if (src[i] != ' ') {
			continue;
		}
		for (int k = 0; k < opt_word; k++) {
			memcpy(out + w, gap_text, gap_len);
			w += gap_len;
		}
	}
	out[w] = '\0';
	return out;
}

// Builds one block as a spangroup inside `parent`, with `chars` characters of
// its text starting at `from` (UINT32_MAX for all of it). Returns the object,
// or NULL when there was nothing to draw.
static lv_obj_t *build_block(lv_obj_t *parent, const ebook_block_t *b, uint32_t from, uint32_t chars, int width) {
	if (b->type == EBOOK_BLOCK_RULE) {
		lv_obj_t *rule = lv_obj_create(parent);
		lv_obj_remove_style_all(rule);
		lv_obj_set_size(rule, width / 3, 2);
		lv_obj_set_style_bg_color(rule, ink_colour(), 0);
		lv_obj_set_style_bg_opa(rule, LV_OPA_30, 0);
		lv_obj_set_clickable(rule, false);
		lv_obj_set_style_margin_top(rule, block_margin_top(b), 0);
		lv_obj_set_style_margin_bottom(rule, block_margin_bottom(b), 0);
		return rule;
	}

	if (b->type == EBOOK_BLOCK_IMAGE) {
		// The picture ignores `from` and `chars`: it is all there or it is on
		// the next page, and chars_that_fit() never asks it to be cut because
		// lay_out_rows() gives an image block its own branch.
		return build_image(parent, b, width);
	}

	lv_obj_t *group = lv_spangroup_create(parent);
	// A spangroup is clickable like any other object, and a page is nothing but
	// spangroups: left that way they take every press themselves and the page
	// underneath -- which is what turns -- never hears a tap at all.
	lv_obj_set_clickable(group, false);
	// A fixed width and the height of the content: the lines wrap at the width.
	lv_spangroup_set_overflow(group, LV_SPAN_OVERFLOW_CLIP);
	lv_obj_set_size(group, width - b->indent * opt_size, LV_SIZE_CONTENT);
	lv_obj_set_style_margin_left(group, b->indent * opt_size, 0);
	lv_obj_set_style_text_line_space(group, opt_line, 0);
	lv_obj_set_style_margin_top(group, block_margin_top(b), 0);
	lv_obj_set_style_margin_bottom(group, block_margin_bottom(b), 0);
	// A heading is centred because that is what a heading looks like; anything
	// else is centred only if the book's stylesheet says so.
	if (b->type == EBOOK_BLOCK_HEADING || b->align == EBOOK_ALIGN_CENTRE) {
		lv_obj_set_style_text_align(group, LV_TEXT_ALIGN_CENTER, 0);
	} else if (b->align == EBOOK_ALIGN_RIGHT) {
		lv_obj_set_style_text_align(group, LV_TEXT_ALIGN_RIGHT, 0);
	}

	const char *pool = ebook_chapter_text(book);
	uint32_t seen = 0;	 // characters of this block already passed
	uint32_t taken = 0;	 // characters put into the group
	bool any = false;

	for (uint32_t s = 0; s < b->span_count && taken < chars; s++) {
		const ebook_span_t *sp = ebook_span(book, b->first_span + s);
		uint32_t start = 0;
		uint32_t len = sp->length;

		// Skip the part of the block that belongs to the previous page.
		if (seen + len <= from) {
			seen += len;
			continue;
		}
		if (seen < from) {
			start = from - seen;
			len -= start;
		}
		seen += sp->length;
		if (taken + len > chars) {
			len = chars - taken;
		}
		if (!len) {
			continue;
		}
		taken += len;

		lv_span_t *span = lv_spangroup_new_span(group);
		// A copy, because lv_span_set_text_static would point into the chapter
		// arena -- which is unmapped at the next chapter, while this object may
		// still be on screen for a frame.
		char *piece = widen_spaces(pool + sp->offset + start, len);
		if (!piece) {
			break;
		}
		lv_span_set_text(span, piece);
		free(piece);

		bool bold = (sp->style & EBOOK_STYLE_BOLD) || b->type == EBOOK_BLOCK_HEADING;
		bool italic = (sp->style & EBOOK_STYLE_ITALIC) || b->type == EBOOK_BLOCK_QUOTE;
		lv_style_t *style = lv_span_get_style(span);
		lv_style_set_text_font(style, ebookfonts_face(bold, italic));
		lv_style_set_text_color(style, ink_colour());
		any = true;
	}

	if (!any) {
		lv_obj_delete(group);
		return NULL;
	}
	lv_spangroup_refresh(group);
	return group;
}

static uint32_t block_chars(const ebook_block_t *b) {
	uint32_t total = 0;
	for (uint32_t s = 0; s < b->span_count; s++) {
		total += ebook_span(book, b->first_span + s)->length;
	}
	return total;
}

// How tall `group` wants to be. lv_spangroup answers this without drawing,
// which is the whole reason the page can be measured before it is shown.
static int32_t group_height(lv_obj_t *group, int width) {
	if (lv_obj_check_type(group, &lv_spangroup_class)) {
		return lv_spangroup_get_expand_height(group, width);
	}
	if (lv_obj_check_type(group, &lv_image_class)) {
		// Asked of the decoded picture rather than of the object: an image is
		// LV_SIZE_CONTENT and its height is not resolved until a layout pass,
		// which has not happened yet when a page is being measured.
		const lv_image_dsc_t *dsc = lv_image_get_src(group);
		return dsc ? (int32_t)dsc->header.h : 0;
	}
	return lv_obj_get_height(group);
}

// The last word of `b` that still fits in `room`, as a character count.
// Measured by halving, so a paragraph of two thousand characters costs eleven
// measurements rather than two thousand.
static uint32_t chars_that_fit(lv_obj_t *parent, const ebook_block_t *b, uint32_t from, uint32_t available,
							   int width, int32_t room) {
	uint32_t low = 0, high = available;
	while (low < high) {
		uint32_t mid = low + (high - low + 1u) / 2u;
		lv_obj_t *probe = build_block(parent, b, from, mid, width);
		int32_t h = probe ? group_height(probe, width - b->indent * opt_size) : 0;
		if (probe) {
			lv_obj_delete(probe);
		}
		if (h <= room) {
			low = mid;
		} else {
			high = mid - 1u;
		}
	}

	// Back up to a word boundary so a page never ends mid-word.
	if (low > 0 && low < available) {
		const char *pool = ebook_chapter_text(book);
		uint32_t seen = 0;
		uint32_t cut = low;
		for (uint32_t s = 0; s < b->span_count && cut > 0; s++) {
			const ebook_span_t *sp = ebook_span(book, b->first_span + s);
			if (seen + sp->length <= from + low) {
				seen += sp->length;
				continue;
			}
			// The character at the cut, inside this span. A line may also end
			// after any kana or kanji, which have no spaces between them -- and
			// never inside a character's bytes.
			// Not looked for before the place the page starts at: text without
			// spaces may have none on the whole page.
			uint32_t within = from + low - seen;
			uint32_t first = from > seen ? from - seen : 0;
			const unsigned char *t = (const unsigned char *)pool + sp->offset;
			for (uint32_t k = within; k > first; k--) {
				if (t[k - 1] == ' ' || t[k - 1] == '\n') {
					return low - (within - k);
				}
				if (k < sp->length && (t[k] & 0xC0u) == 0x80u) {
					continue; // inside a character
				}
				uint32_t lead = k - 1;
				while (lead > 0 && (t[lead] & 0xC0u) == 0x80u) {
					lead--;
				}
				if (t[lead] >= 0xE3u) {
					return low - (within - k); // after a CJK character
				}
			}
			// No place to break: at least not inside a character.
			while (within > 0 && within < sp->length && (t[within] & 0xC0u) == 0x80u) {
				within--;
				low--;
			}
			break;
		}
	}
	return low;
}

// Fills `box` with as much of the chapter as fits, starting at `block`/`offset`.
// Writes where the page after it begins into `end_block`/`end_offset`, and sets
// `*ended` when the chapter ran out.
//
// Parameterised rather than working on page_box directly because the slide lays
// the arriving page out in the other box while this one is still being read.
static void lay_out_rows(lv_obj_t *box, uint32_t block, uint32_t offset, uint32_t *end_block, uint32_t *end_offset,
						 bool *ended) {
	lv_obj_clean(box);

	int width = (int)g_cfg->screen_width - 2 * opt_margin;
	int32_t budget = (int32_t)g_cfg->screen_height - 2 * opt_margin - bar_space();
	int32_t used = 0;

	while (block < ebook_block_count(book)) {
		const ebook_block_t *b = ebook_block(book, block);
		uint32_t available = block_chars(b);
		if (offset > available) {
			offset = 0;
		}
		uint32_t remaining = available - offset;

		lv_obj_t *whole = build_block(box, b, offset, remaining ? remaining : 1u, width);
		int32_t h =
			whole ? group_height(whole, width - b->indent * opt_size) + block_margin_top(b) + block_margin_bottom(b)
				  : 0;

		if (b->type == EBOOK_BLOCK_IMAGE) {
			// A picture is all on the page or all on the next one: there is no
			// cutting it at a word, and chars_that_fit() below would be
			// measuring the length of a file path.
			if (!whole) {
				block++; // one the book names but does not have
				offset = 0;
				continue;
			}
			if (used + h <= budget) {
				used += h;
				block++;
				offset = 0;
				continue;
			}
			lv_obj_delete(whole);
			if (used > 0) {
				break; // whole, on the next page
			}
			// An empty page and it still does not fit, which means a picture
			// taller than three quarters of the screen on a page with the
			// margins of this one. Shown anyway and clipped: a page with
			// nothing on it cannot be turned past.
			build_block(box, b, 0, UINT32_MAX, width);
			block++;
			offset = 0;
			break;
		}

		if (whole && used + h <= budget) {
			used += h;
			block++;
			offset = 0;
			continue;
		}

		// It does not fit whole. Either cut it, or -- if this page has nothing
		// on it yet and not even one line fits -- put it on anyway, because a
		// page that shows nothing cannot be turned past.
		if (whole) {
			lv_obj_delete(whole);
		}
		// The bottom margin is not reserved for a block that is being cut: it
		// falls below the last line drawn, where clipping it costs nothing and
		// reserving it would throw away a line of text.
		int32_t room = budget - used - block_margin_top(b);
		uint32_t fits = remaining ? chars_that_fit(box, b, offset, remaining, width, room) : 0;
		if (fits == 0) {
			if (used > 0) {
				break; // it goes on the next page whole
			}
			fits = remaining; // nothing fits anywhere: show it and let it clip
		}
		lv_obj_t *part = build_block(box, b, offset, fits, width);
		(void)part;
		offset += fits;
		// The cut swallowed what was left of the block. Without this the next
		// page would start where this one ended, with nothing after it to draw,
		// and every further turn would show the same empty page.
		if (offset >= available) {
			block++;
			offset = 0;
		}
		break;
	}

	*end_block = block;
	*end_offset = offset;
	*ended = block >= ebook_block_count(book);
}


// ---------------------------------------------------------------------------
// Vertical pages
//
// A Japanese book whose spine runs right to left (ebook_is_vertical) is set the
// way it was printed: in columns read top to bottom, the first column on the
// right, and the pages turned towards the left.
//
// LVGL lays text out in lines only, so a vertical page is one object that
// draws its letters itself, one lv_draw_letter() each, at places worked out
// here. A letter sits upright in a square cell one em tall; what is drawn on
// its side or moved in its cell follows what the font's own vertical forms do:
//
//   - Latin letters, digits and the dashes and dots that run along a line
//     (ー, …, ―, 〜) are turned a quarter clockwise;
//   - brackets use their vertical presentation forms (U+FE35 and on) when the
//     face has them, and are turned when it does not;
//   - 、。，． move to the top right of their cell, small kana a little up and
//     to the right.
//
// The position is the same block and byte offset the horizontal pages keep,
// so bookmarks, the strip and the saved place work unchanged. Offsets always
// fall on the start of a character.
// ---------------------------------------------------------------------------

// The book open is set in vertical columns.
static bool tategaki;

// The way pages are turned, as the reader asked, except that a vertical book
// is never one scrolling list: the columns run sideways.
static turn_mode_t turn_mode(void) { return tategaki && opt_turn == TURN_VERTICAL ? TURN_INSTANT : opt_turn; }

typedef struct {
	int16_t x, y;	  // the middle of the letter's baseline, from the page's top left corner
	int16_t rotation; // 0, or 900 for a letter on its side
	uint8_t bold;
	uint32_t cp;
} vglyph_t;

typedef struct {
	vglyph_t *glyphs;
	int count;
	int capacity;
} vpage_t;

static bool vpage_add(vpage_t *page, int32_t x, int32_t y, int16_t rotation, bool bold, uint32_t cp) {
	if (page->count == page->capacity) {
		int grown = page->capacity ? page->capacity * 2 : 512;
		vglyph_t *more = realloc(page->glyphs, (size_t)grown * sizeof(*more));
		if (!more) {
			return false;
		}
		page->glyphs = more;
		page->capacity = grown;
	}
	vglyph_t *g = &page->glyphs[page->count++];
	g->x = (int16_t)x;
	g->y = (int16_t)y;
	g->rotation = rotation;
	g->bold = bold ? 1 : 0;
	g->cp = cp;
	return true;
}

static void vpage_draw_cb(lv_event_t *e) {
	lv_obj_t *obj = lv_event_get_current_target(e);
	vpage_t *page = lv_event_get_user_data(e);
	lv_layer_t *layer = lv_event_get_layer(e);
	if (!page || !layer) {
		return;
	}
	lv_area_t area;
	lv_obj_get_coords(obj, &area);
	lv_color_t ink = ink_colour();
	for (int i = 0; i < page->count; i++) {
		const vglyph_t *g = &page->glyphs[i];
		lv_draw_letter_dsc_t dsc;
		lv_draw_letter_dsc_init(&dsc);
		dsc.font = ebookfonts_face(g->bold != 0, false);
		dsc.color = ink;
		dsc.unicode = g->cp;
		dsc.rotation = g->rotation;
		lv_point_t at = {area.x1 + g->x, area.y1 + g->y};
		lv_draw_letter(layer, &dsc, &at);
	}
}

static void vpage_deleted_cb(lv_event_t *e) {
	vpage_t *page = lv_event_get_user_data(e);
	if (page) {
		free(page->glyphs);
		free(page);
	}
}

// One UTF-8 character of `text` (`len` bytes) at `*at`, which is moved past it.
// A broken sequence reads as one byte, so the walk always moves forward.
static uint32_t utf8_take(const char *text, uint32_t len, uint32_t *at) {
	const unsigned char *s = (const unsigned char *)text + *at;
	uint32_t left = len - *at;
	uint32_t cp = s[0];
	uint32_t n = 1;
	if (cp >= 0xF0 && left >= 4) {
		cp = ((cp & 0x07u) << 18) | ((s[1] & 0x3Fu) << 12) | ((s[2] & 0x3Fu) << 6) | (s[3] & 0x3Fu);
		n = 4;
	} else if (cp >= 0xE0 && left >= 3) {
		cp = ((cp & 0x0Fu) << 12) | ((s[1] & 0x3Fu) << 6) | (s[2] & 0x3Fu);
		n = 3;
	} else if (cp >= 0xC0 && left >= 2) {
		cp = ((cp & 0x1Fu) << 6) | (s[1] & 0x3Fu);
		n = 2;
	}
	*at += n;
	return cp;
}

// The presentation form a bracket takes in a column, or 0.
static uint32_t vertical_form(uint32_t cp) {
	switch (cp) {
	case 0x300C: // 「
		return 0xFE41;
	case 0x300D: // 」
		return 0xFE42;
	case 0x300E: // 『
		return 0xFE43;
	case 0x300F: // 』
		return 0xFE44;
	case 0xFF08: // （
		return 0xFE35;
	case 0xFF09: // ）
		return 0xFE36;
	case 0xFF5B: // ｛
		return 0xFE37;
	case 0xFF5D: // ｝
		return 0xFE38;
	case 0x3014: // 〔
		return 0xFE39;
	case 0x3015: // 〕
		return 0xFE3A;
	case 0x3010: // 【
		return 0xFE3B;
	case 0x3011: // 】
		return 0xFE3C;
	case 0x300A: // 《
		return 0xFE3D;
	case 0x300B: // 》
		return 0xFE3E;
	case 0x3008: // 〈
		return 0xFE3F;
	case 0x3009: // 〉
		return 0xFE40;
	case 0xFF3B: // ［
		return 0xFE47;
	case 0xFF3D: // ］
		return 0xFE48;
	default:
		return 0;
	}
}

// Drawn on its side: Western text, and the marks that run along a line.
static bool turns_sideways(uint32_t cp) {
	if (cp < 0x2000) {
		return true; // Latin, Greek, Cyrillic, digits, ASCII punctuation
	}
	switch (cp) {
	case 0x2010: // the dashes
	case 0x2011:
	case 0x2012:
	case 0x2013:
	case 0x2014:
	case 0x2015:
	case 0x2025: // ‥
	case 0x2026: // …
	case 0x2E3A: // two- and three-em dash
	case 0x2E3B:
	case 0x301C: // 〜
	case 0x3030: // 〰
	case 0x30FC: // ー
	case 0xFF0D: // －
	case 0xFF1A: // ：
	case 0xFF1B: // ；
	case 0xFF1C: // ＜
	case 0xFF1D: // ＝
	case 0xFF1E: // ＞
	case 0xFF3F: // ＿
	case 0xFF5E: // ～
		return true;
	default:
		return false;
	}
}

// Moved to the top right of the cell, in thousandths of an em, from where the
// horizontal glyph sits: where a face's own vertical forms have them.
static bool corner_shift(uint32_t cp, int *dx, int *dy) {
	switch (cp) {
	case 0x3001: // 、
	case 0x3002: // 。
		*dx = 650;
		*dy = -680;
		return true;
	case 0xFF0C: // ，
	case 0xFF0E: // ．
		*dx = 760;
		*dy = -690;
		return true;
	case 0x3041: // the small kana
	case 0x3043:
	case 0x3045:
	case 0x3047:
	case 0x3049:
	case 0x3063:
	case 0x3083:
	case 0x3085:
	case 0x3087:
	case 0x308E:
	case 0x3095:
	case 0x3096:
	case 0x30A1:
	case 0x30A3:
	case 0x30A5:
	case 0x30A7:
	case 0x30A9:
	case 0x30C3:
	case 0x30E3:
	case 0x30E5:
	case 0x30E7:
	case 0x30EE:
	case 0x30F5:
	case 0x30F6:
		*dx = 70;
		*dy = -70;
		return true;
	default:
		return false;
	}
}

// Allowed to hang below the last cell of a column rather than start the next
// one: a column never begins with these.
static bool hangs(uint32_t cp) {
	return cp == 0x3001 || cp == 0x3002 || cp == 0xFF0C || cp == 0xFF0E || cp == 0x300D || cp == 0x300F ||
		   cp == 0xFF09;
}

// Never the last letter of a column: an opening bracket goes with what it opens.
static bool opens(uint32_t cp) {
	return cp == 0x300C || cp == 0x300E || cp == 0xFF08 || cp == 0x3010 || cp == 0x3008 || cp == 0x300A ||
		   cp == 0x3014 || cp == 0xFF3B || cp == 0xFF5B;
}

// The space between two columns: half an em plus the line spacing setting.
static int32_t column_pitch(int32_t em) { return em + em / 2 + opt_line; }

// Where a letter goes in its cell, whose top is `y` on the column centred on
// `centre_x`: the point lv_draw_letter() is given -- the middle of the
// letter's baseline, which is also what it turns a letter about -- and how far
// down the column the letter takes.
static void place_letter(const lv_font_t *font, uint32_t cp, int32_t em, int32_t centre_x, int32_t y, bool sideways,
						 int32_t *x_out, int32_t *y_out, int32_t *advance) {
	lv_font_glyph_dsc_t g;
	memset(&g, 0, sizeof(g));
	lv_font_get_glyph_dsc(font, &g, cp, 0);

	if (sideways) {
		// Turned a quarter clockwise, the letter runs down the column as long
		// as it was wide, and the middle of its em box -- 0.38 em above the
		// baseline, the em box spanning 0.12 below to 0.88 above -- comes to
		// the column's centre line.
		int32_t adv = g.adv_w > 0 ? (int32_t)g.adv_w : em / 2;
		*x_out = centre_x - em * 38 / 100;
		*y_out = y + adv / 2;
		*advance = adv;
		return;
	}

	int dx = 0, dy = 0;
	corner_shift(cp, &dx, &dy);
	*x_out = centre_x + em * dx / 1000;
	*y_out = y + em * 88 / 100 + em * dy / 1000;
	*advance = em;
}

static void lay_out_columns(lv_obj_t *box, uint32_t block, uint32_t offset, uint32_t *end_block, uint32_t *end_offset,
							bool *ended) {
	lv_obj_clean(box);

	int32_t width = (int32_t)g_cfg->screen_width - 2 * opt_margin;
	int32_t height = (int32_t)g_cfg->screen_height - 2 * opt_margin - bar_space();
	int32_t em = ebookfonts_size();
	int32_t pitch = column_pitch(em);
	int columns = width >= em ? (int)((width - em) / pitch) + 1 : 1;

	vpage_t *page = calloc(1, sizeof(*page));
	lv_obj_t *obj = page ? lv_obj_create(box) : NULL;
	if (obj) {
		lv_obj_remove_style_all(obj);
		lv_obj_set_size(obj, width, height);
		lv_obj_set_clickable(obj, false);
		lv_obj_add_event_cb(obj, vpage_draw_cb, LV_EVENT_DRAW_MAIN, page);
		lv_obj_add_event_cb(obj, vpage_deleted_cb, LV_EVENT_DELETE, page);
	} else {
		free(page);
		page = NULL;
	}

	const char *pool = ebook_chapter_text(book);
	uint32_t count = ebook_block_count(book);
	uint32_t start_block = block, start_offset = offset;
	int col = 0;
	int32_t y = 0;
	bool col_used = false;
	bool page_used = false;
	bool full = false;

	while (block < count && !full) {
		const ebook_block_t *b = ebook_block(book, block);

		if (b->type == EBOOK_BLOCK_IMAGE) {
			// A picture is a page of its own.
			if (page_used) {
				break;
			}
			if (obj) {
				lv_obj_delete(obj); // frees `page` too
				obj = NULL;
				page = NULL;
			}
			build_image(box, b, (int)width);
			block++;
			offset = 0;
			page_used = true;
			break;
		}
		if (b->type == EBOOK_BLOCK_RULE) {
			block++;
			offset = 0;
			continue;
		}

		// Every block begins a column of its own; a heading sits one em lower.
		int32_t top = b->indent * em + (b->type == EBOOK_BLOCK_HEADING ? em : 0);
		if (col_used) {
			col++;
			col_used = false;
		}
		if (col >= columns) {
			break;
		}
		y = top;

		uint32_t seen = 0;
		bool cut = false;
		for (uint32_t s = 0; s < b->span_count && !cut; s++) {
			const ebook_span_t *sp = ebook_span(book, b->first_span + s);
			const char *text = pool + sp->offset;
			if (seen + sp->length <= offset) {
				seen += sp->length;
				continue;
			}
			uint32_t at = offset > seen ? offset - seen : 0;
			bool bold = (sp->style & EBOOK_STYLE_BOLD) || b->type == EBOOK_BLOCK_HEADING;
			const lv_font_t *font = ebookfonts_face(bold, false);

			while (at < sp->length) {
				uint32_t here = seen + at; // where this letter starts in the block
				uint32_t cp = utf8_take(text, sp->length, &at);

				if (cp == '\n') {
					col++;
					y = top;
					col_used = false;
					if (col >= columns) {
						*end_block = block;
						*end_offset = seen + at;
						full = cut = true;
						break;
					}
					continue;
				}
				if ((cp == ' ' || cp == '\t' || cp == '\r') && !col_used) {
					continue; // no blank at the head of a column
				}

				bool sideways = false;
				uint32_t drawn = cp;
				uint32_t form = vertical_form(cp);
				if (form) {
					lv_font_glyph_dsc_t probe;
					if (lv_font_get_glyph_dsc(font, &probe, form, 0) && probe.adv_w > 0) {
						drawn = form;
					} else {
						sideways = true;
					}
				} else {
					sideways = turns_sideways(cp);
				}

				int32_t centre_x = width - em / 2 - col * pitch;
				int32_t gx = 0, gy = 0, adv = 0;
				place_letter(font, drawn, em, centre_x, y, sideways, &gx, &gy, &adv);

				bool overflows = y + adv > height;
				bool lonely_opener = opens(cp) && col_used && y + adv + em > height;
				if ((overflows && !(hangs(cp) && col_used)) || lonely_opener) {
					col++;
					col_used = false;
					y = b->indent * em;
					if (col >= columns) {
						*end_block = block;
						*end_offset = here;
						full = cut = true;
						break;
					}
					centre_x = width - em / 2 - col * pitch;
					place_letter(font, drawn, em, centre_x, y, sideways, &gx, &gy, &adv);
				}

				if (page) {
					vpage_add(page, gx, gy, sideways ? 900 : 0, bold, drawn);
				}
				y += adv;
				col_used = true;
				page_used = true;
			}
			seen += sp->length;
		}
		if (cut) {
			break;
		}
		block++;
		offset = 0;
	}

	if (!full) {
		*end_block = block;
		*end_offset = 0;
	}
	// A page must move the reading on, or the next turn shows it again.
	if (*end_block == start_block && *end_offset == start_offset && start_block < count) {
		*end_block = start_block + 1;
		*end_offset = 0;
	}
	*ended = *end_block >= count;
}

// The page layout for the book open: lines across, or columns down.
static void lay_out(lv_obj_t *box, uint32_t block, uint32_t offset, uint32_t *end_block, uint32_t *end_offset,
					bool *ended) {
	if (tategaki) {
		lay_out_columns(box, block, offset, end_block, end_offset, ended);
	} else {
		lay_out_rows(box, block, offset, end_block, end_offset, ended);
	}
}

// ---------------------------------------------------------------------------
// Counting the chapter's pages
//
// Where a page begins depends on the font, the spacing and the margins, so the
// only way to know which page of the chapter the reader is on, after arriving
// somewhere without turning the pages to get there, is to lay the chapter out
// from its beginning. That is one layout of every page before this one and
// after it, and near the end of a long chapter it is hundreds: done in one go
// it held the screen for seconds after every change of the text size and every
// chapter picked from the list.
//
// So it is done a page at a time, from a timer, in a box of its own off the
// screen, while the page is already there to be read. The number on the strip
// appears when the count is done. The walk also records where every page
// begins, which is what turning back needs after such an arrival: without it
// the first page back from the middle of a chapter was the end of the chapter
// before.
// ---------------------------------------------------------------------------

// How long one tick of the count may take. A page is often more than this on
// the device, so in practice one page per tick, and a tap waits at most one.
#define COUNT_SLICE_MS 8

static lv_obj_t *count_box;
static lv_timer_t *count_timer;

static struct {
	uint32_t block, offset;
} walk_starts[PAGE_STACK_MAX];
static int walk_pages;				  // pages laid out so far, which is also the starts recorded
static uint32_t walk_block, walk_offset; // where the next one begins
static bool walk_done;				  // the chapter ran out, or the record is full
static bool walk_wanted;			  // the strip is waiting for the number

// -1, 0, 1 as `a` is before, at or after `b`.
static int position_cmp(uint32_t a_block, uint32_t a_offset, uint32_t b_block, uint32_t b_offset) {
	if (a_block != b_block) {
		return a_block < b_block ? -1 : 1;
	}
	return a_offset < b_offset ? -1 : (a_offset > b_offset ? 1 : 0);
}

// Forgets the count. Called whenever what it counted stops being true: another
// chapter, another size, other margins.
static void walk_reset(void) {
	walk_pages = 0;
	walk_block = walk_offset = 0;
	walk_done = false;
	walk_wanted = false;
	if (count_timer) {
		lv_timer_pause(count_timer);
	}
	if (count_box) {
		lv_obj_clean(count_box);
	}
}

// Lays out one more page and records where it began.
static void walk_page(void) {
	if (walk_done) {
		return;
	}
	if (walk_pages >= PAGE_STACK_MAX) {
		walk_done = true;
		return;
	}
	walk_starts[walk_pages].block = walk_block;
	walk_starts[walk_pages].offset = walk_offset;
	walk_pages++;

	uint32_t end_block = 0, end_offset = 0;
	bool ended = false;
	lay_out(count_box, walk_block, walk_offset, &end_block, &end_offset, &ended);
	walk_block = end_block;
	walk_offset = end_offset;
	if (ended) {
		walk_done = true;
	}
}

// How many recorded pages begin before the position (`inclusive`: at or
// before it).
static int walk_starts_before(uint32_t block, uint32_t offset, bool inclusive) {
	int n = 0;
	while (n < walk_pages) {
		int cmp = position_cmp(walk_starts[n].block, walk_starts[n].offset, block, offset);
		if (cmp > 0 || (cmp == 0 && !inclusive)) {
			break;
		}
		n++;
	}
	return n;
}

// Puts the pages the walk found before the first entry of the trail -- or
// before the page on screen, when the trail is empty -- in front of the trail,
// so turning back from where the reader arrived goes through them.
static void walk_fill_trail(void) {
	uint32_t block = page_stack_depth > 0 ? page_stack[0].block : page_block;
	uint32_t offset = page_stack_depth > 0 ? page_stack[0].offset : page_offset;
	int before = walk_starts_before(block, offset, false);
	if (before <= 0) {
		return;
	}
	if (before + page_stack_depth > PAGE_STACK_MAX) {
		before = PAGE_STACK_MAX - page_stack_depth;
	}
	memmove(&page_stack[before], &page_stack[0], (size_t)page_stack_depth * sizeof(page_stack[0]));
	for (int i = 0; i < before; i++) {
		page_stack[i].block = walk_starts[i].block;
		page_stack[i].offset = walk_starts[i].offset;
	}
	page_stack_depth += before;
}

static void anchor_pages_before(int pages_in_chapter);

static void count_timer_cb(lv_timer_t *timer) {
	(void)timer;
	// Not while a page slides: the tick would take its frames.
	if (!book || turning) {
		return;
	}
	uint32_t started = lv_tick_get();
	do {
		walk_page();
	} while (!walk_done && lv_tick_elaps(started) < COUNT_SLICE_MS);
	lv_obj_clean(count_box);
	if (!walk_done) {
		return;
	}

	lv_timer_pause(count_timer);
	walk_fill_trail();
	if (walk_wanted) {
		walk_wanted = false;
		page_number = walk_starts_before(page_block, page_offset, true);
		if (page_number < 1) {
			page_number = 1;
		}
		anchor_pages_before(walk_pages);
		update_status();
	}
}

// The trail behind the page on screen, when there is none: the reader arrived
// here without turning pages and now turns one back. Whatever the count has
// not reached yet is walked now, but only as far as this page.
static void walk_to_page_on_screen(void) {
	while (!walk_done && position_cmp(walk_block, walk_offset, page_block, page_offset) < 0) {
		walk_page();
	}
	lv_obj_clean(count_box);
	walk_fill_trail();
}

// How many pages of the book lie before the chapter on screen, guessed from how
// densely THIS chapter fills its pages and how many bytes the chapters before it
// hold (see ebook_chapter_weight).
//
// A guess, and the only one on the strip: counting for real would mean opening
// and laying out every earlier chapter, and the reader holds one at a time.
//
// It is made once, when the reader arrives somewhere without having read its
// way there. From then on every chapter boundary crossed moves it by the pages
// really counted, so a book read in order stays exact relative to where it was
// opened.
static void anchor_pages_before(int pages_in_chapter) {
	uint32_t chapter = ebook_chapter_index(book);
	uint64_t before = ebook_weight_before(book, chapter);
	uint32_t mine = ebook_chapter_weight(book, chapter);
	pages_before = (mine && pages_in_chapter > 0) ? (int)(before * (uint64_t)pages_in_chapter / mine) : 0;
}

// How far into the whole book this position is.
//
// The chapters are weighed by the size of their files rather than counted, so a
// two-page preface is worth two pages and not a whole chapter -- see
// ebook_chapter_weight(). A book whose chapters cannot be weighed falls back to
// counting them equal, which is the best that is left.
static int book_percent_now(uint32_t chapter, int chapter_percent) {
	uint64_t total = ebook_book_weight(book);
	if (total) {
		uint64_t before = ebook_weight_before(book, chapter);
		uint64_t into = (uint64_t)ebook_chapter_weight(book, chapter) * (uint64_t)chapter_percent / 100u;
		return (int)((before + into) * 100u / total);
	}
	uint32_t chapters = ebook_spine_count(book);
	return chapters ? (int)(((uint64_t)chapter * 100u + (uint64_t)chapter_percent) / chapters) : 0;
}

// The strip along the bottom. What is on it is the reader's choice; see
// ebookbar.h.
static void update_status(void) {
	if (!status_bar.root || !book) {
		return;
	}

	uint32_t blocks = ebook_block_count(book);
	uint32_t chapter = ebook_chapter_index(book);

	ebookbar_state_t state = {
		.chapter = chapter,
		.chapters = ebook_spine_count(book),
		.chapter_percent = blocks ? (int)((uint64_t)page_block * 100u / blocks) : 0,
		.page = 0,
		.ink = ink_colour(),
	};
	state.book_percent = book_percent_now(chapter, state.chapter_percent);
	// The page of the BOOK, which is what a page number means to a reader: the
	// pages before this chapter plus the page within it.
	state.page = page_number > 0 ? pages_before + page_number : 0;

	ebookbar_refresh(&status_bar, &state);
}

// The page number goes unknown: a position restored, a bookmark followed, a
// chapter picked, the text size changed. The count starts again from the top
// of the chapter and puts the number on the strip when it is done; until then
// the strip shows none.
//
// The walk has a box of its own, so a slide that lays the arriving page out in
// the spare box while it runs takes nothing from it.
static void page_number_recount(void) {
	page_number = 0;
	pages_before = 0;
	walk_reset();
	if (!book || !ebookbar_option(EBOOKBAR_PAGE) || turn_mode() == TURN_VERTICAL) {
		return;
	}
	walk_wanted = true;
	lv_timer_resume(count_timer);
}

static void render_page(void) {
	if (!book || !page_box) {
		return;
	}
	lay_out(page_box, page_block, page_offset, &next_block, &next_offset, &at_chapter_end);
	update_status();
	apply_colours();
}

// ---------------------------------------------------------------------------
// the chapter as one scrolling list
//
// Every block at once, and LVGL scrolls it -- the opposite of the paged modes,
// where only one screenful of objects exists. The cost is roughly a kilobyte of
// LVGL objects per block, and up to half a megabyte per picture, held for as
// long as the list is there.
//
// A chapter is one file inside the EPUB, and some books are one file. So a long
// chapter is shown in parts, each a list of its own with a button to the next
// one. Where they begin depends on the chapter alone.
//
// The chapter boundary is a button and not a gesture. Scrolling past the end to
// arrive somewhere else is the kind of thing that either fires when it should
// not or refuses to fire when it should, and in a list that already scrolls
// there is nowhere left for a gesture to mean something new.
// ---------------------------------------------------------------------------

#define NOT_A_BLOCK UINT32_MAX

#define PART_BLOCKS 400
#define PART_PICTURES 12
// A picture whose file is smaller than this is an ornament or a formula, of
// which a page may have dozens, and counts as text.
#define PICTURE_SMALL 8192u

// The blocks of the part on screen, the second one past its end.
static uint32_t part_start, part_end;

// Finds the part `page_block` is in.
static void part_find(void) {
	uint32_t count = ebook_block_count(book);
	int blocks = 0, pictures = 0;
	part_start = 0;
	for (part_end = 0; part_end < count; part_end++) {
		const ebook_block_t *b = ebook_block(book, part_end);
		bool picture = false;
		if (b->type == EBOOK_BLOCK_IMAGE) {
			char path[512];
			image_path(b, path, sizeof(path));
			picture = ebook_image_size(book, path) >= PICTURE_SMALL;
		}
		if (blocks == PART_BLOCKS || (picture && pictures == PART_PICTURES)) {
			if (part_end > page_block) {
				return;
			}
			part_start = part_end;
			blocks = pictures = 0;
		}
		blocks++;
		pictures += picture;
	}
}

static void chapter_step_cb(lv_event_t *e) {
	int step = (int)(intptr_t)lv_event_get_user_data(e);
	uint32_t index = ebook_chapter_index(book);
	if (step < 0 ? part_start > 0 : part_end < ebook_block_count(book)) {
		page_block = step < 0 ? part_start - 1u : part_end; // another part of this one
		page_offset = 0;
		show_page();
		position_save();
	} else if (step < 0 && index > 0) {
		load_chapter(index - 1u, 0, 0);
	} else if (step > 0 && index + 1u < ebook_spine_count(book)) {
		load_chapter(index + 1u, 0, 0);
	}
}

static void chapter_button(lv_obj_t *parent, const char *tag, int step) {
	lv_obj_t *btn = lv_btn_create(parent);
	lv_obj_set_width(btn, lv_pct(100));
	lv_obj_set_height(btn, 72);
	lv_obj_set_user_data(btn, (void *)(uintptr_t)NOT_A_BLOCK);
	lv_obj_set_style_bg_color(btn, ink_colour(), 0);
	lv_obj_set_style_bg_opa(btn, LV_OPA_10, 0);
	lv_obj_set_style_radius(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 0, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);
	lv_obj_set_style_margin_ver(btn, 10, 0);
	lv_obj_add_event_cb(btn, chapter_step_cb, LV_EVENT_CLICKED, (void *)(intptr_t)step);

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, tr(tag));
	lv_obj_set_style_text_color(label, ink_colour(), 0);
	lv_obj_set_style_text_font(label, &font_ui_20, 0);
	lv_obj_center(label);
}

static void render_vertical(void) {
	if (!book || !page_box) {
		return;
	}
	lv_obj_clean(page_box);

	int width = (int)g_cfg->screen_width - 2 * opt_margin;
	part_find();

	if (part_start > 0 || ebook_chapter_index(book) > 0) {
		chapter_button(page_box, part_start > 0 ? "more" : "ebookreader_previous_chapter", -1);
	}
	lv_obj_t *first_wanted = NULL;
	for (uint32_t i = part_start; i < part_end; i++) {
		lv_obj_t *obj = build_block(page_box, ebook_block(book, i), 0, UINT32_MAX, width);
		if (!obj) {
			continue;
		}
		// Which block each object is, so the scroll can be turned back into a
		// reading position and the position back into a scroll.
		lv_obj_set_user_data(obj, (void *)(uintptr_t)i);
		if (i == page_block) {
			first_wanted = obj;
		}
	}
	bool more = part_end < ebook_block_count(book);
	if (more || ebook_chapter_index(book) + 1u < ebook_spine_count(book)) {
		chapter_button(page_box, more ? "more" : "ebookreader_next_chapter", 1);
	}

	apply_colours();
	// Where the reading was left, which in this mode is a scroll position.
	lv_obj_update_layout(page_box);
	if (first_wanted) {
		// To the TOP of that block, not merely into view. lv_obj_scroll_to_view
		// scrolls the least it can, which puts the block at the BOTTOM of the
		// screen; the topmost visible block would then be an earlier one and the
		// scroll handler would write that back as the reading position.
		int32_t top = lv_obj_get_y(first_wanted);
		lv_obj_scroll_to_y(page_box, top > 0 ? top : 0, LV_ANIM_OFF);
	} else {
		lv_obj_scroll_to_y(page_box, 0, LV_ANIM_OFF);
	}
	update_status();
}

// The topmost block still on screen, which is what the reading position means
// when the chapter is one long list.
static void vertical_scrolled_cb(lv_event_t *e) {
	(void)e;
	if (!book || turn_mode() != TURN_VERTICAL) {
		return;
	}
	int32_t top = lv_obj_get_scroll_y(page_box);
	uint32_t count = lv_obj_get_child_count(page_box);
	for (uint32_t i = 0; i < count; i++) {
		lv_obj_t *child = lv_obj_get_child(page_box, i);
		uint32_t index = (uint32_t)(uintptr_t)lv_obj_get_user_data(child);
		if (index == NOT_A_BLOCK) {
			continue;
		}
		if (lv_obj_get_y(child) + lv_obj_get_height(child) > top) {
			page_block = index;
			page_offset = 0;
			break;
		}
	}
	update_status();
	position_save();
}

// ---------------------------------------------------------------------------
// turning the pages
// ---------------------------------------------------------------------------

static void show_page(void) {
	if (turn_mode() == TURN_VERTICAL) {
		render_vertical();
	} else {
		render_page();
	}
}

// `direction` as in present(): a chapter reached by reading on slides like any
// other page, a chapter picked from the list simply appears.
static bool load_chapter_dir(uint32_t spine, uint32_t block, uint32_t offset, int direction) {
	// Read on into the next chapter: the page being left was the last one of its
	// chapter -- that is why the turn crossed at all -- so its number is how many
	// pages that chapter had, and the sum carries over exactly. Worked out before
	// the chapter is opened, because opening it throws the old one away.
	bool carry = direction > 0 && block == 0 && offset == 0 && page_number > 0;
	int carried = pages_before + page_number;

	walk_reset(); // it was counting the chapter being left
	if (!ebook_open_chapter(book, spine)) {
		return false;
	}
	page_block = block;
	page_offset = offset;
	page_stack_depth = 0;

	if (carry) {
		pages_before = carried;
		page_number = 1;
	} else {
		page_number_recount();
	}
	present(direction);
	position_save();
	return true;
}

static bool load_chapter(uint32_t spine, uint32_t block, uint32_t offset) {
	return load_chapter_dir(spine, block, offset, 0);
}

// Opens `spine` at its last page.
//
// Where a chapter's last page begins cannot be remembered from last time: it
// depends on the font size, the spacing and the margins, all of which the reader
// can change between one visit and the next. So the chapter is laid out page by
// page, in the spare box, until it runs out -- and the trail of page starts is
// kept on the way, which means backing up again after this walks page by page
// instead of jumping to the top.
//
// It costs one layout of one chapter, and it happens only when a reader crosses
// a chapter boundary backwards.
static bool load_chapter_at_end(uint32_t spine) {
	walk_reset();
	if (!ebook_open_chapter(book, spine)) {
		return false;
	}
	page_stack_depth = 0;

	uint32_t block = 0, offset = 0;
	for (;;) {
		uint32_t end_block = 0, end_offset = 0;
		bool ended = false;
		lay_out(page_spare, block, offset, &end_block, &end_offset, &ended);
		if (ended) {
			break; // this page reached the end of the chapter: it is the last one
		}
		if (page_stack_depth < PAGE_STACK_MAX) {
			page_stack[page_stack_depth].block = block;
			page_stack[page_stack_depth].offset = offset;
			page_stack_depth++;
		}
		block = end_block;
		offset = end_offset;
	}
	lv_obj_clean(page_spare);

	// The walk above counted the pages on the way, so the last one's number is
	// already known and costs nothing more. Going back over a boundary, what lies
	// before the chapter just entered is what lay before the one just left, less
	// this chapter -- again a number really counted and not guessed.
	if (ebookbar_option(EBOOKBAR_PAGE) && turn_mode() != TURN_VERTICAL) {
		page_number = page_stack_depth + 1;
		pages_before -= page_number;
		if (pages_before < 0) {
			// Nothing to subtract from: the count had not been anchored in the
			// chapter being left, so it is anchored here instead.
			anchor_pages_before(page_number);
		}
	} else {
		page_number = 0;
		pages_before = 0;
	}

	page_block = block;
	page_offset = offset;
	present(-1);
	position_save();
	return true;
}

// The end of a slide: the page that left is emptied and parked, and the two
// boxes change roles. Emptied and not deleted, because the objects of a page of
// text are the expensive part and the next turn wants a box to build in.
static void slide_done(lv_anim_t *anim) {
	(void)anim;
	lv_obj_clean(page_spare);
	lv_obj_set_x(page_spare, (int32_t)g_cfg->screen_width);
	turning = false;
}

static void slide_in(int direction) {
	// The arriving page is already laid out in the spare; from here it is two
	// objects moving. `direction` is +1 when reading forward, so the new page
	// comes from the right -- from the left in a vertical book, which is read
	// towards the left.
	if (tategaki) {
		direction = -direction;
	}
	int32_t width = (int32_t)g_cfg->screen_width;
	lv_obj_set_x(page_spare, direction > 0 ? width : -width);

	lv_obj_t *leaving = page_box;
	lv_obj_t *arriving = page_spare;
	page_box = arriving;
	page_spare = leaving;
	turning = true;

	lv_anim_t out;
	lv_anim_init(&out);
	lv_anim_set_var(&out, leaving);
	lv_anim_set_exec_cb(&out, (lv_anim_exec_xcb_t)lv_obj_set_x);
	lv_anim_set_values(&out, 0, direction > 0 ? -width : width);
	lv_anim_set_duration(&out, TURN_ANIM_MS);
	lv_anim_set_path_cb(&out, lv_anim_path_ease_out);
	lv_anim_start(&out);

	lv_anim_t in;
	lv_anim_init(&in);
	lv_anim_set_var(&in, arriving);
	lv_anim_set_exec_cb(&in, (lv_anim_exec_xcb_t)lv_obj_set_x);
	lv_anim_set_values(&in, direction > 0 ? width : -width, 0);
	lv_anim_set_duration(&in, TURN_ANIM_MS);
	lv_anim_set_path_cb(&in, lv_anim_path_ease_out);
	// The tidying hangs off the arriving page, which is the one that finishes
	// at a known place; hanging it off both would run it twice.
	lv_anim_set_completed_cb(&in, slide_done);
	lv_anim_start(&in);
}

// Puts whatever is at page_block/page_offset on screen.
//
// `direction` is +1 or -1 when the reader is moving through the book and 0 when
// they have jumped to somewhere unrelated -- a chapter picked from the list, a
// bookmark, the book being opened. Only the slide cares, and only a move has a
// direction to slide in.
static void present(int direction) {
	if (turn_mode() != TURN_SLIDE || direction == 0) {
		show_page();
		return;
	}
	lay_out(page_spare, page_block, page_offset, &next_block, &next_offset, &at_chapter_end);
	apply_colours();
	slide_in(direction);
	update_status();
}

// Moves the reading position to `block`/`offset` and shows it.
static void turn_to(uint32_t block, uint32_t offset, int direction) {
	page_block = block;
	page_offset = offset;
	present(direction);
	position_save();
}

static void page_next(void) {
	if (!book || turning) {
		return;
	}
	if (at_chapter_end) {
		uint32_t next = ebook_chapter_index(book) + 1u;
		if (next < ebook_spine_count(book)) {
			load_chapter_dir(next, 0, 0, +1);
		}
		return;
	}
	if (page_stack_depth < PAGE_STACK_MAX) {
		page_stack[page_stack_depth].block = page_block;
		page_stack[page_stack_depth].offset = page_offset;
		page_stack_depth++;
	}
	if (page_number > 0) {
		page_number++;
	}
	turn_to(next_block, next_offset, +1);
}

static void page_prev(void) {
	if (!book || turning) {
		return;
	}
	if (page_stack_depth == 0 && (page_block > 0 || page_offset > 0)) {
		walk_to_page_on_screen();
	}
	if (page_stack_depth > 0) {
		page_stack_depth--;
		if (page_number > 1) {
			page_number--;
		}
		turn_to(page_stack[page_stack_depth].block, page_stack[page_stack_depth].offset, -1);
		return;
	}
	// The start of the chapter, with nothing behind it: the chapter before, at
	// its LAST page -- which is the page that actually comes before this one.
	uint32_t index = ebook_chapter_index(book);
	if (index > 0) {
		load_chapter_at_end(index - 1u);
	}
}

// ---------------------------------------------------------------------------
// the gestures
// ---------------------------------------------------------------------------

// How long a press has to last to be a press and not a tap.
#define LONG_PRESS_MS 600

// Where a tap turns a page. Left of the first and right of the second, as
// percentages of the width; between them a tap does nothing at all, which is the
// room the long press needs -- a reader holding still in the middle to open the
// menu must not turn a page when the finger comes off.
#define TAP_BACK_UNTIL_PCT 36
#define TAP_NEXT_FROM_PCT 64

// And where a long press opens the menu: the middle half across and the middle
// two thirds down. Wider than the dead band above on purpose, because a hold is
// already told apart by how long it lasts, and the alternative is a reader
// pressing and pressing and nothing happening.
#define CENTRE_FRACTION_W 4
#define CENTRE_FRACTION_H 3

// Where a double tap saves a bookmark: the top of the page, across the same
// middle band a single tap does nothing in. It has to be inside that band --
// two taps on the right edge are two page turns, and they must stay two page
// turns.
#define BOOKMARK_ZONE_HEIGHT_PCT 25
// How long after the first tap the second still counts as the same gesture.
#define DOUBLE_TAP_MS 400

static bool in_the_bookmark_zone(const lv_point_t *p) {
	int32_t w = (int32_t)g_cfg->screen_width;
	int32_t h = (int32_t)g_cfg->screen_height;
	return p->y < h * BOOKMARK_ZONE_HEIGHT_PCT / 100 && p->x >= w * TAP_BACK_UNTIL_PCT / 100 &&
		   p->x <= w * TAP_NEXT_FROM_PCT / 100;
}

// The first line of what is on the page, so the list of bookmarks reads as
// places in a book and not as three numbers. Taken from the page's first block
// at the offset the page starts at, which is exactly the text under the
// reader's eye when the finger came down.
static void page_snippet(char *out, size_t out_size) {
	out[0] = '\0';
	if (!book || page_block >= ebook_block_count(book)) {
		return;
	}
	const ebook_block_t *b = ebook_block(book, page_block);
	if (!b->span_count) {
		return;
	}
	const char *pool = ebook_chapter_text(book);
	const ebook_span_t *sp = ebook_span(book, b->first_span);

	// page_offset counts from the start of the block, and the first span starts
	// there too, so a page that begins mid-paragraph begins mid-span.
	uint32_t skip = page_offset < sp->length ? page_offset : 0;
	uint32_t len = sp->length - skip;
	if (len > out_size - 1) {
		len = (uint32_t)out_size - 1;
		while (len > 0 && (pool[sp->offset + skip + len] & 0xC0) == 0x80) {
			len--; // not in the middle of a character
		}
	}
	memcpy(out, pool + sp->offset + skip, len);
	out[len] = '\0';

	// A snippet with a newline in it would be two lines in a one-line row.
	for (char *c = out; *c; c++) {
		if (*c == '\n' || *c == '\r') {
			*c = ' ';
		}
	}
}

static void save_bookmark(void) {
	if (!book) {
		return;
	}
	char text[BOOKMARK_TEXT_MAX];
	page_snippet(text, sizeof(text));
	switch (bookmark_add(ebook_path(book), ebook_chapter_index(book), page_block, page_offset, text)) {
	case BOOKMARK_SAVED:
		toast_glyph(&icon_bookmark_check, "ebookreader_bookmark_saved");
		break;
	case BOOKMARK_DUPLICATE:
		toast_plain("ebookreader_bookmark_duplicate");
		break;
	default: // no room, in the book or in the settings
		toast_error("audiobook_bookmark_failed");
		break;
	}
}

static bool in_the_centre(const lv_point_t *p) {
	int32_t w = (int32_t)g_cfg->screen_width;
	int32_t h = (int32_t)g_cfg->screen_height;
	return LV_ABS(p->x - w / 2) < w / CENTRE_FRACTION_W && LV_ABS(p->y - h / 2) < h / CENTRE_FRACTION_H;
}

static void page_pressed_cb(lv_event_t *e) {
	static lv_point_t start;
	static uint32_t pressed_at;
	static bool tracking;
	// The tap before this one, for telling a double tap from two taps.
	static uint32_t last_tap_at;
	static lv_point_t last_tap_at_point;

	lv_indev_t *indev = lv_indev_active();
	if (!indev) {
		return;
	}
	lv_event_code_t code = lv_event_get_code(e);

	if (code == LV_EVENT_PRESSED) {
		lv_indev_get_point(indev, &start);
		pressed_at = lv_tick_get();
		tracking = true;
		return;
	}
	if (!tracking || code == LV_EVENT_PRESSING) {
		return;
	}
	if (code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) {
		return;
	}
	tracking = false;
	if (code == LV_EVENT_PRESS_LOST) {
		return;
	}

	lv_point_t end;
	lv_indev_get_point(indev, &end);
	int dx = end.x - start.x;
	int dy = end.y - start.y;
	bool moved = LV_ABS(dx) > 20 || LV_ABS(dy) > 20;

	// Two quick taps at the top, in the middle: a bookmark. Checked before
	// everything else because the band it lives in is one where a single tap
	// does nothing, so there is nothing for it to take away.
	if (!moved && in_the_bookmark_zone(&end)) {
		bool soon = lv_tick_elaps(last_tap_at) < DOUBLE_TAP_MS;
		bool near = LV_ABS(end.x - last_tap_at_point.x) < 60 && LV_ABS(end.y - last_tap_at_point.y) < 60;
		if (last_tap_at && soon && near) {
			last_tap_at = 0; // a third tap starts a new pair, not a second bookmark
			save_bookmark();
			return;
		}
		last_tap_at = lv_tick_get();
		last_tap_at_point = end;
		return;
	}
	last_tap_at = 0;

	// Held still: the menu, if it was held in the middle. Either way a hold
	// never turns a page -- someone who holds a finger down meant something by
	// it, and turning a page when they give up is the wrong answer to both.
	if (!moved && lv_tick_elaps(pressed_at) > LONG_PRESS_MS) {
		if (in_the_centre(&end)) {
			menu_open();
		}
		return;
	}

	// From here on it is about turning pages, which the vertical mode does not
	// do: there a finger that moved was scrolling and a finger that did not was
	// nothing at all.
	if (turn_mode() == TURN_VERTICAL) {
		return;
	}

	// A sideways drag turns the page the way it is dragged. A vertical book is
	// read towards the left, so there the drag to the right is the next page.
	int forward_dx = tategaki ? -dx : dx;
	if (forward_dx < -40 && LV_ABS(dx) > LV_ABS(dy)) {
		page_next();
		return;
	}
	if (forward_dx > 40 && LV_ABS(dx) > LV_ABS(dy)) {
		page_prev();
		return;
	}
	if (moved) {
		return; // a drag that went nowhere in particular
	}

	// A tap: left edge back, right edge forward, and a band down the middle
	// that does nothing. The two edges are more than a third of the width each,
	// so neither has to be aimed at.
	// Mirrored in a vertical book: the next page is on the left.
	int32_t w = (int32_t)g_cfg->screen_width;
	if (end.x < w * TAP_BACK_UNTIL_PCT / 100) {
		if (tategaki) {
			page_next();
		} else {
			page_prev();
		}
	} else if (end.x > w * TAP_NEXT_FROM_PCT / 100) {
		if (tategaki) {
			page_prev();
		} else {
			page_next();
		}
	}
}

// ---------------------------------------------------------------------------
// the menu
//
// A long press in the middle brings up the veil the pop-overs use and a band
// over the lower part of the page, with three words on it: the chapters, how the
// text is set, and how the book looks. The top of the page stays in view, which
// is where a change of the text shows. A tap on the veil puts it all away.
// ---------------------------------------------------------------------------

#define BAND_TOP 240
#define BAND_WORDS_HEIGHT 62 // with the air over and under the words
#define BAND_BODY_HEIGHT 392
#define BAND_BUTTON_TOP 472

typedef enum {
	SECTION_CHAPTERS = 0,
	SECTION_FONT,
	SECTION_THEME,
	SECTION_COUNT,
} section_t;
static const char *const SECTION_TAGS[SECTION_COUNT] = {"chapters", "ebookreader_font_settings", "ebookreader_book_theme"};

static lv_obj_t *menu_veil;
static pivothead_t menu_words; // the strip alone: a book has no heading
static lv_obj_t *menu_body;
static section_t menu_section = SECTION_CHAPTERS;

// How many entries the list on the band has; none while it is not there.
static uint32_t chapters_total;
static bool chapters_from_toc; // its own index, or the spine standing in for one

static void build_chapters(void);
static void build_font(void);
static void build_theme(void);

static void menu_clear(void) {
	chapters_total = 0; // before its rows go: clearing the body scrolls it
	pivothead_slide(menu_body, 0);
	lv_obj_clean(menu_body);
}

static void menu_close(void) {
	if (menu_veil) {
		lv_obj_set_hidden(menu_veil, true);
		// What is on it is worth not keeping around while a book is being read.
		menu_clear();
	}
}

static void section_show(section_t which, bool slide) {
	menu_clear();
	menu_section = which;
	pivothead_light(&menu_words, SECTION_TAGS, which, slide);
	lv_obj_scroll_to_y(menu_body, 0, LV_ANIM_OFF);
	switch (which) {
	case SECTION_FONT:
		build_font();
		break;
	case SECTION_THEME:
		build_theme();
		break;
	default:
		build_chapters();
		break;
	}
}

static void menu_open(void) {
	if (!menu_veil || !book) {
		return;
	}
	lv_obj_set_hidden(menu_veil, false);
	lv_obj_move_foreground(menu_veil);
	section_show(SECTION_CHAPTERS, false);
}

static void menu_veil_cb(lv_event_t *e) {
	(void)e;
	menu_close();
}

static void section_turned_cb(void *from) {
	if (!lv_obj_is_hidden(menu_veil)) {
		section_show(menu_section, true);
		pivothead_slide(menu_body, (int)(intptr_t)from);
	}
}

static bool section_turn(int step, bool now) {
	int to = (int)menu_section + step;
	bool there = to >= 0 && to < SECTION_COUNT;
	if (there && now) {
		// Not here: the drag may have started on a row, and the event it ends with
		// is still on its way through that row's parents.
		menu_section = (section_t)to;
		lv_async_call(section_turned_cb, (void *)(intptr_t)((step > 0 ? 1 : -1) * lv_obj_get_width(menu_body) / 3));
	}
	return there;
}

static void word_clicked_cb(lv_event_t *e) {
	int which = (int)(intptr_t)lv_event_get_user_data(e);
	if (which != (int)menu_section) {
		section_turn(which - (int)menu_section, true);
	}
}

// The way out of the book. It has to be in here and not on the screen edge: a
// sideways drag turns a page, so the swipe that leaves every other page of this
// player is the one gesture the reader cannot have.
static void close_book_cb(lv_event_t *e) {
	(void)e;
	menu_close();
	back_btn_cb(NULL); // what the chevron would do, which is not drawn here
}

// ---------------------------------------------------------------------------
// the chapter list
// ---------------------------------------------------------------------------

// A small set of rows rides the scroll position: an index can have two thousand
// entries, and all the reader waits on is the few in view.
#define CHAPTER_ROW_HEIGHT 72 // two lines of the smaller size
#define CHAPTER_ROW_POOL 8
// A sub-entry is indented rather than given a smaller font: at this size a
// smaller font is a font nobody can read. Deeper than this it stays where it is,
// or there would be no room left for its name.
#define CHAPTER_INDENT 18
#define CHAPTER_DEPTH_MAX 6

typedef struct {
	lv_obj_t *button, *name;
	int index; // the place in the list, -1 for none
} chapter_row_t;
static chapter_row_t chapter_rows[CHAPTER_ROW_POOL];
static int chapter_current; // the entry the page on screen belongs to, -1 for none

static void chapter_pick_cb(lv_event_t *e) {
	const chapter_row_t *row = lv_event_get_user_data(e);
	if (pivothead_swiped() || row->index < 0 || row->index >= (int)chapters_total) {
		return;
	}
	uint32_t spine = chapters_from_toc ? ebook_toc(book, (uint32_t)row->index)->spine : (uint32_t)row->index;
	menu_close();
	load_chapter(spine, 0, 0);
}

static void chapter_bind(chapter_row_t *row, int index) {
	if (row->index == index) {
		return;
	}
	row->index = index;
	lv_obj_set_hidden(row->button, index < 0);
	if (index < 0) {
		return;
	}
	// A book with no table of contents still has chapters: the spine is the
	// list, and a numbered entry is better than an empty panel.
	char number[64];
	const char *label = number;
	int indent = 0;
	if (chapters_from_toc) {
		const ebook_toc_entry_t *entry = ebook_toc(book, (uint32_t)index);
		label = entry->label;
		indent = LV_MIN(entry->depth, CHAPTER_DEPTH_MAX) * CHAPTER_INDENT;
	} else {
		snprintf(number, sizeof(number), "%s %d", tr("chapter"), index + 1);
	}
	lv_obj_set_y(row->button, index * CHAPTER_ROW_HEIGHT);
	lv_obj_set_style_pad_left(row->button, indent, 0);
	metrolist_name(row->name, label, (int)g_cfg->screen_width - 2 * SETTINGSROW_LEFT - indent, 2);
	lv_obj_remove_style(row->name, &theme_style_accent_text, 0);
	if (index == chapter_current) {
		lv_obj_add_style(row->name, &theme_style_accent_text, 0);
	}
}

static void chapters_window(void) {
	int total = (int)chapters_total;
	int first = lv_obj_get_scroll_y(menu_body) / CHAPTER_ROW_HEIGHT - 1; // one above what is in view
	first = LV_MAX(LV_MIN(first, total - CHAPTER_ROW_POOL), 0);
	for (int i = first; i < first + CHAPTER_ROW_POOL; i++) {
		chapter_bind(&chapter_rows[i % CHAPTER_ROW_POOL], i < total ? i : -1);
	}
}

static void menu_scrolled_cb(lv_event_t *e) {
	(void)e;
	if (chapters_total) {
		chapters_window();
	}
}

// The index names files and not places in them, so of several entries for the
// file being read it is the first; a file without one belongs to the entry
// before it.
static int chapter_of_page(void) {
	uint32_t spine = ebook_chapter_index(book);
	if (!chapters_from_toc) {
		return (int)spine;
	}
	int found = -1;
	for (uint32_t i = 0; i < chapters_total; i++) {
		uint32_t at = ebook_toc(book, i)->spine;
		if (at == spine) {
			return (int)i;
		}
		if (at < spine) {
			found = (int)i;
		}
	}
	return found;
}

static void build_chapters(void) {
	uint32_t total = ebook_toc_count(book);
	chapters_from_toc = total > 0;
	if (!chapters_from_toc) {
		total = ebook_spine_count(book);
	}

	lv_obj_t *canvas = lv_obj_create(menu_body);
	lv_obj_remove_style_all(canvas);
	lv_obj_set_size(canvas, lv_pct(100), (int32_t)total * CHAPTER_ROW_HEIGHT);
	lv_obj_set_scrollable(canvas, false);
	lv_obj_set_event_bubble(canvas, true);
	for (int i = 0; i < CHAPTER_ROW_POOL; i++) {
		chapter_row_t *row = &chapter_rows[i];
		row->button = metrolist_row(canvas, CHAPTER_ROW_HEIGHT, chapter_pick_cb, row);
		row->name = lv_label_create(row->button);
		lv_label_set_long_mode(row->name, LV_LABEL_LONG_DOT);
		lv_obj_set_flex_grow(row->name, 1);
		row->index = -2;
	}

	// Open on the chapter being read, with the one before it above.
	chapters_total = total;
	chapter_current = chapter_of_page();
	lv_obj_update_layout(menu_body);
	lv_obj_scroll_to_y(menu_body, LV_MAX(chapter_current - 1, 0) * CHAPTER_ROW_HEIGHT, LV_ANIM_OFF);
	chapters_window();
}

// ---------------------------------------------------------------------------
// how the text is set
// ---------------------------------------------------------------------------

// The four things about how the text is set. One table rather than four copies
// of the same function: they differ only in their limits and in what has to be
// redone when they change.
typedef enum {
	OPT_SIZE = 0,
	OPT_LINE,
	OPT_MARGIN,
	OPT_WORD,
	OPT_COUNT,
} text_option_t;

typedef struct {
	const char *key; // in the reader's config file
	int *value;
	int min, max;
} text_option_def_t;

// The names, in their own plain array rather than as a field of the struct
// below. tools/extract_strings.py finds a tag that reaches tr() through an index
// only by being told the array's name (its TABLES list), and it can read an
// array of strings but not a field of an array of structs, so these cannot be
// folded in there.
static const char *const stepper_tags[OPT_COUNT] = {"ebookreader_text_size", "ebookreader_line_spacing", "ebookreader_page_margins", "ebookreader_word_spacing"};

static const text_option_def_t TEXT_OPTIONS[OPT_COUNT] = {
	{"font_size", &opt_size, READER_SIZE_MIN, READER_SIZE_MAX},
	{"line_space", &opt_line, READER_LINE_MIN, READER_LINE_MAX},
	{"margin", &opt_margin, READER_MARGIN_MIN, READER_MARGIN_MAX},
	{"word_space", &opt_word, READER_WORD_MIN, READER_WORD_MAX},
};

#define STEPPER_ROW_HEIGHT 72
#define STEPPER_WIDTH 56 // of each button, and of the value between them

// The label between the two buttons: a value at the end of the row's name reads
// as part of the name, and the thing the buttons change should be the thing
// between them.
static lv_obj_t *stepper_values[OPT_COUNT];

static void steppers_refresh(void) {
	for (int i = 0; i < OPT_COUNT; i++) {
		if (stepper_values[i]) {
			lv_label_set_text_fmt(stepper_values[i], "%d", *TEXT_OPTIONS[i].value);
		}
	}
}

static void option_cb(lv_event_t *e) {
	// The option and the direction packed into one pointer: the row builds two
	// buttons and they differ only in the sign.
	int packed = (int)(intptr_t)lv_event_get_user_data(e);
	int which = packed >> 1;
	int step = (packed & 1) ? 1 : -1;
	if (which < 0 || which >= OPT_COUNT || pivothead_swiped()) {
		return;
	}

	const text_option_def_t *def = &TEXT_OPTIONS[which];
	int want = *def->value + step;
	if (want < def->min || want > def->max) {
		return;
	}
	*def->value = want;
	config_store_set_int(config_ebook_store(), "ebook", def->key, want);
	config_store_save(config_ebook_store());

	if (which == OPT_SIZE) {
		ebookfonts_set_size(opt_size);
	} else if (which == OPT_MARGIN) {
		lv_obj_set_style_pad_all(page_box, opt_margin, 0);
		lv_obj_set_style_pad_all(page_spare, opt_margin, 0);
	}

	// The reading position survives all four because it is a character offset
	// and not a pixel one: the same word stays at the top of the page. The trail
	// of page starts behind it does not, because every one of these changes
	// where a page ends -- and neither does the page number, for the same reason.
	page_stack_depth = 0;
	page_number_recount();
	show_page();
	steppers_refresh();
}

static void stepper_button(lv_obj_t *row, const char *glyph, int which, bool up) {
	lv_obj_t *btn = lv_button_create(row);
	lv_obj_remove_style_all(btn);
	lv_obj_set_size(btn, STEPPER_WIDTH, STEPPER_WIDTH);
	lv_obj_set_style_opa(btn, LV_OPA_50, LV_STATE_PRESSED);
	lv_obj_set_event_bubble(btn, true); // a swipe to another word may start on it
	lv_obj_add_event_cb(btn, option_cb, LV_EVENT_CLICKED, (void *)(intptr_t)((which << 1) | (up ? 1 : 0)));

	lv_obj_t *label = lv_label_create(btn);
	lv_label_set_text(label, glyph);
	lv_obj_add_style(label, &theme_style_text, 0);
	lv_obj_set_style_text_font(label, fonts_metro_row(), 0);
	lv_obj_center(label);
}

// A row: the name, then minus, the value, plus.
static void stepper_row(lv_obj_t *parent, int which) {
	lv_obj_t *row = lv_obj_create(parent);
	settingsrow_plain(row);
	lv_obj_set_height(row, STEPPER_ROW_HEIGHT);
	lv_obj_set_style_pad_ver(row, 0, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	char text[128];
	metro_lower(tr(stepper_tags[which]), text, sizeof(text));
	lv_obj_t *name = lv_label_create(row);
	lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
	lv_obj_set_flex_grow(name, 1);
	metrolist_name(name, text, (int)g_cfg->screen_width - 2 * SETTINGSROW_LEFT - 3 * STEPPER_WIDTH, 2);

	stepper_button(row, "−", which, false);

	lv_obj_t *value = lv_label_create(row);
	lv_obj_set_style_text_font(value, fonts_metro_row(), 0);
	lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
	// Wide enough for two digits at any of the four, so the minus does not walk
	// left and right as the number changes beside it.
	lv_obj_set_width(value, STEPPER_WIDTH);

	stepper_button(row, "+", which, true);
	stepper_values[which] = value;
}

static void build_font(void) {
	for (int i = 0; i < OPT_COUNT; i++) {
		stepper_values[i] = NULL;
		stepper_row(menu_body, i);
	}
	steppers_refresh();

	if (!ebookfonts_present()) {
		// Said plainly: a reader quietly using the interface font looks like a
		// reader with a bug, and the fix is to put the files on the card.
		lv_obj_t *note = lv_label_create(menu_body);
		lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
		lv_obj_set_width(note, lv_pct(100));
		lv_obj_add_style(note, &theme_style_text_dim, 0);
		lv_obj_set_style_text_font(note, fonts_metro_line(), 0);
		lv_label_set_text(note, tr("ebookreader_bookerly_missing"));
	}
}

// ---------------------------------------------------------------------------
// how the book looks, and how a page gives way to the next
// ---------------------------------------------------------------------------

static lv_obj_t *theme_pills[3];
static lv_obj_t *turn_pills[3];

static void choices_refresh(lv_obj_t *const *pills, int chosen) {
	for (int i = 0; i < 3; i++) {
		settingsrow_pill_active(pills[i], i == chosen);
	}
}

static void theme_cb(lv_event_t *e) {
	reader_theme_t want = (reader_theme_t)(intptr_t)lv_event_get_user_data(e);
	if (want == opt_theme || pivothead_swiped()) {
		return;
	}
	opt_theme = want;
	config_store_set_int(config_ebook_store(), "ebook", "theme", (int)opt_theme);
	config_store_save(config_ebook_store());
	choices_refresh(theme_pills, opt_theme);
	show_page();
}

static void turn_cb(lv_event_t *e) {
	turn_mode_t want = (turn_mode_t)(intptr_t)lv_event_get_user_data(e);
	if (want == opt_turn || pivothead_swiped()) {
		return;
	}
	bool was_list = turn_mode() == TURN_VERTICAL;
	opt_turn = want;
	bool now_list = turn_mode() == TURN_VERTICAL;

	config_store_set_int(config_ebook_store(), "ebook", "turn", (int)opt_turn);
	config_store_save(config_ebook_store());
	choices_refresh(turn_pills, opt_turn);

	// Whatever the slide was doing, it is not doing it any more.
	lv_anim_delete(page_box, NULL);
	lv_anim_delete(page_spare, NULL);
	turning = false;
	lv_obj_clean(page_spare);
	lv_obj_set_x(page_box, 0);
	lv_obj_set_x(page_spare, (int32_t)g_cfg->screen_width);

	if (was_list == now_list) {
		// Instant and Slide paginate identically -- they differ only in how the
		// page arrives -- so the page on screen is already the right page and the
		// trail behind it is still true. Re-rendering here would make the book
		// appear to turn a page by itself the moment the mode changed.
		return;
	}

	// Crossing between pages and one long list. The trail means nothing in
	// either direction, and a scroll position is a block rather than a
	// character into one, so the block stays and the offset goes.
	page_stack_depth = 0;
	page_offset = 0;
	if (now_list) {
		lv_obj_set_scrollable(page_box, true);
	} else {
		lv_obj_set_scrollable(page_box, false);
		lv_obj_scroll_to_y(page_box, 0, LV_ANIM_OFF);
	}
	// One long list has no pages; going back to pages means counting again.
	page_number_recount();
	show_page();
}

static lv_obj_t *choice(lv_obj_t *pills, const char *tag, int value, lv_event_cb_t cb) {
	lv_obj_t *pill = settingsrow_pill(pills, tag, value, cb);
	lv_obj_set_event_bubble(pill, true); // as the steppers
	return pill;
}

static void build_theme(void) {
	lv_obj_t *pills = NULL;
	settingsrow_pills(menu_body, "ebookreader_reading_theme", &pills);
	theme_pills[0] = choice(pills, "ebookreader_theme_paper", THEME_LIGHT, theme_cb);
	theme_pills[1] = choice(pills, "ebookreader_theme_sepia", THEME_SEPIA, theme_cb);
	theme_pills[2] = choice(pills, "ebookreader_theme_night", THEME_DARK, theme_cb);
	choices_refresh(theme_pills, opt_theme);

	settingsrow_pills(menu_body, "ebookreader_page_turn", &pills);
	turn_pills[0] = choice(pills, "ebookreader_turn_instant", TURN_INSTANT, turn_cb);
	turn_pills[1] = choice(pills, "ebookreader_turn_slide", TURN_SLIDE, turn_cb);
	turn_pills[2] = choice(pills, "ebookreader_turn_vertical", TURN_VERTICAL, turn_cb);
	choices_refresh(turn_pills, opt_turn);
}

// ---------------------------------------------------------------------------
// building the menu
// ---------------------------------------------------------------------------

static void build_menu(gui_config_t *cfg) {
	// The same veil the pop-overs put over a page, for the same reason: what is
	// underneath stays visible and every tap that misses the menu closes it.
	menu_veil = lv_obj_create(ebookreader_screen);
	dialog_veil(menu_veil);
	lv_obj_add_event_cb(menu_veil, menu_veil_cb, LV_EVENT_CLICKED, NULL);

	lv_obj_t *band = lv_obj_create(menu_veil);
	lv_obj_remove_style_all(band);
	lv_obj_add_style(band, &theme_style_screen, 0);
	lv_obj_set_size(band, cfg->screen_width, cfg->screen_height - BAND_TOP);
	lv_obj_set_pos(band, 0, BAND_TOP);
	lv_obj_set_scrollable(band, false);

	lv_obj_t *words = menu_words.strip = lv_obj_create(band);
	lv_obj_remove_style_all(words);
	lv_obj_set_size(words, lv_pct(100), BAND_WORDS_HEIGHT);
	lv_obj_set_flex_flow(words, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(words, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_left(words, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_top(words, 8, 0);
	lv_obj_set_style_pad_column(words, 24, 0);
	lv_obj_set_scroll_dir(words, LV_DIR_HOR);
	for (int i = 0; i < SECTION_COUNT; i++) {
		pivothead_add_word(&menu_words, word_clicked_cb, (void *)(intptr_t)i);
		lv_obj_set_style_text_font(lv_obj_get_child(words, i), fonts_metro_row(), 0); // not the size of a page's
	}

	menu_body = lv_obj_create(band);
	lv_obj_set_size(menu_body, lv_pct(100), BAND_BODY_HEIGHT);
	lv_obj_set_pos(menu_body, 0, BAND_WORDS_HEIGHT + 10);
	lv_obj_set_style_bg_opa(menu_body, 0, 0);
	lv_obj_set_style_border_width(menu_body, 0, 0);
	lv_obj_set_style_radius(menu_body, 0, 0);
	lv_obj_set_style_pad_hor(menu_body, SETTINGSROW_LEFT, 0);
	lv_obj_set_style_pad_ver(menu_body, 0, 0);
	lv_obj_set_style_pad_row(menu_body, 0, 0);
	lv_obj_set_flex_flow(menu_body, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_scroll_dir(menu_body, LV_DIR_VER);
	lv_obj_add_event_cb(menu_body, menu_scrolled_cb, LV_EVENT_SCROLL, NULL);
	pivothead_swipe(menu_body, section_turn);

	// Leaving is not a fourth thing to look at while reading, but it has to be
	// somewhere and this is the only panel the reader has.
	lv_obj_t *leave = dialog_button(band, "ebookreader_close_the_book", false, close_book_cb, NULL);
	lv_obj_set_width(leave, (int32_t)cfg->screen_width - 2 * SETTINGSROW_LEFT);
	lv_obj_set_pos(leave, SETTINGSROW_LEFT, BAND_BUTTON_TOP);
}

// A page of a book is looked at for minutes without a finger touching the glass,
// which is exactly what the screen timeout is for, so the screen is held on
// while the reader is up. But only so long: a book put down open would keep it
// on, and the player from switching off, until the battery is empty.
#define UNTOUCHED_MAX_MS (10u * 60u * 1000u)

static lv_timer_t *hold_timer; // runs while a book is open
static bool screen_held;
static uint32_t let_go_at;

static void hold_screen(bool hold) {
	if (hold != screen_held) {
		screen_held = hold;
		power_hold_screen_on(hold);
		let_go_at = lv_tick_get();
	}
}

static void hold_timer_cb(lv_timer_t *timer) {
	if (!book) {
		lv_timer_pause(timer);
		return;
	}
	uint32_t untouched = lv_display_get_inactive_time(NULL);
	if (screen_held) {
		hold_screen(untouched < UNTOUCHED_MAX_MS);
	} else if (untouched + 1000u < lv_tick_elaps(let_go_at)) {
		hold_screen(true); // touched, or woken, since: letting go counts as a touch
	}
}

// The page of a book wants the whole panel: the clock and the battery are
// forty-four rows of something else to look at, and the chevron sits exactly
// where the first line of text begins. Both come back when the book is put
// down.
static void reader_loaded_cb(lv_event_t *e) {
	(void)e;
	topbar_set_hidden(true);
	back_btn_force_hidden(true);
}

static void reader_unloaded_cb(lv_event_t *e) {
	(void)e;
	back_btn_force_hidden(false);
	topbar_set_hidden(false);

	// Everything the book owns goes here, and in this order: the objects that
	// point at the fonts first, then the fonts, then the book. The other way
	// round is a label drawing from a face that has been destroyed.
	lv_anim_delete(page_box, NULL);
	lv_anim_delete(page_spare, NULL);
	turning = false;
	walk_reset();
	if (page_box) {
		lv_obj_clean(page_box);
	}
	if (page_spare) {
		lv_obj_clean(page_spare);
	}
	menu_close();
	for (int i = 0; i < OPT_COUNT; i++) {
		stepper_values[i] = NULL;
	}
	theme_pills[0] = theme_pills[1] = theme_pills[2] = NULL;
	turn_pills[0] = turn_pills[1] = turn_pills[2] = NULL;
	ebookfonts_close();
	if (book) {
		position_save();
		ebook_log_memory(book, "before closing");
		ebook_close(book);
		book = NULL;
		ebook_log_memory(NULL, "closed");
	}
	lv_timer_pause(hold_timer);
	hold_screen(false);
}

// Where the next open should land, when it is not "wherever it was left". Set
// by ebookreader_open_at() and consumed by the open it belongs to: a bookmark
// names a place, and the place has to survive the call that opens the book.
static bool want_position;
static uint32_t want_spine, want_block, want_offset;

void ebookreader_open_at(const char *path, uint32_t spine, uint32_t block, uint32_t offset) {
	want_position = true;
	want_spine = spine;
	want_block = block;
	want_offset = offset;
	ebookreader_open(path);
}

void ebookreader_open(const char *path) {
	if (!path || !path[0]) {
		return;
	}
	if (book) {
		ebook_close(book);
		book = NULL;
	}

	book = ebook_open(path);
	if (!book) {
		want_position = false; // it was for this open and this open is not happening
		gui_notify_popup("ebookreader_open_failed");
		return;
	}

	// Which book was read last, for the shelf. Written out with the position.
	char key[24];
	bookmark_key(path, key, sizeof(key));
	config_store_set(config_ebook_store(), "ebook", "last", key);

	opt_size = (int)config_store_get_int(config_ebook_store(), "ebook", "font_size", 20);
	opt_line = (int)config_store_get_int(config_ebook_store(), "ebook", "line_space", 4);
	opt_margin = (int)config_store_get_int(config_ebook_store(), "ebook", "margin", 20);
	opt_word = (int)config_store_get_int(config_ebook_store(), "ebook", "word_space", 0);
	if (opt_word < READER_WORD_MIN || opt_word > READER_WORD_MAX) {
		opt_word = 0;
	}
	opt_theme = (reader_theme_t)config_store_get_int(config_ebook_store(), "ebook", "theme", THEME_LIGHT);
	opt_turn = (turn_mode_t)config_store_get_int(config_ebook_store(), "ebook", "turn", TURN_INSTANT);
	if (opt_size < READER_SIZE_MIN || opt_size > READER_SIZE_MAX) {
		opt_size = 20;
	}
	if (opt_turn > TURN_VERTICAL) {
		opt_turn = TURN_INSTANT;
	}

	tategaki = ebook_is_vertical(book);
	ebookfonts_open(g_cfg->sd_root_path, opt_size, ebook_is_japanese(book));
	choose_word_gap();

	// The strip may have grown or shrunk since the last book: its options live
	// on their own page, reached from the shelf, so they can change while no
	// book is open.
	int32_t box_h = (int32_t)g_cfg->screen_height - bar_space();
	lv_obj_set_height(page_box, box_h);
	lv_obj_set_height(page_spare, box_h);
	lv_obj_set_style_pad_all(page_box, opt_margin, 0);
	lv_obj_set_style_pad_all(page_spare, opt_margin, 0);
	lv_obj_set_x(page_box, 0);
	lv_obj_set_x(page_spare, (int32_t)g_cfg->screen_width);
	turning = false;
	if (turn_mode() == TURN_VERTICAL) {
		lv_obj_set_scrollable(page_box, true);
	} else {
		lv_obj_set_scrollable(page_box, false);
	}

	uint32_t spine, block, offset;
	if (want_position) {
		spine = want_spine;
		block = want_block;
		offset = want_offset;
	} else {
		position_load(path, &spine, &block, &offset);
	}
	want_position = false;
	if (spine >= ebook_spine_count(book)) {
		spine = 0;
		block = offset = 0;
	}
	if (!load_chapter(spine, block, offset)) {
		load_chapter(0, 0, 0);
	}

	hold_screen(true);
	lv_timer_resume(hold_timer);
	switch_screen(ebookreader_screen);
}

// The two page boxes are identical and built by the same lines, because the
// slide swaps them and a difference between them would be a difference that
// appears every other turn.
static lv_obj_t *make_page_box(gui_config_t *cfg) {
	lv_obj_t *box = lv_obj_create(ebookreader_screen);
	lv_obj_remove_style_all(box);
	lv_obj_set_size(box, cfg->screen_width, cfg->screen_height - bar_space());
	lv_obj_set_pos(box, 0, 0);
	lv_obj_set_style_pad_all(box, opt_margin, 0);
	lv_obj_set_scrollable(box, false);
	lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_clickable(box, true);
	lv_obj_add_event_cb(box, page_pressed_cb, LV_EVENT_PRESSED, NULL);
	lv_obj_add_event_cb(box, page_pressed_cb, LV_EVENT_PRESSING, NULL);
	lv_obj_add_event_cb(box, page_pressed_cb, LV_EVENT_RELEASED, NULL);
	lv_obj_add_event_cb(box, page_pressed_cb, LV_EVENT_PRESS_LOST, NULL);
	lv_obj_add_event_cb(box, vertical_scrolled_cb, LV_EVENT_SCROLL_END, NULL);
	return box;
}

void ebookreader_init(gui_config_t *cfg) {
	g_cfg = cfg;

	ebookreader_screen = lv_obj_create(NULL);
	lv_obj_remove_style_all(ebookreader_screen);
	lv_obj_set_size(ebookreader_screen, cfg->screen_width, cfg->screen_height);
	lv_obj_set_scrollable(ebookreader_screen, false);

	page_box = make_page_box(cfg);
	page_spare = make_page_box(cfg);
	lv_obj_set_x(page_spare, (int32_t)cfg->screen_width);

	// Where the pages are counted: laid out like the others but never shown,
	// parked a whole screen to the left, past where the slide ever goes.
	count_box = lv_obj_create(ebookreader_screen);
	lv_obj_remove_style_all(count_box);
	lv_obj_set_size(count_box, cfg->screen_width, cfg->screen_height - bar_space());
	lv_obj_set_pos(count_box, -2 * (int32_t)cfg->screen_width, 0);
	lv_obj_set_scrollable(count_box, false);
	lv_obj_set_clickable(count_box, false);
	lv_obj_set_flex_flow(count_box, LV_FLEX_FLOW_COLUMN);
	count_timer = lv_timer_create(count_timer_cb, 1, NULL);
	lv_timer_pause(count_timer);

	hold_timer = lv_timer_create(hold_timer_cb, 10000, NULL);
	lv_timer_pause(hold_timer);
	power_pause_in_standby(hold_timer);

	ebookbar_create(&status_bar, ebookreader_screen, cfg->screen_width);
	lv_obj_align(status_bar.root, LV_ALIGN_BOTTOM_MID, 0, -6);

	build_menu(cfg);

	// No switcher_attach_back_gesture() here, deliberately: the swipe-back and
	// the page turn are the same gesture, and the page turn is the one a reader
	// makes a thousand times an hour. Leaving is close_book_cb().

	lv_obj_add_event_cb(ebookreader_screen, reader_loaded_cb, LV_EVENT_SCREEN_LOADED, NULL);
	lv_obj_add_event_cb(ebookreader_screen, reader_unloaded_cb, LV_EVENT_SCREEN_UNLOADED, NULL);
}
