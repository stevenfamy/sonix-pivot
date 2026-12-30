// Following a whole list at once: its order, and what is left out when full.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/streaming/podcastsubs.c"

void podcastrss_remember(long long id, const char *url) { (void)id, (void)url; }
bool podcastrss_is_id(long long id) { return id < 0; }
bool podcastrss_url_for(long long id, char *out, size_t size) { return (void)id, (void)out, (void)size, false; }
void file_identity_read(const char *path, file_identity_t *out) { (void)path, (void)out; }
bool file_identity_changed(const char *path, const file_identity_t *known) { return (void)path, (void)known, false; }

static podcast_feed_t feed(long long id) {
	podcast_feed_t f = {.id = id};
	snprintf(f.title, sizeof(f.title), "Podcast %lld", id);
	snprintf(f.url, sizeof(f.url), "http://localhost/%lld", id);
	return f;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	podcastsubs_set_root(argv[1]);
	podcast_feed_t old = feed(1000);
	podcastsubs_follow(&old);

	// one twice and one followed already, neither of which takes a place
	static podcast_feed_t file[PODCASTSUBS_MAX + 20];
	int n = sizeof(file) / sizeof(file[0]);
	for (int i = 0; i < n; i++) {
		file[i] = feed(i + 1);
	}
	file[3] = file[2];
	file[5] = old;
	assert(podcastsubs_follow_batch(file, n) == PODCASTSUBS_MAX - 1);

	// read back from the card: the file's first ones, in its order, then the old
	podcastsubs_set_root(NULL);
	podcastsubs_set_root(argv[1]);
	static podcast_feed_t list[PODCASTSUBS_MAX];
	assert(podcastsubs_list(list, PODCASTSUBS_MAX) == PODCASTSUBS_MAX);
	assert(list[0].id == 1 && list[1].id == 2 && list[2].id == 3 && list[3].id == 5 && list[4].id == 7);
	assert(list[PODCASTSUBS_MAX - 2].id == PODCASTSUBS_MAX + 1);
	assert(list[PODCASTSUBS_MAX - 1].id == 1000);

	puts("podcastsubs tests passed");
	return 0;
}
