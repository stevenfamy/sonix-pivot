#include "webcgi.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

// The root the stock CGI programs are allowed to look at, compiled into them
// and repeated here: this answers the same URL, so it applies the same rule.
// Nothing outside /data/mnt is any of the web page's business.
#define CGI_ROOT "/data/mnt/"

#define MAX_PATH WEBCGI_PATH_MAX

// What the player and the programs of the page share while a transfer is on.
#ifndef SESSION_PATH
#define SESSION_PATH "/tmp/sonix-transfer.session"
#endif

// The firmware's own programs, on the read-only partition.
#ifndef PROGRAM_DIR
#define PROGRAM_DIR "/usr/share/web/cgi-bin"
#endif

#define COOKIE_NAME "sonix-transfer"
#define WRONG_MAX 10

// The names this binary answers to, and the program behind each; those without
// one are answered here.
static const struct {
	const char *name;
	const char *program;
} published[] = {
	{"sonix-list", NULL},
	{"sonix-code", NULL},
	{"sonix-move", NULL},
	{"list", PROGRAM_DIR "/list.cgi"},
	{"upload", PROGRAM_DIR "/upload.cgi"},
	{"download", PROGRAM_DIR "/download.cgi"},
	{"create", PROGRAM_DIR "/create.cgi"},
	{"move", PROGRAM_DIR "/move.cgi"},
	{"delete", PROGRAM_DIR "/delete.cgi"},
};
#define PUBLISHED ((int)(sizeof(published) / sizeof(published[0])))

// ---------------------------------------------------------------------------
// the session: the code on the player's page, and the cookie it is traded for
// ---------------------------------------------------------------------------

#define ASKS 'c' // a code is asked for
#define OPEN 'o' // it is switched off

typedef struct {
	char mode;	   // one of the two above; anything else lets nobody in
	uint8_t wrong; // codes in a row that were not it
	char code[7];
	char token[33];
} session_t;

static bool session_read(int fd, session_t *s) {
	return pread(fd, s, sizeof(*s), 0) == (ssize_t)sizeof(*s) && (s->mode == ASKS || s->mode == OPEN);
}

