// The one-time move of a tile from Home into More, over a saved order and none.
#include <assert.h>
#include <stdlib.h>

#include "src/gui/shell/tileorder.c"

static struct { char name[64], value[200]; } kept[16];
static int kept_count, redraws;

static char *find(const char *section, const char *key, bool make) {
	char name[64];
	snprintf(name, sizeof name, "%s/%s", section, key);
	for (int i = 0; i < kept_count; i++) {
		if (strcmp(kept[i].name, name) == 0) return kept[i].value;
	}
	if (!make) return NULL;
	strcpy(kept[kept_count].name, name);
	return kept[kept_count++].value;
}
const char *config_get(const char *section, const char *key, const char *fallback) {
	const char *value = find(section, key, false);
	return value ? value : fallback;
}
void config_set(const char *section, const char *key, const char *value) { strcpy(find(section, key, true), value); }
bool config_get_bool(const char *section, const char *key, bool fallback) {
	const char *value = find(section, key, false);
	return value ? atoi(value) != 0 : fallback;
}
void config_set_bool(const char *section, const char *key, bool value) { config_set(section, key, value ? "1" : "0"); }
bool config_save(void) { return true; }
static void redraw(void) { redraws++; }

static const tile_choice_t tiles[] = {{.id = "dac"}, {.id = "books"}, {.id = "audiobooks"}, {.id = "files"}, {.id = "music"}, {.id = "stats"}};

static const tile_choice_t *tiles_now = tiles;

static tile_order_t fresh(void) {
	return (tile_order_t){.section = "more", .choices = tiles, .count = 6, .default_home = "music,stats", .changed = redraw};
}

static void is(tile_order_t *order, tile_group_t group, const char *want) {
	char got[200] = "";
	for (int i = 0; i < tile_order_count(order, group); i++) {
		strcat(got, i ? "," : "");
		strcat(got, tiles_now[tile_order_at(order, group, i)].id);
	}
	if (strcmp(got, want) != 0) {
		fprintf(stderr, "group %d: got %s, want %s\n", group, got, want);
		abort();
	}
}

int main(void) {
	// Never rearranged: the new default says it all.
	tile_order_t order = fresh();
	tile_order_leave_home_once(&order, "audiobooks", 2);
	is(&order, TILE_HOME, "music,stats");
	is(&order, TILE_VISIBLE, "dac,books,audiobooks,files");

	// An order saved while it was on Home: it moves, and nothing else does.
	kept_count = redraws = 0;
	config_set("home", "tiles", "stats,audiobooks,music");
	config_set("more", "tiles", "files,dac,books");
	order = fresh();
	tile_order_leave_home_once(&order, "audiobooks", 2);
	is(&order, TILE_HOME, "stats,music");
	is(&order, TILE_VISIBLE, "files,dac,audiobooks,books");
	assert(redraws == 1);
	assert(strcmp(config_get("home", "tiles", ""), "stats,music") == 0);

	// Put back on Home by hand, it stays there at the next start.
	assert(tile_order_move(&order, 2, TILE_HOME, 0));
	order = fresh();
	tile_order_leave_home_once(&order, "audiobooks", 2);
	is(&order, TILE_HOME, "audiobooks,stats,music");

	// Hidden by hand before: stays hidden.
	kept_count = 0;
	config_set("more", "tiles_hidden", "audiobooks");
	order = fresh();
	tile_order_leave_home_once(&order, "audiobooks", 2);
	is(&order, TILE_HIDDEN, "audiobooks");

	// Streaming is a word of More with entries of its own, and no longer an entry
	// itself: where an order saved before has it, it is passed over.
	static const tile_choice_t apps[] = {{.id = "dac"}, {.id = "music"}, {.id = "stats"}, {.id = "radio", .initially_streaming = true}, {.id = "podcasts", .initially_streaming = true}};
	kept_count = 0;
	order = (tile_order_t){.section = "more", .choices = apps, .count = 5, .default_home = "music", .has_streaming = true, .changed = redraw};
	tiles_now = apps;
	is(&order, TILE_STREAMING, "radio,podcasts");
	is(&order, TILE_VISIBLE, "dac,stats");

	config_set("home", "tiles", "streaming,music");
	config_set("more", "tiles", "stats,streaming,dac");
	config_set("streaming", "tiles", "podcasts,radio");
	order.loaded = false;
	memset(order.lengths, 0, sizeof order.lengths);
	is(&order, TILE_HOME, "music");
	is(&order, TILE_VISIBLE, "stats,dac");
	is(&order, TILE_STREAMING, "podcasts,radio");

	// Any entry may go in and out of it, also over a full Home.
	assert(tile_order_move(&order, 0, TILE_STREAMING, 1));
	is(&order, TILE_STREAMING, "podcasts,dac,radio");
	assert(tile_order_move(&order, 2, TILE_HOME, 1) && tile_order_move(&order, 0, TILE_HOME, 2) && tile_order_move(&order, 3, TILE_HOME, 3));
	assert(tile_order_move(&order, 4, TILE_HOME, 0));
	is(&order, TILE_HOME, "podcasts,stats,dac,radio");
	is(&order, TILE_STREAMING, "music");
	is(&order, TILE_VISIBLE, "");

	puts("tileorder ok");
	return 0;
}
