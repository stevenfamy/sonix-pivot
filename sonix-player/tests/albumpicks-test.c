// Which albums are offered to go back to, and how they are dealt, against a real
// library file.
#include <assert.h>
#include <unistd.h>
static void gap(unsigned us);
#define usleep gap
#include "src/system/library/library.c"
#undef usleep
#include "src/system/library/albumpicks.c"

static void (*in_gap)(void);
static int gaps;
static void gap(unsigned us) {
	(void)us;
	gaps++;
	if (in_gap) in_gap();
}

static albumpick_t hand[ALBUMPICKS];
static bool all;

static void run(char *sql) {
	assert(sql && exec(sql));
	sqlite3_free(sql);
}

// Of `songs` songs, its second one played at `played`; 0 for never.
static void add(const char *album, int songs, int played) {
	run(sqlite3_mprintf("INSERT INTO ALBUM_GROUP_TABLE(album,album_key,sortkey) VALUES(%Q,'k','')", album));
	for (int i = 1; i <= songs; i++) {
		run(sqlite3_mprintf("INSERT INTO MEDIA_TABLE(id,cue_id,path,name,artist,album,album_key,dis_id)"
							" VALUES(0,0,'/sd/%q/%d.flac','%d','Artist of %q',%Q,'k',%d)", album, i, i, album, album, i));
		if (played && i == (songs > 1 ? 2 : 1)) {
			run(sqlite3_mprintf("INSERT INTO PLAY_COUNTS VALUES('/sd/%q/%d.flac',1,%d)", album, i, played));
		}
	}
	bump_generation(GEN_MEDIA);
}

static void clear(void) {
	assert(exec("DELETE FROM ALBUM_GROUP_TABLE; DELETE FROM MEDIA_TABLE; DELETE FROM PLAY_COUNTS"));
	bump_generation(GEN_MEDIA);
}

static void drop(const char *album) {
	run(sqlite3_mprintf("DELETE FROM ALBUM_GROUP_TABLE WHERE album=%Q; DELETE FROM MEDIA_TABLE WHERE album=%Q", album, album));
	bump_generation(GEN_MEDIA);
}

static int deal(bool others, int want) {
	int count = albumpicks_deal(hand, others, &all);
	if (count != want) {
		fprintf(stderr, "%d dealt and not %d\n", count, want);
		abort();
	}
	for (int i = 0; i < ALBUMPICKS; i++) {
		assert((i < count) == (hand[i].album.value[0] != '\0'));
		for (int j = 0; j < i && i < count; j++) assert(!library_album_same(hand[i].album.value, hand[j].album.value));
	}
	return count;
}

static void check_few(void) {
	deal(false, 0);
	assert(all);
	add("It's 100% \"quoted\" %s", 4, 0);
	add("One song", 1, 0);
	deal(false, 2);
	assert(all);
	int quoted = hand[0].album.name[0] == 'I' ? 0 : 1; // the other has only one song
	assert(quoted == 0 && !strcmp(hand[0].album.name, "It's 100% \"quoted\" %s"));
	assert(!strcmp(hand[0].artist, "Artist of It's 100% \"quoted\" %s") && !hand[0].album.missing);
	assert(!strcmp(hand[0].album.path, "/sd/It's 100% \"quoted\" %s/1.flac"));
	assert(hand[0].album.kind == LIBRARY_PIN_ALBUM && strchr(hand[0].album.value, LIBRARY_ALBUM_KEY_SEP));
	// The library grows while they lie there: they stay, and there are others.
	char name[32];
	for (int i = 0; i < 8; i++) snprintf(name, sizeof(name), "Later %d", i), add(name, 3, 100 + i);
	deal(false, 4);
	assert(!all && !strcmp(hand[1].album.name, "One song"));
	for (int i = 0; i < 20; i++) {
		albumpick_t before[ALBUMPICKS];
		memcpy(before, hand, sizeof(before));
		deal(true, 4);
		for (int j = 0; j < ALBUMPICKS; j++) assert(!held(before, hand[j].album.value)); // ten are enough for that
	}
	clear();
	deal(false, 0);
	assert(all);
}

// 42 albums: 6 never played, the others one after the other, and 30 songs alone.
static void check_forgotten(void) {
	char name[32];
	for (int i = 0; i < 42; i++) snprintf(name, sizeof(name), "%02d", i), add(name, 3 + i % 5, i < 6 ? 0 : 1000 - i);
	for (int i = 0; i < 30; i++) snprintf(name, sizeof(name), "Single %d", i), add(name, 1 + i % 2, 0);
	gaps = 0;
	// A third is 14: the six, and 41 down to 34, which were played first.
	bool dealt[42] = {0};
	for (int i = 0; i < 14; i++) {
		if (i % ALBUMPICKS == 0) deal(true, 4);
		int album = atoi(hand[i % ALBUMPICKS].album.name);
		assert(strncmp(hand[i % ALBUMPICKS].album.name, "Single", 6) && (album < 6 || album >= 34));
		assert(!dealt[album]);
		dealt[album] = true;
	}
	assert(gaps >= 1);
	// As the library gives them: each once, in another order every time.
	char **one, **two;
	int count = library_forgotten_albums(&one);
	assert(count == 14 && library_forgotten_albums(&two) == 14);
	int same = 0;
	for (int i = 0; i < count; i++) {
		same += !strcmp(one[i], two[i]);
		for (int j = 0; j < i; j++) assert(strcmp(one[i], one[j]));
	}
	assert(same < count);
	for (int i = 0; i < count; i++) free(one[i]), free(two[i]);
	free(one), free(two);

	// What lies there stays, each in its place, but for what has gone.
	deal(true, 4);
	albumpick_t before[ALBUMPICKS];
	memcpy(before, hand, sizeof(before));
	deal(false, 4);
	assert(!memcmp(before, hand, sizeof(before)));
	drop(before[1].album.name);
	deal(false, 4);
	for (int i = 0; i < ALBUMPICKS; i++) assert((i == 1) != !strcmp(before[i].album.value, hand[i].album.value));
}

static void changed(void) { bump_generation(GEN_MEDIA); }

static void check_changes(void) {
	char **list;
	in_gap = changed;
	assert(library_forgotten_albums(&list) == 0 && !list);
	in_gap = NULL;
	sqlite3 *was = db;
	db = NULL;
	assert(library_forgotten_albums(&list) == 0 && !list && !library_pin_find(&hand[0].album));
	db = was;
}

int main(int argc, char **argv) {
	char file[600];
	assert(argc == 2);
	snprintf(file, sizeof(file), "%s/library.db", argv[1]);
	assert(db_open_file(file));
	check_few();
	check_forgotten();
	check_changes();
	sqlite3_close(db);
	puts("PASS: forgotten albums first, each once, kept while they lie there, few, none, changed and closed meanwhile");
	return 0;
}