static bool session_load(session_t *s) {
	int fd = open(SESSION_PATH, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	bool ok = fd >= 0 && session_read(fd, s);
	if (fd >= 0) {
		close(fd);
	}
	return ok;
}

bool webcgi_session_begin(bool ask) {
	webcgi_session_end();

	session_t s = {.mode = ask ? ASKS : OPEN};
	if (ask) {
		struct {
			uint32_t code;
			uint8_t token[16];
		} random;
		int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
		bool got = fd >= 0 && read(fd, &random, sizeof(random)) == (ssize_t)sizeof(random);
		if (fd >= 0) {
			close(fd);
		}
		if (!got) {
			return false;
		}
		snprintf(s.code, sizeof(s.code), "%06u", (unsigned)(random.code % 1000000u));
		for (int i = 0; i < 16; i++) {
			snprintf(s.token + i * 2, 3, "%02x", random.token[i]);
		}
	}

	int fd = open(SESSION_PATH, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0) {
		return false;
	}
	bool ok = write(fd, &s, sizeof(s)) == (ssize_t)sizeof(s);
	close(fd);
	return ok;
}

void webcgi_session_end(void) { unlink(SESSION_PATH); }

bool webcgi_session_code(char *out, bool *locked) {
	session_t s;
	bool asks = session_load(&s) && s.mode == ASKS;
	*locked = asks && s.wrong >= WRONG_MAX;
	snprintf(out, sizeof(s.code), "%.6s", asks ? s.code : "");
	return asks;
}

// Looks at every byte whatever the first ones say, so that the time it takes tells nothing.
static bool same(const char *a, const char *b, size_t size) {
	unsigned char differs = 0;
	for (size_t i = 0; i < size; i++) {
		differs |= (unsigned char)(a[i] ^ b[i]);
	}
	return differs == 0;
}

// Whether the browser sent this session's cookie.
static bool cookie_fits(const session_t *s) {
	static const char name[] = COOKIE_NAME "=";

	for (const char *at = getenv("HTTP_COOKIE"); at && *at;) {
		at += strspn(at, "; ");
		size_t len = strcspn(at, ";");
		if (strncmp(at, name, sizeof(name) - 1) == 0 && len == sizeof(name) - 1 + sizeof(s->token) - 1) {
			return same(at + sizeof(name) - 1, s->token, sizeof(s->token) - 1);
		}
		at += len;
	}
	return false;
}

// ---------------------------------------------------------------------------
// the query string
// ---------------------------------------------------------------------------

static int hexval(char c) {
	if (c >= '0' && c <= '9') {
		return c - '0';
	}
	if (c >= 'a' && c <= 'f') {
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F') {
		return c - 'A' + 10;
	}
	return -1;
}

// %20 -> space, + -> space, in place.
static void url_decode(char *s) {
	char *out = s;

	for (char *in = s; *in; in++) {
		if (*in == '+') {
			*out++ = ' ';
		} else if (*in == '%' && hexval(in[1]) >= 0 && hexval(in[2]) >= 0) {
			*out++ = (char)((hexval(in[1]) << 4) | hexval(in[2]));
			in += 2;
		} else {
			*out++ = *in;
		}
	}
	*out = '\0';
}

// Writes the decoded value of `key` from a query string into `out`. False if
// the key is not there.
static bool query_value(const char *query, const char *key, char *out, size_t size) {
	size_t key_len = strlen(key);

	for (const char *at = query; at && *at;) {
		const char *amp = strchr(at, '&');
		size_t pair_len = amp ? (size_t)(amp - at) : strlen(at);

		if (pair_len > key_len && at[key_len] == '=' && strncmp(at, key, key_len) == 0) {
			size_t value_len = pair_len - key_len - 1;
			if (value_len >= size) {
				value_len = size - 1;
			}
			memcpy(out, at + key_len + 1, value_len);
			out[value_len] = '\0';
			url_decode(out);
			return true;
		}

		at = amp ? amp + 1 : NULL;
	}

	return false;
}

// ---------------------------------------------------------------------------
// output
// ---------------------------------------------------------------------------

// JSON string escaping. FAT and exFAT forbid quotes and backslashes in names,
// so a card should never produce one, but this reads a real directory and any
// name it finds must still come out as valid JSON.
static void print_json_string(const char *s) {
	putchar('"');
	for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
		switch (*p) {
		case '"':
			fputs("\\\"", stdout);
			break;
		case '\\':
			fputs("\\\\", stdout);
			break;
		case '\n':
			fputs("\\n", stdout);
			break;
		case '\r':
			fputs("\\r", stdout);
			break;
		case '\t':
			fputs("\\t", stdout);
			break;
		default:
			if (*p < 0x20) {
				printf("\\u%04x", *p);
			} else {
				putchar((char)*p); // UTF-8 passes through untouched
			}
			break;
		}
	}
	putchar('"');
}

static void fail_as(const char *status, const char *why) {
	printf("Status: %s\r\n", status);
	printf("Cache-Control: no-store\r\n");
	printf("Content-Type: application/json; charset=utf-8\r\n\r\n");
	printf("{\"error\":");
	print_json_string(why);
	printf("}\n");
}

static void fail(const char *why) { fail_as("404 Not Found", why); }

static void fail_closed(bool locked) {
	fail_as(locked ? "423 Locked" : "401 Unauthorized", locked ? "too many wrong codes" : "code needed");
}

// ---------------------------------------------------------------------------
// sonix-code: the code, for a cookie
// ---------------------------------------------------------------------------

static bool posted(void) {
	const char *method = getenv("REQUEST_METHOD");
	if (method && strcmp(method, "POST") == 0) {
		return true;
	}
	fail_as("405 Method Not Allowed", "post it");
	return false;
}

