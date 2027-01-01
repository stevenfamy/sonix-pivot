#include "albumpicks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char **deck; // album values; those before deck_at have been dealt
static int deck_count, deck_at;

static bool held(const albumpick_t *hand, const char *value) {
	for (int i = 0; i < ALBUMPICKS; i++) {
		if (hand[i].album.value[0] && library_album_same(hand[i].album.value, value)) {
			return true;
		}
	}
	return false;
}

static void put_last(const albumpick_t *hand) {
	for (int i = 0, left = deck_count; left > 0; left--) {
		char *value = deck[i];
		if (held(hand, value)) {
			memmove(&deck[i], &deck[i + 1], (size_t)(deck_count - 1 - i) * sizeof(*deck));
			deck[deck_count - 1] = value;
		} else {
			i++;
		}
	}
}

// Those seen just now come last in it, and those on the table after them.
static void deck_new(const albumpick_t *seen, const albumpick_t *hand) {
	for (int i = 0; i < deck_count; i++) {
		free(deck[i]);
	}
	free(deck);
	deck_count = library_forgotten_albums(&deck);
	deck_at = 0;
	put_last(seen);
	put_last(hand);
}

static bool find(albumpick_t *pick) {
	if (!pick->album.value[0] || !library_pin_find(&pick->album)) {
		return false;
	}
	library_album_title(pick->album.value, pick->album.name, sizeof(pick->album.name));
	library_album_artist(pick->album.value, pick->artist, sizeof(pick->artist));
	return true;
}

int albumpicks_deal(albumpick_t hand[ALBUMPICKS], bool others, bool *all) {
	albumpick_t seen[ALBUMPICKS];
	memcpy(seen, hand, sizeof(seen));
	for (int i = 0; i < ALBUMPICKS; i++) {
		if (others || !find(&hand[i])) {
			memset(&hand[i], 0, sizeof(hand[i]));
		}
	}
	// So few that there may be more by now.
	bool fresh = deck_count <= ALBUMPICKS;
	if (fresh) {
		deck_new(seen, hand);
	}
	int count = 0;
	for (int i = 0; i < ALBUMPICKS; i++) {
		while (!hand[i].album.value[0]) {
			if (deck_at == deck_count) {
				if (fresh) {
					break;
				}
				fresh = true;
				deck_new(seen, hand);
				continue;
			}
			const char *value = deck[deck_at++];
			if (held(hand, value)) {
				continue;
			}
			albumpick_t pick = {.album.kind = LIBRARY_PIN_ALBUM};
			snprintf(pick.album.value, sizeof(pick.album.value), "%s", value);
			if (find(&pick)) {
				hand[i] = pick;
			}
		}
		if (hand[i].album.value[0]) {
			if (count != i) {
				hand[count] = hand[i];
				memset(&hand[i], 0, sizeof(hand[i]));
			}
			count++;
		}
	}
	*all = deck_count <= ALBUMPICKS;
	return count;
}
