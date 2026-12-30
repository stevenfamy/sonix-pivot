// What is pinned to Home, and the albums played last, against a real library file.
#include <assert.h>
#include "src/system/library/library.c"

static char file[512], card[512];

static void opened(void) { assert(db_open_file(file)); }

static void closed(void) {
	sqlite3_close(db);
	db = NULL;
}

static library_pin_t pins[LIBRARY_PINS_MAX];

// The first letters of the names in their order; one that is missing in lowercase.
static const char *shown(void) {
	static char names[LIBRARY_PINS_MAX + 1];
	int count = library_pins(pins);
	for (int i = 0; i < count; i++) names[i] = (char)(pins[i].name[0] + (pins[i].missing ? 'a' - 'A' : 0));
	names[count] = '\0';
	return names;
}

#define IS(got, want)                                                        \
	do {                                                                     \
		const char *g = got;                                                 \
		if (strcmp(g, want)) {                                               \
			fprintf(stderr, "%d: got '%s', want '%s'\n", __LINE__, g, want); \
			abort();                                                         \
		}                                                                    \
	} while (0)

static const char *track(const char *name) {
	static char path[600];
	snprintf(path, sizeof(path), "%s/%s.flac", card, name);
	return path;
}

static void add(const char *name, const char *artist, const char *album, int played) {
	FILE *f = fopen(track(name), "w");
	assert(f);
	fclose(f);
	char *sql = sqlite3_mprintf("INSERT INTO MEDIA_TABLE(id,cue_id,path,name,artist,album,album_key,dis_id)"
								" VALUES(%d,0,%Q,%Q,%Q,%Q,%Q,1)",
								name[0], track(name), name, artist, album, artist);
	assert(exec(sql));
	sqlite3_free(sql);
	if (played) {
		sql = sqlite3_mprintf("INSERT INTO PLAY_COUNTS VALUES(%Q,1,%d)", track(name), played);
		assert(exec(sql));
		sqlite3_free(sql);
	}
}

static void fill(int played) {
	add("Xray", "Anna", "Blue", played * 3);
	add("Yellow", "Anna", "Blue", played * 2);
	add("Zebra", "Cy", "Blue", played * 1); // another record of that name
}

// The squares are compared byte by byte: nothing may be left behind a text.
static bool clean(const char *text, size_t size) {
	for (size_t i = strlen(text); i < size; i++)
		if (text[i]) return false;
	return true;
}

static const char *recent(int max) {
	static char names[256];
	library_pin_t albums[8];
	int count = library_recent_albums(albums, max);
	names[0] = '\0';
	for (int i = 0; i < count; i++) {
		assert(albums[i].kind == LIBRARY_PIN_ALBUM && !albums[i].missing && albums[i].path[0]);
		assert(clean(albums[i].path, sizeof(albums[i].path)) && clean(albums[i].value, sizeof(albums[i].value)));
		for (char *c = albums[i].value; *c; c++) *c = *c == LIBRARY_ALBUM_KEY_SEP ? '/' : *c;
		snprintf(names + strlen(names), sizeof(names) - strlen(names), "%s%s", i ? "," : "", albums[i].value);
	}
	return names;
}