// What was posted, as far as it fits. Nobody is waited for.
static void read_body(char *body, size_t size) {
	alarm(10);
	const char *length = getenv("CONTENT_LENGTH");
	size_t want = length ? strtoul(length, NULL, 10) : 0, have = 0;
	if (want > size - 1) {
		want = size - 1;
	}
	while (have < want) {
		ssize_t n = read(STDIN_FILENO, body + have, want - have);
		if (n <= 0) {
			break;
		}
		have += (size_t)n;
	}
	body[have] = '\0';
	alarm(0);
}

static int trade_code(void) {
	if (!posted()) {
		return 1;
	}
	char body[32]; // "code=123456" is all there is to read
	read_body(body, sizeof(body));
	char given[sizeof(body)] = "";
	query_value(body, "code", given, sizeof(given));

	// Locked from the count to the count: requests sent side by side get no more tries.
	session_t s;
	int fd = open(SESSION_PATH, O_RDWR | O_CLOEXEC | O_NOFOLLOW);
	bool asks = fd >= 0 && flock(fd, LOCK_EX) == 0 && session_read(fd, &s) && s.mode == ASKS;
	if (!asks || s.wrong >= WRONG_MAX) {
		fail_closed(asks);
		return 1;
	}
	bool right = same(given, s.code, sizeof(s.code));
	s.wrong = right ? 0 : s.wrong + 1;
	bool counted = pwrite(fd, &s, sizeof(s), 0) == (ssize_t)sizeof(s);
	close(fd);

	if (!right || !counted) {
		sleep(1);
		if (s.wrong >= WRONG_MAX) {
			fail_closed(true);
		} else {
			fail_as("403 Forbidden", "wrong code");
		}
		return 1;
	}
	printf("Set-Cookie: " COOKIE_NAME "=%s; Path=/; HttpOnly; SameSite=Strict\r\n", s.token);
	printf("Cache-Control: no-store\r\n");
	printf("Content-Type: application/json; charset=utf-8\r\n\r\n{}\n");
	return 0;
}

// ---------------------------------------------------------------------------

// The place in `published` of the name this was started under, -1 for another.
static int published_as(const char *name) {
	const char *slash = strrchr(name, '/');
	for (int i = 0; i < PUBLISHED; i++) {
		if (strcmp(slash ? slash + 1 : name, published[i].name) == 0) {
			return i;
		}
	}
	return -1;
}

bool webcgi_should_run(int argc, char **argv) {
	// Every web server sets this before running a CGI, and nothing else does.
	if (getenv("GATEWAY_INTERFACE") == NULL) {
		return false;
	}

	// And argv[0] has to be a published CGI name, not the player started from
	// a shell that happens to have that variable exported.
	return argc > 0 && argv[0] && published_as(argv[0]) >= 0;
}

static int list_folder(void);
static int move_on_card(void);

int webcgi_main(char **argv) {
	int what = published_as(argv[0]);
	if (strcmp(published[what].name, "sonix-code") == 0) {
		return trade_code();
	}

	session_t s;
	bool known = session_load(&s);
	if (!known || (s.mode == ASKS && !cookie_fits(&s))) {
		fail_closed(known && s.wrong >= WRONG_MAX);
		return 1;
	}
	const char *program = published[what].program;
	bool moves = strcmp(published[what].name, "sonix-move") == 0;
	if (!program && !moves) {
		return list_folder();
	}

	// thttpd ends the program it started after thirty seconds, which is less than
	// a large file takes. So that one is this process, and the work is done by a
	// child of it: what they read and write stays open until the child is done.
	if (fork() > 0) {
		_exit(0);
	}
	if (moves) {
		return move_on_card();
	}
	execl(program, strrchr(program, '/') + 1, (char *)NULL);
	fail_as("500 Internal Error", "cannot run the program");
	return 1;
}

// ---------------------------------------------------------------------------
// sonix-move: the player does it
// ---------------------------------------------------------------------------

