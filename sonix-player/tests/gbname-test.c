// A game's name in two lines; no LVGL library or device needed.
#include <assert.h>

#include "src/system/gearboy/gbdb.c"

static void check(bool from_db, const char *name, const char *file, const char *title, const char *line) {
	gbrom_t rom = {.from_db = from_db};
	snprintf(rom.name, sizeof rom.name, "%s", name);
	snprintf(rom.file, sizeof rom.file, "%s", file);
	char got[GBROM_NAME_MAX], got_line[GBROM_NAME_MAX];
	gbdb_split_name(&rom, got, got_line);
	if (strcmp(got, title) || strcmp(got_line, line)) {
		fprintf(stderr, "%s -> \"%s\" / \"%s\"\n", name, got, got_line);
		assert(false);
	}
}

int main(void) {
	check(true, "Deep Lantern (USA, Europe)", "a.gb", "Deep Lantern", "USA, Europe");
	check(true, "Mole Express 2 (Europe) (Rev 1) (SGB Enhanced)", "a.gb", "Mole Express 2", "Europe, Rev 1, SGB Enhanced");
	check(true, "Cut (USA, Eur", "a.gb", "Cut", "USA, Eur");		   // a name too long for its field
	check(true, "Odd (Japan (Tokyo)) (", "a.gb", "Odd", "Japan Tokyo, "); // nothing written past the end
	check(true, "Harbour Hop", "hop.gb", "Harbour Hop", "hop.gb");
	check(true, "(Untitled)", "u.gb", "(Untitled)", "u.gb");
	check(false, "night garden (v0 9)", "night_garden_(v0.9).gb", "night garden (v0 9)", "night_garden_(v0.9).gb");
	char longest[GBROM_NAME_MAX];
	memset(longest, 'x', sizeof longest - 1);
	longest[sizeof longest - 1] = '\0';
	check(false, longest, longest, longest, longest);
	puts("gbname ok");
	return 0;
}
