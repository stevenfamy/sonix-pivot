#ifndef FONTS_H
#define FONTS_H

#include <stdbool.h>

#include "lvgl/lvgl.h"

// The UI fonts -- every size the interface draws with.
//
// There are no fonts inside the binary. Everything is rendered through
// FreeType from the faces shipped in /usr/resource/sonix/fonts:
//
//   default.otf   Sonix Sans -- Selawik's letters, Noto Sans for the Latin, Greek
//                 and Cyrillic it lacks, Noto Sans SC for kana, CJK and signs;
//                 made by tools/fonts.py
//   bold.otf      optional bold weight for the headings; regular stands in
//                 when it is not there
//   korean.otf    Hangul: a subset of Pretendard
//   thai.ttf      Noto Sans Thai
//   arabic.ttf    Noto Sans Arabic, raised to end where the line does
//   japanese.otf  Zen Kaku Gothic New, for kana, kanji and CJK punctuation when the
//                 interface is in Japanese
//   light-*       Noto Sans SC Light (common characters), Noto Sans Light and Noto
//                 Sans Thai Light, for what Selawik Light lacks; the faces above
//                 answer for the rest
//
// Korean, Thai, Arabic and Japanese each have a -bold file for the bold sizes, optional like
// bold.otf. fonts_init() opens them once and builds one fallback chain per
// size: default answers first, Korean, Thai and Arabic fill in what it lacks.
// In Japanese, Zen Kaku Gothic answers the CJK letters ahead of default (see fonts.c).
// FreeType maps the files -- nothing is decoded up front -- and rendered
// glyphs live in the shared FTC cache (LV_FREETYPE_CACHE_FT_GLYPH_CNT), so
// memory stays flat no matter how much text is on screen.
//
// Arabic is drawn right to left and in its joined forms by LVGL itself
// (LV_USE_BIDI and LV_USE_ARABIC_PERSIAN_CHARS in lv_conf.h); the face only
// has to carry the presentation forms, which Noto Sans Arabic does.
//
// These are real objects, not pointers, so `&font_ui_24` is a valid
// lv_font_t * at every call site.

extern lv_font_t font_ui_14;
extern lv_font_t font_ui_16;
extern lv_font_t font_ui_18;
extern lv_font_t font_ui_20;
extern lv_font_t font_ui_20_bold; // bold text in the release notes of the update card
extern lv_font_t font_ui_22;
extern lv_font_t font_ui_22_bold; // headings in the release notes of the update card
extern lv_font_t font_ui_24;
extern lv_font_t font_ui_24_bold;
extern lv_font_t font_ui_26;
extern lv_font_t font_ui_28;
extern lv_font_t font_ui_32;
extern lv_font_t font_ui_48;
// The A and B letters on the Gearboy buttons, nothing else: on a 110 pixel
// circle the regular weight is lost.
extern lv_font_t font_ui_36_bold;
// The letter shown in the middle of the screen while the A-Z list index is in
// use: one letter at a time, and it has to read from a distance.
extern lv_font_t font_ui_72; // behind the largest Metro faces, nothing else is this big

// Caveat is opened only when the cassette visualiser is first built.
const lv_font_t *fonts_cassette_label(bool title);
// Selawik Light for the Metro home screen: the 80px words (title) or the 18px
// subtitles. Opened on first use; the UI fonts stand in when the file is missing.
const lv_font_t *fonts_metro(bool title);
// The 60px words, for a word too wide for the list at 80px.
const lv_font_t *fonts_metro_fit(void);
// The music page's heading, 130px.
const lv_font_t *fonts_metro_heading(void);
const lv_font_t *fonts_metro_heading_least(void); // for a long word with buttons beside it
// The lock screen's clock.
#define FONTS_METRO_CLOCK_PX 110
const lv_font_t *fonts_metro_clock(void);
// The names in the Metro music lists and the settings, 32px.
const lv_font_t *fonts_metro_row(void);
const lv_font_t *fonts_metro_row_bold(void); // who made the album, over its name
// The line under a setting's name, and a name too long for the size above, 24px.
const lv_font_t *fonts_metro_line(void);
// The Metro now-playing page: the artist in bold, or the album and the title,
// at 44px; the small bold words over it; and the volume, at 150px.
const lv_font_t *fonts_metro_name(bool artist);
const lv_font_t *fonts_metro_caption(void);
const lv_font_t *fonts_metro_number(void);

// Loads the faces and fills the objects above. Must run after lv_init() (it
// uses LVGL's FreeType binding) and before the first widget is created.
// Returns false when the default face could not be opened at all -- nothing
// can be drawn without it, so the caller should treat that as fatal.
bool fonts_init(void);

// Settings -> Appearance -> Text size, stored as [ui] text_size and read by
// fonts_init().
#define FONTS_TEXT_NORMAL 0
#define FONTS_TEXT_LARGE 1

// Whether the small sizes are drawn larger (see fonts.c).
bool fonts_large_text(void);

// Switches the size on the running interface: the objects above are drawn at
// the other size from the next frame, and every page is measured and laid out
// again. Does not touch the config. False, changing nothing, when the faces
// cannot be opened at the new sizes.
bool fonts_set_large_text(bool large);

// Called after every such switch, for a page that worked something out from a
// font when it was built and has to work it out again.
void fonts_register_change(void (*cb)(void));

// The language file whose interface draws CJK letters from japanese.otf.
#define FONTS_JAPANESE_LANGUAGE "Japanese"

// The interface language is about to become `name` (a language file's name,
// as lang_set() takes it). Call before lang_set(), so the relabelled pages are
// measured with the right faces.
void fonts_set_language(const char *name);

// For the developer options page: which font files are in use, e.g.
// "default.otf, bold.otf, Korean + Thai + Arabic". Never NULL.
const char *fonts_summary(void);

#endif // FONTS_H
