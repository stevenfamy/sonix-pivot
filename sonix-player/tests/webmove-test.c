// Renaming on the Wi-Fi transfer's page: from the browser's request to the
// player's own move, and what is not let through.
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define SESSION_PATH "session"
#define PROGRAM_DIR "programs"
#define WEBMOVE_SOCKET "move.sock"
#include "src/system/net/webcgi.c"
#include "src/system/net/webmove.c"

static char card[400];
static bool with_computer, ready = true;
static atomic_int moves, settled, rechecked;
static atomic_bool taken;
const char *storage_sd_root(void) { return card; }
bool storage_sd_ready(void) { return ready; }
bool usb_storage_active(void) { return with_computer; }
void storage_card_files_recheck(void) { rechecked++; }
void thread_be_background(const char *name) { (void)name; }
bool filetree_claim(void) { return !atomic_exchange(&taken, true); }
void filetree_release(void) { atomic_store(&taken, false); }
bool filetree_within(const char *inner, const char *outer) {
	size_t n = strlen(outer);
	return strncmp(inner, outer, n) == 0 && (inner[n] == '\0' || inner[n] == '/');
}
pathmove_result_t pathmove(const char *from, const char *to, void (*advance)(size_t)) {
	assert(atomic_load(&taken) && !advance);
	moves++;
	return access(to, F_OK) != 0 && rename(from, to) == 0 ? PATHMOVE_DONE : PATHMOVE_FAILED;
}
void pathmove_settle(void) { settled++; }

// The interface: a moment later, on a thread of its own, and full at first.
static void (*to_do)(void *);
static void *interface(void *user) {
	usleep(50 * 1000);
	to_do(user);
	return NULL;
}
bool gui_post(void (*cb)(void *), void *user) {
	static int asked;
	if (asked++ % 3 == 0) {
		return false;
	}
	to_do = cb;
	pthread_t t;
	assert(pthread_create(&t, NULL, interface, user) == 0);
	return pthread_detach(t) == 0;
}

static char said_back[4096];

static const char *ask(const char *method, const char *body) {
	int in[2], out[2];
	assert(pipe(in) == 0 && pipe(out) == 0);
	fflush(NULL);
	pid_t pid = fork();
	if (pid == 0) {
		char length[24];
		snprintf(length, sizeof(length), "%zu", strlen(body));
		setenv("GATEWAY_INTERFACE", "CGI/1.1", 1);
		setenv("REQUEST_METHOD", method, 1);
		setenv("CONTENT_LENGTH", length, 1);
		dup2(in[0], 0);
		dup2(out[1], 1);
		close(in[0]), close(in[1]), close(out[0]), close(out[1]);
		char *argv[] = {(char *)"/x/sonix-move", NULL};
		assert(webcgi_should_run(1, argv));
		int rc = webcgi_main(argv);
		fflush(stdout);
		_exit(rc);
	}
	close(in[0]), close(out[1]);
	(void)!write(in[1], body, strlen(body));
	close(in[1]);
	size_t n = 0;
	ssize_t got;
	while ((got = read(out[0], said_back + n, sizeof(said_back) - 1 - n)) > 0) {
		n += (size_t)got;
	}
	said_back[n] = '\0';
	close(out[0]);
	waitpid(pid, NULL, 0);
	return said_back;
}

static bool says(const char *text) { return strstr(said_back, text) != NULL; }

static bool on_card(const char *name) {
	char path[600];
	snprintf(path, sizeof(path), "%s/%s", card, name);
	return access(path, F_OK) == 0;
}

static void refused(const char *body) {
	int before = moves;
	ask("POST", body);
	if (!says("Status: 4") || moves != before) {
		fprintf(stderr, "let through: %s\n%s\n", body, said_back);
		abort();
	}
}

#define ROOT "%2Fdata%2Fmnt%2Fsd_0%2F"

