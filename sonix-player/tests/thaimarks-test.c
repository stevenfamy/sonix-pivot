// The Thai marks over a consonant, as fonts.c places them for LVGL.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
	int line_height;
} lv_font_t;
typedef struct {
	int ofs_x, ofs_y;
} lv_font_glyph_dsc_t;

static bool freetype_glyph_dsc(const lv_font_t *font, lv_font_glyph_dsc_t *dsc, uint32_t letter, uint32_t letter_next) {
	(void)font, (void)letter_next;
	*dsc = (lv_font_glyph_dsc_t){0, 0};
	return letter >= 0x0E00 && letter < 0x0E80;
}

#include "thai.inc"

// One sign for each letter: '^' raised, '<' to the left, 'b' both, '.' where the font has it.
static void check(const uint32_t *text, const char *want) {
	const lv_font_t font = {64};
	for (int i = 0; text[i]; i++) {
		lv_font_glyph_dsc_t dsc = {0, 0};
		thai_glyph_dsc(&font, &dsc, text[i], text[i + 1]);
		char got = dsc.ofs_y > 0 ? (dsc.ofs_x < 0 ? 'b' : '^') : (dsc.ofs_x < 0 ? '<' : '.');
		if (got != want[i]) {
			fprintf(stderr, "letter %d (U+%04X): %c, not %c\n", i, (unsigned)text[i], got, want[i]);
			assert(0);
		}
	}
}

int main(void) {
	check((const uint32_t[]){0x0E17, 0x0E35, 0x0E48, 0}, "..^");				 // thi: over a vowel
	check((const uint32_t[]){0x0E44, 0x0E21, 0x0E49, 0}, "...");				 // mai: nothing under it
	check((const uint32_t[]){0x0E1C, 0x0E39, 0x0E49, 0}, "...");				 // phu: the vowel is below
	check((const uint32_t[]){0x0E19, 0x0E49, 0x0E33, 0}, ".^.");				 // nam: the ring comes after
	check((const uint32_t[]){0x0E1B, 0x0E48, 0x0E32, 0}, ".<.");				 // pa: beside the tail
	check((const uint32_t[]){0x0E1B, 0x0E39, 0x0E48, 0}, "..<");				 // pu: and past a vowel below
	check((const uint32_t[]){0x0E1B, 0x0E35, 0x0E48, 0x0E19, 0x0E35, 0}, ".<b.."); // pi, then a letter without a tail
	check((const uint32_t[]){0x0E18, 0x0E34, 0x0E4C, 0x0E19, 0x0E49, 0}, "..^.."); // thi(t), then an ordinary one
	puts("thaimarks ok");
}
