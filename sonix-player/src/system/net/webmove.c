#include "webmove.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include "src/gui/shell/gui.h"
#include "src/system/core/utils.h"
#include "src/system/device/system.h"
#include "src/system/device/usb.h"
#include "src/system/library/filetree.h"
#include "src/system/library/pathmove.h"
#include "src/system/net/webcgi.h"

// Everything in memory that holds the path, and only then the next one's turn.
static void settle_cb(void *user) {
	(void)user;
	pathmove_settle();
	filetree_release();
	storage_card_files_recheck();
}

// The card as the page knows it, in the player's own name for it. False for
// anything that is not something on the card, spelled out.
static bool own_path(const char *asked, char *out, size_t size) {
	size_t n = strlen(WEBCGI_CARD);
	const char *root = storage_sd_root();
	if (strncmp(asked, WEBCGI_CARD "/", n + 1) != 0 || !root || !root[0]) {
		return false;
	}
	size_t len = strlen(asked);
	while (len > n && asked[len - 1] == '/') {
		len--;
	}
	int wrote = snprintf(out, size, "%s%.*s", root, (int)(len - n), asked + n);
	return wrote > 0 && (size_t)wrote < size && path_spelled_out(out, root);
}

static bool move_now(const char *asked_from, const char *asked_to) {
	char from[FILETREE_PATH_MAX], to[FILETREE_PATH_MAX];
	if (!own_path(asked_from, from, sizeof(from)) || !own_path(asked_to, to, sizeof(to)) || filetree_within(to, from)) {
		return false;
	}
	// The files page may be at work, or the interface not round yet from the one before.
	for (int i = 0; !filetree_claim(); i++) {
		if (i == 200) {
			return false;
		}
		usleep(50 * 1000);
	}
	// In this order: see storage_export().
	if (usb_storage_active() || !storage_sd_ready()) {
		filetree_release();
		return false;
	}
	pathmove_result_t result = pathmove(from, to, NULL);
	printf("wifitransfer: '%s' -> '%s' %s\n", from, to, result == PATHMOVE_FAILED ? "FAILED" : "moved");
	while (!gui_post(settle_cb, NULL)) {
		usleep(50 * 1000);
	}
	return result != PATHMOVE_FAILED;
}

// One request: the two paths, each with its end, and for an answer one letter.
static void answer(int fd) {
	char asked[WEBCGI_PATH_MAX * 2];
	size_t have = 0, ends = 0;
	while (have < sizeof(asked) && ends < 2) {
		ssize_t got = read(fd, asked + have, sizeof(asked) - have);
		if (got <= 0) {
			return;
		}
		for (ssize_t i = 0; i < got; i++) {
			ends += asked[have++] == '\0';
		}
	}
	if (ends == 2) {
		(void)!write(fd, move_now(asked, asked + strlen(asked) + 1) ? "y" : "n", 1);
	}
}

static void *answer_thread(void *arg) {
	int fd = (int)(intptr_t)arg;
	thread_be_background("webmove");
	for (;;) {
		int one = accept(fd, NULL, NULL);
		if (one < 0) {
			if (errno != EINTR && errno != ECONNABORTED) {
				usleep(500 * 1000);
			}
			continue;
		}
		struct timeval patience = {.tv_sec = 5};
		setsockopt(one, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
		answer(one);
		close(one);
	}
	return NULL;
}

void webmove_start(void) {
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	static bool started;
	pthread_mutex_lock(&lock);
	if (!started) {
		struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = WEBMOVE_SOCKET};
		int fd = socket(AF_UNIX, SOCK_STREAM, 0);
		unlink(WEBMOVE_SOCKET);
		pthread_t thread;
		// Nobody can connect before listen(), and then it is the player's alone.
		started = fd >= 0 && fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 && bind(fd, (struct sockaddr *)&at, sizeof(at)) == 0 &&
				  chmod(WEBMOVE_SOCKET, 0600) == 0 && listen(fd, 4) == 0 &&
				  pthread_create(&thread, NULL, answer_thread, (void *)(intptr_t)fd) == 0;
		if (started) {
			pthread_detach(thread);
		} else {
			perror("wifitransfer: renaming");
			if (fd >= 0) {
				close(fd);
			}
		}
	}
	pthread_mutex_unlock(&lock);
}
