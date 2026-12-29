#include "metrotext.h"

#include <stdio.h>
#include <string.h>

// ponytail: ASCII and the accented Latin-1 letters only, other capitals stay as
// they are; use a Unicode table if a language needs it.
// The two-byte letters the interface's languages use, as code points. Latin-1
// has its cases 0x20 apart, like A and a; so does the main row of Cyrillic. In
// Latin Extended-A they alternate, the capital even in most of it and odd from
// U+0139 to U+0148 and from U+0179.
static unsigned map_letter(unsigned c, bool lower) {
	if (c >= 0xC0 && c <= 0xFE) {
		if (c == 0xD7 || c == 0xF7 || c == 0xDF) return c; // x, division, sharp s
		return lower ? c | 0x20 : c & ~0x20u;
	}
	if (c >= 0x100 && c <= 0x17E && c != 0x130 && c != 0x131 && c != 0x138 && c != 0x149 && c != 0x178) {
		unsigned odd = (c >= 0x139 && c <= 0x148) || c >= 0x179; // the capital's parity
		bool capital = (c & 1) == odd;
		return capital == lower ? (lower ? c + 1 : c - 1) : c;
	}
	if (lower && c >= 0x400 && c <= 0x42F) return c + (c < 0x410 ? 0x50 : 0x20);
	if (!lower && c >= 0x430 && c <= 0x45F) return c - (c < 0x450 ? 0x20 : 0x50);
	return c;
}

static void map_case(const char *in, char *out, size_t size, bool lower) {
	if (!size) return;
	size_t i = 0;
	while (in[i] && i < size - 1) {
		unsigned char c = (unsigned char)in[i];
		size_t len = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
		if (i + len > size - 1) break; // a letter that does not fit whole
		if (len == 1) {
			char from = lower ? 'A' : 'a';
			// The A of 500mA: a unit is not a word.
			bool unit = lower && i >= 2 && in[i - 1] >= 'a' && in[i - 1] <= 'z' && in[i - 2] >= '0' && in[i - 2] <= '9';
			bool letter = in[i] >= from && in[i] <= from + 25;
			out[i] = letter && !unit ? (char)(c ^ 0x20) : (char)c;
			i++;
			continue;
		}
		if (len == 2 && ((unsigned char)in[i + 1] & 0xC0) == 0x80) {
			unsigned mapped = map_letter(((c & 0x1Fu) << 6) | ((unsigned char)in[i + 1] & 0x3Fu), lower);
			out[i++] = (char)(0xC0 | (mapped >> 6));
			out[i++] = (char)(0x80 | (mapped & 0x3F));
			continue;
		}
		for (size_t k = 0; k < len && in[i]; k++, i++) out[i] = in[i];
	}
	out[i] = '\0';
}

void metro_lower(const char *in, char *out, size_t size) { map_case(in, out, size, true); }

void metro_upper(const char *in, char *out, size_t size) { map_case(in, out, size, false); }

void metro_join_upper(const char *const *words, int count, char *out, size_t size) {
	if (!size) return;
	out[0] = '\0';
	size_t used = 0;
	for (int i = 0; i < count && used < size - 1; i++) {
		if (i) out[used++] = ' ';
		metro_upper(words[i], out + used, size - used);
		while (out[used]) used++;
	}
	out[used] = '\0';
}

void metro_listening_text(double seconds, const char *week_word, char *out, size_t size) {
	char week[32];
	metro_upper(week_word, week, sizeof week);
	long minutes = seconds > 0 ? (long)(seconds / 60) : 0;
	if (minutes >= 60) {
		snprintf(out, size, "%ldH %ldM / %s", minutes / 60, minutes % 60, week);
	} else {
		snprintf(out, size, "%ldM / %s", minutes, week);
	}
}

void metro_stats_subtitle(bool available, bool current_session, double seconds, const char *week_word, char *out,
						  size_t size) {
	if (available && current_session) {
		metro_listening_text(seconds, week_word, out, size);
	} else if (size) {
		out[0] = '\0';
	}
}

int metro_pick_section(const char *saved, const char *const *ids, int count) {
	for (int i = 0; saved && i < count; i++) {
		if (!strcmp(saved, ids[i])) return i;
	}
	return count > 0 ? 0 : -1;
}
