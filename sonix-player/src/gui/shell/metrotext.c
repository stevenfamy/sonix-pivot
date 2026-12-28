#include "metrotext.h"

#include <stdio.h>
#include <string.h>

// ponytail: ASCII-only case mapping, accented and Cyrillic capitals stay as
// they are; good enough for words drawn this big, use a Unicode table if a
// language needs it.
static void map_case(const char *in, char *out, size_t size, char from, char to) {
	if (!size) return;
	size_t i = 0;
	for (; in[i] && i < size - 1; i++) {
		char c = in[i];
		out[i] = c >= from && c <= from + 25 ? (char)(c - from + to) : c;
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