static void check_kinds(void) {
	IS(shown(), "");
	unsigned before = library_home_revision(), before_lists = library_lists_revision();
	assert(library_playlist_create("Night's \"drive\""));
	library_smart_t smart = {.name = "Smart"};
	assert(library_smart_save(&smart));
	char id[16];
	snprintf(id, sizeof(id), "%d", smart.id);

	assert(library_pin_add(LIBRARY_PIN_SONG, track("Xray"), "Q"));
	assert(library_pin_add(LIBRARY_PIN_ALBUM, "Blue\x1f" "Cy", "Blue"));
	assert(library_pin_add(LIBRARY_PIN_ARTIST, "Anna", "Anna"));
	assert(library_pin_add(LIBRARY_PIN_PLAYLIST, "Night's \"drive\"", "Night's \"drive\""));
	assert(library_pin_add(LIBRARY_PIN_SMART, id, "Q"));
	assert(library_home_revision() != before && library_lists_revision() != before_lists);
	// Listening alone changes what was played lately, and no list.
	before = library_home_revision(), before_lists = library_lists_revision();
	stats_revision++;
	assert(library_home_revision() != before && library_lists_revision() == before_lists);
	IS(shown(), "XBANS"); // in the order they came, under the names of now
	assert(pins[0].kind == LIBRARY_PIN_SONG && !strcmp(pins[0].path, track("Xray")));
	assert(pins[1].kind == LIBRARY_PIN_ALBUM && !strcmp(pins[1].path, track("Zebra")));
	assert(!pins[3].path[0] && !strcmp(pins[4].value, id));

	assert(library_pinned(LIBRARY_PIN_ARTIST, "Anna") && !library_pinned(LIBRARY_PIN_PLAYLIST, "Anna"));
	assert(library_pin_add(LIBRARY_PIN_SONG, track("Xray"), "Q")); // twice is once, and keeps its place
	IS(shown(), "XBANS");

	assert(library_playlist_rename("Night's \"drive\"", "Morning"));
	IS(shown(), "XBAMS");
	assert(library_playlist_drop("Morning") && library_playlist_create("Morning")); // an import over it
	IS(shown(), "XBAMS");
	snprintf(smart.name, sizeof(smart.name), "Clever");
	assert(library_smart_save(&smart));
	IS(shown(), "XBAMC");

	closed();
	assert(library_pins(pins) == 0 && !library_pinned(LIBRARY_PIN_ARTIST, "Anna")); // no card
	assert(!library_pin_add(LIBRARY_PIN_ARTIST, "Cy", "Cy"));
	opened();
	IS(shown(), "XBAMC");

	library_pin_remove(LIBRARY_PIN_ARTIST, "Anna");
	assert(!library_pinned(LIBRARY_PIN_ARTIST, "Anna"));
	assert(library_pin_add(LIBRARY_PIN_ARTIST, "Anna", "Anna")); // comes back as the newest
	IS(shown(), "XBMCA");

	// What is deleted on the player goes from Home too: it does not come back.
	assert(library_smart_delete(smart.id));
	IS(shown(), "XBMA");
}

static void check_missing(void) {
	remove(track("Xray"));
	assert(library_playlist_drop("Morning"));
	IS(shown(), "xBmA");
	assert(library_playlist_create("Morning"));
	// A scan built from nothing: the tables of the library are emptied and filled again.
	snprintf(scan_root, sizeof(scan_root), "%s/none", card);
	full_scan_run();
	scan_cancel = scan_db_failed = false;
	IS(shown(), "qbMa"); // the song under the name it was pinned with
	fill(0);
	IS(shown(), "XBMA");
}

static void check_limit(void) {
	char name[16];
	for (int i = 0; i < LIBRARY_PINS_MAX - 4; i++) {
		snprintf(name, sizeof(name), "T%d", i);
		assert(library_pin_add(LIBRARY_PIN_ARTIST, name, name));
	}
	assert(library_pins(pins) == LIBRARY_PINS_MAX && !strcmp(pins[LIBRARY_PINS_MAX - 1].name, name));
	assert(!library_pin_add(LIBRARY_PIN_ARTIST, "Over", "Over") && !library_pinned(LIBRARY_PIN_ARTIST, "Over"));
	assert(library_pin_add(LIBRARY_PIN_ARTIST, "Anna", "Anna")); // there already: not one more
	library_pin_remove(LIBRARY_PIN_ARTIST, "T0");
	assert(library_pin_add(LIBRARY_PIN_ARTIST, "Over", "Over"));
	assert(library_pins(pins) == LIBRARY_PINS_MAX && !strcmp(pins[LIBRARY_PINS_MAX - 1].name, "Over"));
}

static void check_rescue(void) {
	closed();
	char damaged[600];
	snprintf(damaged, sizeof(damaged), "%s.damaged", file);
	assert(rename(file, damaged) == 0);
	opened();
	assert(library_pins(pins) == 0);
	rescue_user_tables(damaged);
	assert(library_pins(pins) == LIBRARY_PINS_MAX && pins[0].kind == LIBRARY_PIN_SONG);
}

int main(int argc, char **argv) {
	assert(argc == 2);
	snprintf(file, sizeof(file), "%s/library.db", argv[1]);
	snprintf(card, sizeof(card), "%s", argv[1]);
	opened();
	IS(recent(6), "");
	fill(100);
	IS(recent(6), "Blue/Anna,Blue/Cy");
	IS(recent(1), "Blue/Anna");
	check_kinds();
	check_missing();
	check_limit();
	check_rescue();
	closed();
	puts("PASS: pins: kinds, order, limit, twice, removed, renamed, missing, rebuild, rescue; albums played last");
	return 0;
}