int main(void) {
	char dir[] = "/tmp/webmove-test.XXXXXX";
	assert(mkdtemp(dir) && chdir(dir) == 0 && getcwd(card, sizeof(card) - 8));
	signal(SIGPIPE, SIG_IGN);
	strcat(card, "/card");
	assert(mkdir("card", 0755) == 0 && mkdir("card/a", 0755) == 0 && mkdir("card/b", 0755) == 0);
	fclose(fopen("card/a/1.mp3", "w"));

	// nobody there to ask, and nobody let in
	assert(webcgi_session_begin(false));
	ask("POST", "oldPath=" ROOT "a&newPath=" ROOT "c");
	assert(says("Status: 503") && on_card("a"));
	webmove_start();
	webmove_start(); // once is enough
	struct stat st;
	assert(stat("move.sock", &st) == 0 && (st.st_mode & 0777) == 0600);
	webcgi_session_end();
	refused("oldPath=" ROOT "a&newPath=" ROOT "c");
	assert(webcgi_session_begin(true));
	refused("oldPath=" ROOT "a&newPath=" ROOT "c");
	assert(webcgi_session_begin(false));

	// a name the shell would have made something else of, twice in a row
	ask("POST", "oldPath=" ROOT "a%2F1.mp3&newPath=" ROOT "b%2F%24NOT+%5B12%5D+%22%60%C3%A9.mp3");
	assert(says("Content-Type: application/json") && !says("Status:") && on_card("b/$NOT [12] \"`\xC3\xA9.mp3"));
	ask("POST", "newPath=" ROOT "a%2F1.mp3&oldPath=" ROOT "b%2F%24NOT+%5B12%5D+%22%60%C3%A9.mp3");
	assert(!says("Status:") && on_card("a/1.mp3") && moves == 2);
	// a folder, with the slash the listing gives it
	ask("POST", "oldPath=" ROOT "a%2F&newPath=" ROOT "c%2F");
	assert(!says("Status:") && on_card("c/1.mp3") && !on_card("a"));

	// a name that is taken
	ask("POST", "oldPath=" ROOT "c&newPath=" ROOT "b");
	assert(says("Status: 409") && on_card("c/1.mp3") && on_card("b"));

	// not on the card, or not spelled out
	refused("oldPath=" ROOT "c");
	refused("newPath=" ROOT "c");
	refused("oldPath=&newPath=" ROOT "d");
	refused("oldPath=" ROOT "&newPath=" ROOT "d");
	refused("oldPath=" ROOT "c&newPath=" ROOT);
	refused("oldPath=" ROOT "c&newPath=%2Fdata%2Fmnt%2Fsd_0");
	refused("oldPath=" ROOT "c&newPath=%2Fdata%2Fmnt%2Fsd_01%2Fc");
	refused("oldPath=" ROOT "c&newPath=%2Fetc%2Fc");
	refused("oldPath=%2Fetc%2Fpasswd&newPath=" ROOT "d");
	refused("oldPath=" ROOT "c&newPath=" ROOT "..%2Fd");
	refused("oldPath=" ROOT "b%2F..%2F..%2Fsession&newPath=" ROOT "d");
	refused("oldPath=" ROOT ".&newPath=" ROOT "d");
	refused("oldPath=" ROOT "c&newPath=" ROOT "b%2F%2Fd");
	refused("oldPath=" ROOT "c&newPath=" ROOT "c%2Fd");
	refused("oldPath=" ROOT "c%00&newPath=" ROOT "c%2F.");
	static char big[20000];
	memset(big, 'x', sizeof(big) - 1);
	memcpy(big, "newPath=" ROOT "d&oldPath=" ROOT, strlen("newPath=" ROOT "d&oldPath=" ROOT));
	refused(big);
	big[3000] = '\0';
	refused(big);
	ask("GET", "");
	assert(says("Status: 405"));

	// while a computer has the card, or there is none
	with_computer = true;
	refused("oldPath=" ROOT "c&newPath=" ROOT "d");
	with_computer = false, ready = false;
	refused("oldPath=" ROOT "c&newPath=" ROOT "d");
	ready = true;

	// one that comes while the files page is at work waits for it
	while (atomic_exchange(&taken, true)) {
		usleep(1000);
	}
	pid_t other = fork();
	if (other == 0) {
		ask("POST", "oldPath=" ROOT "c&newPath=" ROOT "d");
		_exit(says("Status:"));
	}
	usleep(300 * 1000);
	assert(on_card("c") && !on_card("d"));
	filetree_release();
	int status;
	assert(waitpid(other, &status, 0) == other && status == 0 && on_card("d"));

	for (int i = 0; i < 100 && settled != moves; i++) {
		usleep(10 * 1000);
	}
	assert(settled == moves && rechecked == moves && !atomic_load(&taken));

	char clean[64];
	assert(chdir("/") == 0);
	snprintf(clean, sizeof(clean), "rm -rf %s", dir);
	assert(system(clean) == 0);
	puts("webmove test passed");
	return 0;
}
