// The Metro home screen's text: case mapping, subtitle joins, listening time.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "src/gui/shell/metrotext.c"
#include "src/system/playback/playlist.h"

int main(void) {
	char b[64];
	metro_lower("Music", b, sizeof b);
	assert(!strcmp(b, "music"));
	metro_lower("Album-Interpreten", b, sizeof b);
	assert(!strcmp(b, "album-interpreten"));
	metro_lower("音乐", b, sizeof b); // non-ASCII bytes pass through untouched
	assert(!strcmp(b, "音乐"));
	metro_lower("Limit to 500mA", b, sizeof b); // a unit is not a word
	assert(!strcmp(b, "limit to 500mA"));
	metro_upper("Wi-Fi", b, sizeof b);
	assert(!strcmp(b, "WI-FI"));

	// The accented Latin letters too: an artist's name is drawn this way.
	metro_lower("Édith ÀÞ", b, sizeof b);
	assert(!strcmp(b, "édith àþ"));
	metro_upper("Café àþ", b, sizeof b);
	assert(!strcmp(b, "CAFÉ ÀÞ"));
	// Czech, Polish and Russian: a letter of one parity is the capital, which
	// way round changes along the alphabet, and Cyrillic has two rows.
	metro_lower("Čas ŚWIATŁO Źródło Ňou ŽIVĚ", b, sizeof b);
	assert(!strcmp(b, "čas światło źródło ňou živě"));
	metro_lower("Включить ЁЖ Размер", b, sizeof b);
	assert(!strcmp(b, "включить ёж размер"));
	metro_upper("čas światło źródło ёж размер", b, sizeof b);
	assert(!strcmp(b, "ČAS ŚWIATŁO ŹRÓDŁO ЁЖ РАЗМЕР"));
	metro_lower("ŁaĿ ŉ İ", b, sizeof b); // and the odd ones out stay
	assert(!strcmp(b, "łaŀ ŉ İ"));
	metro_lower("\xC3" "AB", b, sizeof b); // half a letter takes nothing with it
	assert(!strcmp(b, "\xC3" "Ab") || !strcmp(b, "\xC3" "ab"));
	metro_lower("3×4", b, sizeof b); // not a letter, though it sits among them
	assert(!strcmp(b, "3×4"));
	metro_upper("8÷2 Straße ÿ", b, sizeof b); // ß and ÿ have no capital there
	assert(!strcmp(b, "8÷2 STRAßE ÿ"));
	char cut[5];
	metro_lower("ABCÉ", cut, sizeof cut); // no half letter where it is cut
	assert(!strcmp(cut, "abc"));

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

	// The two rings on Now Playing, over the player's five modes.
	const playback_mode_t off = PLAYBACK_MODE_NORMAL, all = PLAYBACK_MODE_REPEAT_ALL, one = PLAYBACK_MODE_REPEAT_ONE;
	const playback_mode_t shuffle = PLAYBACK_MODE_SHUFFLE, both = PLAYBACK_MODE_SHUFFLE_REPEAT;
	assert(playlist_mode_shuffle_toggled(off) == shuffle && playlist_mode_shuffle_toggled(shuffle) == off);
	assert(playlist_mode_shuffle_toggled(all) == both && playlist_mode_shuffle_toggled(both) == all);
	assert(playlist_mode_shuffle_toggled(one) == both); // repeating stays on
	assert(playlist_mode_repeat_next(off) == all && playlist_mode_repeat_next(all) == one);
	assert(playlist_mode_repeat_next(one) == off);
	assert(playlist_mode_repeat_next(shuffle) == both && playlist_mode_repeat_next(both) == shuffle);

	puts("metrotext ok");
	return 0;
}
