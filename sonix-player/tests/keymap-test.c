// What is saved about the buttons: every job by a name of its own that comes back
// as the same job, the names of 1.0.3 among them, and a stranger's leaves the
// button what it always was.
#include <assert.h>
#include <stdlib.h>

#include "src/system/input/keymap.c"

static char saved[8][2][32];

const char *config_get(const char *section, const char *key, const char *fallback) {
	(void)section;
	for (int i = 0; i < 8; i++) {
		if (!strcmp(saved[i][0], key)) {
			return saved[i][1];
		}
	}
	return fallback;
}
void config_set(const char *section, const char *key, const char *value) {
	(void)section;
	int i = 0;
	while (saved[i][0][0] && strcmp(saved[i][0], key)) {
		i++;
	}
	snprintf(saved[i][0], sizeof(saved[i][0]), "%s", key);
	snprintf(saved[i][1], sizeof(saved[i][1]), "%s", value);
}
bool config_save(void) { return true; }

int main(void) {
	static const char *const OLD[] = {"none", "play_pause", "prev", "next", "volume_up", "volume_down"};
	for (int a = 0; a < KEYMAP_ACTION_COUNT; a++) {
		keymap_set(KEYMAP_BTN_PLAY, (keymap_action_t)a);
		keymap_set_double(KEYMAP_BTN_VOL_UP, (keymap_action_t)a);
		assert(a >= 6 || !strcmp(config_get("", "button_play", ""), OLD[a]));
		actions[KEYMAP_BTN_PLAY] = double_action = KEYMAP_ACTION_COUNT;
		keymap_init();
		assert(keymap_get(KEYMAP_BTN_PLAY) == (keymap_action_t)a && keymap_double_action() == (keymap_action_t)a);
		assert(keymap_action_name((keymap_action_t)a)[0]);
	}
	config_set("", "button_play", "of a later version");
	config_set("", "double_action", "of a later version");
	keymap_init();
	assert(keymap_get(KEYMAP_BTN_PLAY) == KEYMAP_ACTION_PLAY_PAUSE && !keymap_double_enabled());
	return 0;
}
