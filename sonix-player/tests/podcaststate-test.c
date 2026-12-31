// Where an episode was left, when another starts before it has been written.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "src/system/streaming/podcaststate.c"

static const char *folder;

long config_get_int(const char *section, const char *key, long fallback) { return (void)section, (void)key, fallback; }
void config_set_int(const char *section, const char *key, long value) { (void)section, (void)key, (void)value; }
bool config_save(void) { return true; }
void thread_be_background(const char *name) { (void)name; }
void metadata_read(const char *path, song_metadata_t *out) { (void)path, memset(out, 0, sizeof(*out)); }
void file_identity_read(const char *path, file_identity_t *out) { (void)path, (void)out; }
bool file_identity_changed(const char *path, const file_identity_t *known) { return (void)path, (void)known, false; }
const char *podcastdl_root(void) { return folder; }
bool podcastdl_owns(const char *path) { return strncmp(path, folder, strlen(folder)) == 0; }
bool podcastcache_find(long long id, char *out, size_t size) { return (void)id, (void)out, (void)size, false; }
bool podcastcache_tag(const char *path, const char *key, char *out, size_t size) {
	return (void)path, (void)key, (void)out, (void)size, false;
}
long long podcastcache_episode_id(const char *path) { return strstr(path, "number") ? 77 : 0; }
static const char *late_from, *late_to; // a move the player has not all heard of
bool library_followed(char *path, size_t size) { return late_from && path_moved(path, size, late_from, late_to); }

int main(int argc, char **argv) {
	assert(argc == 2);
	podcaststate_set_root(argv[1]);
	char podcasts[500], one[600], two[600];
	snprintf(podcasts, sizeof(podcasts), "%s/Podcast", argv[1]);
	folder = podcasts;
	snprintf(one, sizeof(one), "%s/one.mp3", podcasts);
	snprintf(two, sizeof(two), "%s/two.mp3", podcasts);

	// A writer that does not get to run: what it is handed stays waiting.
	writer_started = true;
	podcaststate_note(one, 100, 1000, false);
	podcaststate_note(one, 200, 1000, true);
	podcaststate_note(two, 50, 1000, false);
	podcaststate_note(two, 60, 1000, true);

	podcaststate_t s;
	assert(podcaststate_get(one, &s) && s.position == 200);
	podcaststate_flush();
	assert(podcaststate_get(two, &s) && s.position == 60);

	// The folder of a show gets another name while the second one plays, with a
	// word of it still to be written.
	char show[600], other[600], a[700], b[700], c[700], moved[700];
	snprintf(show, sizeof(show), "%s/Show_%%", podcasts);
	snprintf(other, sizeof(other), "%s/New", podcasts);
	snprintf(a, sizeof(a), "%s/a.mp3", show);
	snprintf(b, sizeof(b), "%s/number.mp3", show);
	snprintf(c, sizeof(c), "%s2/a.mp3", show);
	podcaststate_note(c, 11, 1000, true);
	podcaststate_note(b, 33, 1000, true);
	podcaststate_note(a, 22, 1000, true);
	assert(podcaststate_paths_moved(show, other));
	snprintf(moved, sizeof(moved), "%s/a.mp3", other);
	assert(podcaststate_get(moved, &s) && s.position == 22);
	podcaststate_note(moved, 44, 1000, true); // the one that plays, by its new name
	late_from = show, late_to = other;
	podcaststate_note(a, 45, 1000, true); // and by the one it had
	late_from = NULL;
	podcaststate_flush();
	assert(podcaststate_get(moved, &s) && s.position == 45);
	assert(!podcaststate_get(a, &s) || s.position == 0);
	snprintf(moved, sizeof(moved), "%s/number.mp3", other);
	assert(podcaststate_get(moved, &s) && s.position == 33);
	assert(podcaststate_get(c, &s) && s.position == 11);
	podcaststate_set_root(NULL);

	puts("podcaststate tests passed");
	return 0;
}