static int move_on_card(void) {
	// A letter of a name is up to three in the body.
	static char body[2 * 3 * MAX_PATH + 32], from[sizeof(body)], to[sizeof(body)];
	if (!posted()) {
		return 1;
	}
	read_body(body, sizeof(body));
	if (!query_value(body, "oldPath", from, sizeof(from)) || !query_value(body, "newPath", to, sizeof(to)) ||
		strlen(from) >= MAX_PATH || strlen(to) >= MAX_PATH) {
		fail_as("400 Bad Request", "two paths needed");
		return 1;
	}

	struct sockaddr_un at = {.sun_family = AF_UNIX, .sun_path = WEBMOVE_SOCKET};
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	char said = '\0';
	if (fd < 0 || connect(fd, (struct sockaddr *)&at, sizeof(at)) != 0) {
		fail_as("503 Service Unavailable", "the player does not answer");
		return 1;
	}
	char both[2 * MAX_PATH];
	size_t first = strlen(from) + 1, size = first + strlen(to) + 1;
	memcpy(both, from, first);
	memcpy(both + first, to, size - first);
	if (write(fd, both, size) != (ssize_t)size || read(fd, &said, 1) != 1 || said != 'y') {
		fail_as("409 Conflict", "not moved");
		return 1;
	}
	printf("Cache-Control: no-store\r\n");
	printf("Content-Type: application/json; charset=utf-8\r\n\r\n{}\n");
	return 0;
}

static int list_folder(void) {
	const char *query = getenv("QUERY_STRING");
	if (!query) {
		query = "";
	}

	char path[MAX_PATH];
	if (!query_value(query, "path", path, sizeof(path)) || !path[0]) {
		fail("no path");
		return 1;
	}

	char hidden_flag[8] = "";
	bool hidden = query_value(query, "hidden", hidden_flag, sizeof(hidden_flag)) && hidden_flag[0] == '1';

	// Same rule as the programs this stands in for: below /data/mnt, and no
	// climbing out of it. This runs as root (thttpd's user= says so), so without
	// the check the transfer page could ask for a listing of /etc.
	size_t len = strlen(path);
	bool climbs = strstr(path, "/../") != NULL || (len >= 3 && strcmp(path + len - 3, "/..") == 0);
	if (strncmp(path, CGI_ROOT, strlen(CGI_ROOT)) != 0 || climbs) {
		fail("path not allowed");
		return 1;
	}

	// One trailing slash, however many arrived.
	while (len > 1 && path[len - 1] == '/') {
		path[--len] = '\0';
	}

	DIR *dir = opendir(path);
	if (!dir) {
		fail("cannot open");
		return 1;
	}

	printf("Content-Type: application/json; charset=utf-8\r\n");
	printf("Cache-Control: no-store\r\n\r\n");
	putchar('[');

	struct dirent *entry;
	bool first = true;

	while ((entry = readdir(dir)) != NULL) {
		const char *name = entry->d_name;

		// "." and ".." are never entries anyone wants, hidden or not.
		if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
			continue;
		}
		if (!hidden && name[0] == '.') {
			continue;
		}

		// One byte is kept for the slash a folder gets below; a path that does
		// not fit is left out rather than listed under a cut name.
		char full[MAX_PATH + 256];
		int full_len = snprintf(full, sizeof(full), "%s/%s", path, name);
		if (full_len < 0 || (size_t)full_len + 1 >= sizeof(full)) {
			continue;
		}

		struct stat info;
		if (lstat(full, &info) != 0) {
			continue; // vanished between readdir and here; say nothing about it
		}

		bool is_dir = S_ISDIR(info.st_mode);

		if (!first) {
			putchar(',');
		}
		first = false;

		printf("{\"path\":");
		if (is_dir) {
			full[full_len] = '/';
			full[full_len + 1] = '\0';
		}
		print_json_string(full);
		printf(",\"name\":");
		print_json_string(name);
		printf(",\"ctime\":\"%ld\"", (long)info.st_mtime);

		if (!is_dir) {
			printf(",\"size\":%lld", (long long)info.st_size);
		}
		putchar('}');
	}

	putchar(']');
	putchar('\n');

	closedir(dir);
	return 0;
}
