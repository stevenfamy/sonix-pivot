#include "theaudiodb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/system/core/json.h"
#include "src/system/net/http.h"

// 123 is the key TheAudioDB gives everybody for trying it out. A player that is
// handed out to the public needs one of its own.
#define AUDIODB_SEARCH "https://www.theaudiodb.com/api/v1/json/123/search.php?s="
#define AUDIODB_TIMEOUT_SECS 15
#define AUDIODB_MAX_BYTES (256 * 1024) // the artist's life in a dozen languages comes along
#define AUDIODB_NAME_MAX 256

// Whether `key` is one of `names`, which have commas between them.
static bool named(char *names, const char *key) {
	char *rest = names, *name;
	while ((name = strsep(&rest, ",")) != NULL) {
		char other[AUDIODB_NAME_MAX];
		deezer_name_key(name, other, sizeof(other));
		if (strcmp(other, key) == 0) {
			return true;
		}
	}
	return false;
}

static bool is_artist(const json_doc_t *doc, int artist, const char *key) {
	char names[AUDIODB_NAME_MAX], whole[AUDIODB_NAME_MAX];
	if (!json_obj_str(doc, artist, "strArtist", names, sizeof(names))) {
		return false;
	}
	deezer_name_key(names, whole, sizeof(whole)); // a comma may be part of it
	return strcmp(whole, key) == 0 ||
		   (json_obj_str(doc, artist, "strArtistAlternate", names, sizeof(names)) && named(names, key));
}

int audiodb_artist_pictures(const char *artist, artist_picture_t *list, int max) {
	static const char *const fields[] = {"strArtistThumb",	 "strArtistFanart",	 "strArtistFanart2",
										 "strArtistFanart3", "strArtistFanart4", "strArtistWideThumb"};
	if (!artist || !artist[0]) {
		return 0;
	}
	char query[3 * AUDIODB_NAME_MAX], address[sizeof(AUDIODB_SEARCH) + sizeof(query)];
	http_url_encode(artist, query, sizeof(query));
	snprintf(address, sizeof(address), AUDIODB_SEARCH "%s", query);
	char *body = NULL;
	int status = 0, count = -1;
	json_doc_t doc;
	if (http_get_ex(address, NULL, false, &body, NULL, AUDIODB_MAX_BYTES, AUDIODB_TIMEOUT_SECS, &status) &&
		json_parse(body, &doc)) {
		count = 0;
		char key[AUDIODB_NAME_MAX];
		deezer_name_key(artist, key, sizeof(key));
		int artists = json_get(&doc, json_root(&doc), "artists");
		for (int i = 0; i < json_len(&doc, artists); i++) {
			int one = json_at(&doc, artists, i);
			if (!is_artist(&doc, one, key)) {
				continue;
			}
			for (size_t f = 0; f < sizeof(fields) / sizeof(fields[0]) && count < max; f++) {
				artist_picture_t *picture = &list[count];
				// With room left for the end of the small one's address.
				char url[sizeof(picture->url) - 8];
				if (json_obj_str(&doc, one, fields[f], url, sizeof(url)) && strncmp(url, "https://", 8) == 0 &&
					strlen(url) < sizeof(url) - 1) {
					snprintf(picture->url, sizeof(picture->url), "%s", url);
					snprintf(picture->preview, sizeof(picture->preview), "%s/small", url);
					snprintf(picture->name, sizeof(picture->name), "%s", artist);
					count++;
				}
			}
		}
		json_free(&doc);
	}
	free(body);
	return count;
}
