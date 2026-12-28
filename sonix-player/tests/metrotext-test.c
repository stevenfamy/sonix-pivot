// The Metro home screen's text: case mapping, subtitle joins, listening time.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/shell/metrotext.c"

int main(void) {
	char b[64];
	metro_lower("Music", b, sizeof b);
	assert(!strcmp(b, "music"));
	metro_lower("Album-Interpreten", b, sizeof b);
	assert(!strcmp(b, "album-interpreten"));
	metro_lower("音乐", b, sizeof b); // non-ASCII bytes pass through untouched
	assert(!strcmp(b, "音乐"));
	metro_upper("Wi-Fi", b, sizeof b);
	assert(!strcmp(b, "WI-FI"));

	const char *w[] = {"All tracks", "Albums", "Artists"};
	metro_join_upper(w, 3, b, sizeof b);
	assert(!strcmp(b, "ALL TRACKS ALBUMS ARTISTS"));
	metro_join_upper(w, 0, b, sizeof b);
	assert(!strcmp(b, ""));
	char s[8];
	metro_join_upper(w, 3, s, sizeof s);
	assert(!strcmp(s, "ALL TRA"));

	metro_listening_text(0, "Week", b, sizeof b);
	assert(!strcmp(b, "0M / WEEK"));
	metro_listening_text(59, "Week", b, sizeof b);
	assert(!strcmp(b, "0M / WEEK"));
	metro_listening_text(-5, "Week", b, sizeof b);
	assert(!strcmp(b, "0M / WEEK"));
	metro_listening_text(3600, "Week", b, sizeof b);
	assert(!strcmp(b, "1H 0M / WEEK"));
	metro_listening_text(45600, "Week", b, sizeof b);
	assert(!strcmp(b, "12H 40M / WEEK"));

	// Nothing current to show: a blank, never the last card's number.
	strcpy(b, "stale");
	metro_stats_subtitle(false, true, 45600, "Week", b, sizeof b);
	assert(!strcmp(b, ""));
	strcpy(b, "stale");
	metro_stats_subtitle(true, false, 45600, "Week", b, sizeof b);
	assert(!strcmp(b, ""));
	metro_stats_subtitle(true, true, 45600, "Week", b, sizeof b);
	assert(!strcmp(b, "12H 40M / WEEK"));

	// The section music opens on: the last one used while it is still there.
	const char *ids[] = {"all", "albums", "artists"};
	assert(metro_pick_section("albums", ids, 3) == 1);
	assert(metro_pick_section("genres", ids, 3) == 0); // hidden since
	assert(metro_pick_section(NULL, ids, 3) == 0);
	assert(metro_pick_section("albums", ids, 0) == -1);

	puts("metrotext ok");
	return 0;
}
