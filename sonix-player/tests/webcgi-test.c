// The code of the Wi-Fi transfer: who gets past the page's gate, and who does not.
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SESSION_PATH "session"
#define PROGRAM_DIR "programs"
#include "src/system/net/webcgi.c"

static char answer[4096];

// One request the way the server makes it: its name, its headers, its body.
static const char *ask(const char *name, const char *method, const char *cookie, const char *body) {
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
		setenv("QUERY_STRING", "path=/data/mnt/not/there", 1);
		if (cookie) {
			setenv("HTTP_COOKIE", cookie, 1);
		} else {
			unsetenv("HTTP_COOKIE");
		}
		dup2(in[0], 0);
		dup2(out[1], 1);
		close(in[0]), close(in[1]), close(out[0]), close(out[1]);
		char *argv[] = {(char *)name, NULL};
		assert(webcgi_should_run(1, argv));
		int rc = webcgi_main(argv);
		fflush(stdout);
		_exit(rc);
	}
	close(in[0]), close(out[1]);
	assert(write(in[1], body, strlen(body)) == (ssize_t)strlen(body));
	close(in[1]);
	size_t n = 0;
	ssize_t got;
	while ((got = read(out[0], answer + n, sizeof(answer) - 1 - n)) > 0) {
		n += (size_t)got;
	}
	answer[n] = '\0';
	close(out[0]);
	waitpid(pid, NULL, 0);
	return answer;
}

static bool says(const char *text) { return strstr(answer, text) != NULL; }

static double now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static void try_code(const char *code) {
	char body[64];
	snprintf(body, sizeof(body), "code=%s", code);
	ask("sonix-code", "POST", NULL, body);
}

int main(void) {
	char dir[] = "/tmp/webcgi-test.XXXXXX", code[8], second[8], wrong[8], cookie[128], old[128];
	bool locked = true;
	assert(mkdtemp(dir) && chdir(dir) == 0 && mkdir("programs", 0755) == 0);

	// a stand-in for the firmware's program: says it ran, and passes its body on
	FILE *f = fopen("programs/upload.cgi", "w");
	fputs("#!/bin/sh\nprintf 'Content-Type: text/plain\\r\\n\\r\\nran:'\ncat\n", f);
	fclose(f);
	chmod("programs/upload.cgi", 0755);

	// only a web server, and only under a published name
	char *player[] = {"sonix_player", NULL}, *upload[] = {"/x/upload", NULL};
	assert(!webcgi_should_run(1, upload));
	setenv("GATEWAY_INTERFACE", "CGI/1.1", 1);
	assert(!webcgi_should_run(1, player) && webcgi_should_run(1, upload));
	unsetenv("GATEWAY_INTERFACE");

	// no transfer: nobody gets anything
	webcgi_session_end();
	ask("upload", "POST", NULL, "x");
	assert(says("Status: 401") && !says("ran:"));
	assert(!webcgi_session_code(code, &locked));

	// without a code everything answers, and there is none to show
	assert(webcgi_session_begin(false));
	assert(!webcgi_session_code(code, &locked) && !locked);
	ask("upload", "POST", NULL, "x");
	assert(says("ran:x"));
	ask("sonix-list", "GET", NULL, "");
	assert(says("Status: 404"));

	// with one: six digits, in a file that is nobody else's
	assert(webcgi_session_begin(true));
	struct stat st;
	assert(stat("session", &st) == 0 && (st.st_mode & 07777) == 0600);
	assert(webcgi_session_code(code, &locked) && !locked);
	assert(strlen(code) == 6 && strspn(code, "0123456789") == 6);
	const char *names[] = {"list", "upload", "download", "create", "move", "delete", "sonix-list"};
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		ask(names[i], "POST", NULL, "x");
		assert(says("Status: 401") && !says("ran:"));
	}

	// a wrong one waits a second; the right one opens
	snprintf(wrong, sizeof(wrong), "%s", code);
	wrong[5] = wrong[5] == '0' ? '1' : '0';
	double start = now();
	try_code(wrong);
	assert(says("Status: 403") && !says("Set-Cookie") && now() - start >= 0.9);
	try_code("");
	assert(says("Status: 403"));
	char longer[16];
	snprintf(longer, sizeof(longer), "%s0", code);
	try_code(longer);
	assert(says("Status: 403"));
	ask("sonix-code", "GET", NULL, "");
	assert(says("Status: 405"));
	try_code(code);
	assert(says("Set-Cookie: sonix-transfer=") && says("; HttpOnly") && says("; SameSite=Strict") && !says(code));
	const char *at = strstr(answer, "sonix-transfer=");
	snprintf(cookie, sizeof(cookie), "%.*s", (int)strcspn(at, ";"), at);

	// the cookie, alone or among others, and nothing that only looks like it
	ask("upload", "POST", cookie, "some bytes");
	assert(says("ran:some bytes"));
	char others[256];
	snprintf(others, sizeof(others), "a=b; %s; c=d", cookie);
	ask("upload", "POST", others, "x");
	assert(says("ran:x"));
	ask("sonix-list", "GET", cookie, "");
	assert(says("Status: 404"));
	snprintf(others, sizeof(others), "x%s", cookie);
	ask("upload", "POST", others, "x");
	assert(says("Status: 401"));
	snprintf(others, sizeof(others), "%s0", cookie);
	ask("upload", "POST", others, "x");
	assert(says("Status: 401"));
	ask("upload", "POST", "sonix-transfer=", "x");
	assert(says("Status: 401"));

	// ten wrong ones in a row, sent all at once; the right one starts the count again
	for (int i = 0; i < 10; i++) {
		if (fork() == 0) {
			try_code(wrong);
			_exit(0);
		}
	}
	while (wait(NULL) > 0) {
	}
	assert(webcgi_session_code(second, &locked) && locked);
	start = now();
	try_code(code);
	assert(says("Status: 423") && !says("Set-Cookie"));
	ask("upload", "POST", NULL, "x");
	assert(says("Status: 423"));
	ask("upload", "POST", cookie, "x"); // whoever is in stays in
	assert(says("ran:x"));

	// switched on again: another code, and yesterday's cookie is worth nothing
	snprintf(old, sizeof(old), "%s", cookie);
	assert(webcgi_session_begin(true));
	assert(webcgi_session_code(second, &locked) && !locked);
	ask("upload", "POST", old, "x");
	assert(says("Status: 401"));
	webcgi_session_end();
	assert(access("session", F_OK) != 0);

	// a file that is cut short lets nobody in
	f = fopen("session", "w");
	fputs("o", f);
	fclose(f);
	ask("upload", "POST", NULL, "x");
	assert(says("Status: 401"));

	char clean[64];
	snprintf(clean, sizeof(clean), "rm -rf %s", dir);
	assert(system(clean) == 0);
	puts("webcgi test passed");
	return 0;
}
