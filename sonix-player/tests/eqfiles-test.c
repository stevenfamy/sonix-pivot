// The equalisers' presets and AutoEq's files: on the card before they take
// their name, the old one whole when a write fails, and a cached profile that
// holds nothing is downloaded again.
#include <assert.h>
#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>

// The files on the card, by inode.
static ino_t synced[64];
static int synced_count, renamed;
static int test_fsync(int fd) {
	struct stat st;
	assert(fstat(fd, &st) == 0 && synced_count < 64);
	synced[synced_count++] = st.st_ino;
	return fsync(fd);
}
static int test_rename(const char *from, const char *to) {
	struct stat st;
	assert(stat(from, &st) == 0);
	bool there = false;
	for (int i = 0; i < synced_count; i++) there = there || synced[i] == st.st_ino;
	assert(there); // never a name for what is not on the card
	renamed++;
	return rename(from, to);
}
#define fsync test_fsync
#define rename test_rename
#include "src/gui/audio/peqautoeq.c"
#include "src/system/audio/eq.c"

const char *config_get(const char *section, const char *key, const char *fallback) { return (void)section, (void)key, fallback; }
long config_get_int(const char *section, const char *key, long fallback) { return (void)section, (void)key, fallback; }
void config_set(const char *section, const char *key, const char *value) { (void)section, (void)key, (void)value; }
void config_set_int(const char *section, const char *key, long value) { (void)section, (void)key, (void)value; }
bool config_save(void) { return true; }
const char *tr(const char *key) { return key; }
void toast_success(const char *text) { (void)text; }
void toast_error(const char *text) { (void)text; }
lv_obj_t *peqpage_screen(void) { return NULL; }
void switch_screen_return_to(lv_obj_t *screen) { (void)screen; }

static const char *served; // what the site has
static int downloads;
const char *http_last_error(void) { return ""; }
char *http_url_encode(const char *in, char *out, size_t size) { return snprintf(out, size, "%s", in), out; }
bool http_get(const char *url, char **body, size_t *size, size_t max, int timeout) {
	(void)url, (void)max, (void)timeout;
	downloads++;
	*body = strdup(served);
	*size = strlen(served);
	return true;
}
bool http_stream_open(http_stream_t *stream, const char *url, int timeout) {
	(void)url, (void)timeout;
	memset(stream, 0, sizeof *stream);
	stream->content_length = (long)strlen(served);
	return true;
}
int http_stream_read(http_stream_t *stream, void *out, int size) {
	(void)size;
	if (!stream->content_length) return 0;
	int n = (int)strlen(served);
	memcpy(out, served, (size_t)n);
	stream->content_length = 0;
	return n;
}
void http_stream_close(http_stream_t *stream) { (void)stream; }

// No file may grow past `bytes`: a full card.
static void room(rlim_t bytes) {
	struct rlimit limit;
	assert(getrlimit(RLIMIT_FSIZE, &limit) == 0);
	limit.rlim_cur = bytes;
	assert(setrlimit(RLIMIT_FSIZE, &limit) == 0);
}

static void put(const char *path, const char *text) {
	FILE *f = fopen(path, "w");
	assert(f && fputs(text, f) >= 0 && fclose(f) == 0);
}

// One try at a profile, as the worker and then the interface do it.
static bool apply(const char *cache) {
	job_t job = {.action = JOB_DOWNLOAD_PROFILE, .preset = "Some Phones"};
	snprintf(job.selected.name, sizeof job.selected.name, "Some Phones");
	snprintf(job.selected.path, sizeof job.selected.path, "./a/Some Phones");
	snprintf(job.cache, sizeof job.cache, "%s", cache);
	assert(download_profile(&job));
	bool ok = save_and_apply(&job);
	free(job.profile_text);
	return ok;
}

int main(int argc, char **argv) {
	assert(argc == 2);
	signal(SIGXFSZ, SIG_IGN);
	eq_init();
	eq_presets_set_dir(argv[1]);
	peq_presets_set_dir(argv[1]);
	mseb_presets_set_dir(argv[1]);

	// A write that fails leaves the preset that was there.
	eq_set_band_tenths(3, 70);
	peq_set_preamp(-35);
	mseb_set_value(4, 12);
	assert(eq_preset_save("mine") && peq_preset_save("mine") && mseb_preset_save("mine"));
	assert(renamed == 3);
	eq_set_band_tenths(3, 10);
	peq_set_preamp(-10);
	mseb_set_value(4, 1);
	room(8);
	assert(!eq_preset_save("mine") && !peq_preset_save("mine") && !mseb_preset_save("mine"));
	room(RLIM_INFINITY);
	assert(eq_preset_load("mine") && eq_get_band_tenths(3) == 70);
	assert(peq_preset_load("mine", NULL) && peq_get_preamp() == -35);
	assert(mseb_preset_load("mine") && mseb_get_value(4) == 12);

	// A cached profile with nothing in it is gone after the try that found out.
	gui_config_t config = {.sd_root_path = argv[1]};
	cfg = &config;
	assert(ensure_dirs());
	char cache[768];
	path_join(cache, sizeof cache, profiles_dir, "0.txt");
	served = "Preamp: -6.2 dB\nFilter 1: ON LSC Fc 105 Hz Gain 6.5 dB Q 0.70\n";
	static const char *const BROKEN[] = {"", "Preamp: -6", "404: Not Found"};
	for (int i = 0; i < 3; i++) {
		put(cache, BROKEN[i]);
		downloads = 0;
		assert(!apply(cache) && downloads == 0);
		assert(apply(cache) && downloads == 1); // this one came from the site
		assert(apply(cache) && downloads == 1); // and stays
		assert(peq_get_preamp() == -62);
	}

	// The index: the old one stays when the new one does not fit.
	job_t job = {0};
	served = "- [Some Phones](./a/Some%20Phones) by A\n";
	assert(download_index(&job));
	served = "- [Other Phones](./a/Other%20Phones) by A\n";
	room(8);
	assert(!download_index(&job) && job.error[0]);
	room(RLIM_INFINITY);
	char *index = read_file(index_file, INDEX_MAX, NULL);
	assert(index && strstr(index, "Some Phones"));
	free(index);

	// Nothing temporary is left behind.
	char command[700];
	snprintf(command, sizeof command, "test -z \"$(find '%s' -name '*.tmp')\"", argv[1]);
	assert(system(command) == 0);
	puts("eqfiles: ok");
	return 0;
}
