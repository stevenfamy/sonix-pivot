#include "metrotext.h"

#include <stdio.h>
#include <string.h>

// ponytail: ASCII and the accented Latin-1 letters only, other capitals stay as
// they are; use a Unicode table if a language needs it.
static void map_case(const char *in, char *out, size_t size, char from, char to) {
	if (!size) return;
	size_t i = 0;
	while (in[i] && i < size - 1) {
		unsigned char c = (unsigned char)in[i];
		size_t len = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
		if (i + len > size - 1) break; // a letter that does not fit whole
		if (c >= from && c <= from + 25) {
			out[i++] = (char)(c - from + to);
			continue;
		}
		// U+00C0..U+00DE and U+00E0..U+00FE, 0x20 apart like A and a. The two
		// signs in the middle of them, x and division, are not letters.
		unsigned char base = from == 'A' ? 0x80 : 0xA0;
		for (size_t k = 0; k < len && in[i]; k++, i++) {
			unsigned char d = (unsigned char)in[i];
			if (c == 0xC3 && k == 1 && d >= base && d <= base + 0x1E && d != base + 0x17) {
				d = (unsigned char)(d + to - from);
			}
			out[i] = (char)d;
		}
	}
	out[i] = '\0';
}

void metro_lower(const char *in, char *out, size_t size) { map_case(in, out, size, 'A', 'a'); }

void metro_upper(const char *in, char *out, size_t size) { map_case(in, out, size, 'a', 'A'); }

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
