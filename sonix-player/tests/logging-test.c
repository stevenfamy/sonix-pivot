// The log's two limits: what is held in memory while the card is away, and the
// file on the card, which becomes the old one when it is full.
#define _GNU_SOURCE
#include <assert.h>
#include <sys/wait.h>

#include "src/system/core/logging.c"

bool config_get_bool(const char *s, const char *k, bool d) { return (s && k) || d; }
void config_set_bool(const char *s, const char *k, bool v) { (void)s, (void)k, (void)v; }
bool config_save(void) { return true; }
const char *tr(const char *key) { return key; }
void thread_be_background(const char *name) { (void)name; }
void thread_be_realtime(const char *name, int priority) { (void)name, (void)priority; }

static off_t size_of(const char *path) {
	struct stat st;
	return stat(path, &st) == 0 ? st.st_size : -1;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	int say = dup(STDOUT_FILENO);
	char path[600], old[600];
	snprintf(path, sizeof(path), "%s/.local/" LOG_FILE_NAME, argv[1]);
	snprintf(old, sizeof(old), "%s/.local/" LOG_OLD_NAME, argv[1]);

	logging_init();
	logging_attach_sd(argv[1]);
	assert(on_sd);

	// the card is away, and a lot is said
	logging_suspend_for_usb();
	assert(!on_sd && usb_stream);
	for (int i = 0; i < 5000; i++) {
		printf("while it is away %d\n", i);
		if (i % 500 == 0) {
			logging_flush();
		}
	}
	logging_flush();
	struct stat st;
	assert(fstat(STDOUT_FILENO, &st) == 0 && st.st_size >= HELD_MAX && st.st_size < HELD_MAX + QUEUE_WRITE_MAX);
	logging_resume_after_usb();
	assert(on_sd && !holding);
	printf("back again\n");
	logging_flush();
	assert(size_of(path) > HELD_MAX);

	// and the file fills up
	assert(truncate(path, LOG_MAX_BYTES) == 0);
	printf("the last line of the old one\n");
	logging_flush();
	for (int i = 0; i < 40 && size_of(old) < 0; i++) {
		usleep(100 * 1000);
	}
	assert(size_of(old) > LOG_MAX_BYTES);
	printf("the first line of the new one\n");
	logging_flush();
	assert(size_of(path) > 0 && size_of(path) < 1000);

	// a program started from here takes no open file along
	FILE *song = fopen(path, "rb");
	pid_t pid = fork();
	if (pid == 0) {
		logging_child_stdio();
		_exit(fcntl(fileno(song), F_GETFD) & FD_CLOEXEC ? 0 : 1);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid && status == 0);

	dprintf(say, "logging: ok\n");
	return 0;
}
