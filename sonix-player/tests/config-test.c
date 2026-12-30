// A value with a line break in it, such as a file name off a card, must not
// write lines of its own into the settings file.
#include <assert.h>
#include <string.h>

#include "src/system/core/config.c"

int main(int argc, char **argv) {
	assert(argc == 2);
	char path[512];
	snprintf(path, sizeof(path), "%s/config.ini", argv[1]);
	config_init(path);
	config_set("eq", "preset", "/mine\n[wifi]\nenabled = 1");
	config_set("eq", "bad\nkey", "1");
	config_set("eq", "name", "plain = text");
	assert(config_save());
	config_init(path);
	assert(strcmp(config_get("eq", "preset", ""), "/mine") == 0);
	assert(strcmp(config_get("eq", "name", ""), "plain = text") == 0);
	assert(!config_get("wifi", "enabled", NULL) && !config_get("eq", "key", NULL));
	puts("config: ok");
}
