// The biography of an artist: who is meant, what the answers are read as, and
// what is kept. Answers come from here, not from the network.
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <utime.h>

#include "src/system/library/artistbio.c"

static const char BUSY[] = "503";
static struct {
	const char *part, *answer; // the first whose part is in the address is told; NULL is no answer
} net[16];
static char asked[32][1024];
static int searches, waits, patience;
static bool card = true;

static bool wait_a_bit(void *user) { return (void)user, ++waits <= patience; }
bool usb_card_hold(void) { return card; }
void usb_card_release(void) {}
char *http_url_encode(const char *in, char *out, size_t size) { return snprintf(out, size, "%s", in), out; }

bool http_get_ex(const char *url, const char *headers, bool error_body, char **out, size_t *out_len, size_t limit,
				 int timeout, int *status) {
	(void)headers, (void)error_body, (void)limit, (void)timeout, (void)out_len;
	assert(searches < 32);
	snprintf(asked[searches++], sizeof asked[0], "%s", url);
	const char *answer = NULL;
	for (int i = 0; i < 16 && net[i].part; i++) {
		if (strstr(url, net[i].part)) {
			answer = net[i].answer;
			break;
		}
	}
	*status = answer == BUSY ? 503 : answer ? 200 : 0;
	if (!answer || answer == BUSY) return false;
	*out = strdup(answer);
	return true;
}

static char root[256];
static artistbio_t bio;

static void set(int i, const char *part, const char *answer) { net[i].part = part, net[i].answer = answer; }

static deezer_result_t look(const char *artist, const char *language, char *const *albums, int count) {
	searches = waits = 0, patience = 20;
	return artistbio_ask(root, artist, language, albums, count, &bio, wait_a_bit, NULL);
}

#define ARTIST(id, name) "{\"id\":\"" id "\",\"name\":\"" name "\",\"sort-name\":\"" name "\",\"score\":100}"
#define LIST(all) "{\"count\":2,\"artists\":[" all "]}"
#define PAGE(rest) "{\"batchcomplete\":true,\"query\":{\"pages\":[{\"pageid\":1," rest "}]}}"
#define WIKI(id) "{\"type\":\"wikidata\",\"url\":{\"resource\":\"https:\\/\\/www.wikidata.org\\/wiki\\/" id "\"}}"

int main(void) {
	snprintf(root, sizeof root, "%s/card", getenv("TEST_DIR"));
	mkdir(root, 0777);
	bool fresh;

	// Found, in the language of the interface.
	set(0, "artist?", LIST(ARTIST("aa-1", "Radiohead") "," ARTIST("bb-2", "Radiohead Tribute")));
	set(1, "artist/aa-1", "{\"type\":\"Group\",\"area\":{\"name\":\"United Kingdom\"},\"begin-area\":{\"name\":\"Abingdon\"},"
		"\"life-span\":{\"begin\":\"1991-05\",\"end\":null},\"relations\":[{\"type\":\"discogs\",\"url\":{\"resource\":\"x/1\"}}," WIKI("Q44190") "]}");
	set(2, "wikidata.org", "{\"entities\":{\"Q44190\":{\"sitelinks\":{\"dewiki\":{\"title\":\"Radiohead \\/ Band\"},\"enwiki\":{\"title\":\"Radiohead\"}}}}}");
	set(3, "de.wikipedia", PAGE("\"title\":\"Radiohead\",\"extract\":\"<b>Radiohead<\\/b> ist  eine\\t Band &amp; <3.\\n\\n\\nSie\\u0007 macht \\u00dcber-Musik\",\"description\":\"britische\\nBand\""));
	set(4, "en.wikipedia", PAGE("\"title\":\"Radiohead\",\"extract\":\"A band.\""));
	assert(look("The Radiohead", "de", NULL, 0) == DEEZER_OK && searches == 4);
	assert(!strcmp(bio.text, "Radiohead ist eine Band & <3.\nSie macht Über-Musik"));
	assert(!strcmp(bio.summary, "britische Band") && !strcmp(bio.site, "de") && !strcmp(bio.title, "Radiohead"));
	assert(!strcmp(bio.place, "Abingdon, United Kingdom") && !strcmp(bio.from, "1991") && !bio.to[0] && !bio.person);
	// Nothing but the name goes out, and what the services call the artist.
	assert(strstr(asked[0], "alias:\"The Radiohead\"") && strstr(asked[2], "ids=Q44190") && strstr(asked[2], "=dewiki%7Cenwiki"));
	assert(strstr(asked[3], "titles=Radiohead / Band"));

	// And kept: the same again from the card, for that language alone.
	artistbio_t again;
	assert(artistbio_kept(root, "radiohead", "de", &again, &fresh) && fresh && !strcmp(again.text, bio.text));
	assert(!strcmp(again.summary, bio.summary) && !strcmp(again.title, bio.title) && !strcmp(again.site, "de") && !strcmp(again.place, bio.place) && !strcmp(again.from, "1991") && !again.to[0] && !again.person);
	assert(!artistbio_kept(root, "radiohead", "en", &again, &fresh) && !fresh && !again.text[0]);
	char path[400];
	kept_path(root, "Radiohead", path, sizeof path);
	struct utimbuf old = {time(NULL) - 200L * 24 * 3600, time(NULL) - 200L * 24 * 3600};
	utime(path, &old);
	assert(artistbio_kept(root, "radiohead", "de", &again, &fresh) && !fresh && again.text[0]); // shown until there is a newer one
	old.modtime = time(NULL) + 400L * 24 * 3600; // the clock was ahead
	utime(path, &old);
	assert(artistbio_kept(root, "radiohead", "de", &again, &fresh) && !fresh);

	// No article in the language: the English one. None at all: what MusicBrainz has.
	assert(look("Radiohead", "ja", NULL, 0) == DEEZER_OK && !strcmp(bio.site, "en") && !strcmp(bio.text, "A band."));
	set(2, "wikidata.org", "{\"entities\":{\"Q44190\":{\"sitelinks\":{}}}}");
	assert(look("Radiohead", "ja", NULL, 0) == DEEZER_OK && !bio.text[0] && bio.place[0] && searches == 3);
	old.modtime = time(NULL) - 40L * 24 * 3600;
	utime(path, &old);
	assert(artistbio_kept(root, "radiohead", "ja", &again, &fresh) && !fresh); // asked again after a month
	set(1, "artist/aa-1", "{\"type\":\"Person\",\"area\":null,\"begin-area\":{\"name\":\"Oslo\"},\"life-span\":{\"begin\":\"19??\",\"end\":\"2001-02-03\"},\"relations\":[]}");
	assert(look("Radiohead", "ja", NULL, 0) == DEEZER_OK && searches == 2 && bio.person);
	assert(!strcmp(bio.place, "Oslo") && !bio.from[0] && !strcmp(bio.to, "2001"));
	// A page that lists everything of that name is no article.
	set(1, "artist/aa-1", "{\"relations\":[" WIKI("Q5") "]}");
	set(2, "wikidata.org", "{\"entities\":{\"Q5\":{\"sitelinks\":{\"enwiki\":{\"title\":\"R\"}}}}}");
	set(4, "en.wikipedia", PAGE("\"title\":\"R\",\"extract\":\"R may be:\",\"pageprops\":{\"disambiguation\":\"\"}"));
	assert(look("Radiohead", "en", NULL, 0) == DEEZER_OK && searches == 4 && !bio.text[0] && !bio.title[0]);
	// Nothing but a number goes to Wikidata.
	set(1, "artist/aa-1", "{\"relations\":[" WIKI("Q5&x=1") "]}");
	assert(look("Radiohead", "en", NULL, 0) == DEEZER_OK && searches == 2);

	// Somebody else, or nobody.
	assert(look("Blur", "en", NULL, 0) == DEEZER_NOT_FOUND && searches == 1);
	assert(artistbio_kept(root, "Blur", "en", &again, &fresh) && fresh && !again.text[0]);

	// One called that, and another it is another name of: the first. Nobody called that: whoever goes by it.
#define ALIAS(id, name, alias) "{\"id\":\"" id "\",\"name\":\"" name "\",\"aliases\":[{\"name\":\"" alias "\"}]}"
	set(0, "artist?", LIST(ALIAS("bb-2", "On a Friday", "Radiohead") "," ARTIST("aa-1", "Radiohead")));
	set(1, "artist/aa-1", "{\"type\":\"Person\",\"area\":{\"name\":\"Japan\"},\"begin-area\":{\"name\":\"Manhattan\"},\"relations\":[]}");
	assert(look("Radiohead", "en", NULL, 0) == DEEZER_OK && searches == 2 && !strcmp(bio.place, "Manhattan"));
	set(0, "artist?", LIST(ALIAS("aa-1", "Hikaru", "Utada") "," ARTIST("bb-2", "Utada Band")));
	assert(look("Utada", "en", NULL, 0) == DEEZER_OK && searches == 2);
	set(0, "artist?", LIST(ALIAS("aa-1", "Hikaru", "Utada") "," ALIAS("bb-2", "Kaoru", "Utada")));
	assert(look("Utada", "en", NULL, 0) == DEEZER_NOT_FOUND);

	// Two of one name: the one whose albums are on the card, or neither.
	set(0, "artist?", LIST(ARTIST("aa-1", "Nirvana") "," ARTIST("bb-2", "Nirvana") "," ARTIST("cc-3", "Nirvana 2002")));
	set(1, "artist=aa-1", "{\"release-groups\":[{\"title\":\"Nevermind\"},{\"title\":\"In Utero\"},{\"title\":\"Greatest Hits\"}]}");
	set(2, "artist=bb-2", "{\"release-groups\":[{\"title\":\"Local Anaesthetic\"},{\"title\":\"Greatest Hits\"}]}");
	set(3, "artist/bb-2", "{\"area\":{\"name\":\"United Kingdom\"},\"relations\":[]}");
	set(4, "artist/aa-1", "{\"area\":{\"name\":\"United States\"},\"relations\":[]}");
	char *const both[] = {"Greatest Hits"}, *const one[] = {"Greatest hits", "NEVERMIND (Deluxe Edition)"}, *const other[] = {"Local Anaesthetic"}, *const none[] = {"Demo"};
	assert(look("Nirvana", "en", NULL, 0) == DEEZER_NOT_FOUND && searches == 1);
	assert(look("Nirvana", "en", none, 1) == DEEZER_NOT_FOUND && searches == 3);
	assert(look("Nirvana", "en", both, 1) == DEEZER_NOT_FOUND);
	assert(look("Nirvana", "en", one, 2) == DEEZER_OK && !strcmp(bio.place, "United States"));
	assert(look("Nirvana", "en", other, 1) == DEEZER_OK && !strcmp(bio.place, "United Kingdom"));
	for (int i = 0; i < searches; i++) assert(!strcasestr(asked[i], "anaesthetic")); // the albums stay here
	set(2, "artist=bb-2", NULL);
	assert(look("Nirvana", "en", one, 2) == DEEZER_NETWORK && !bio.place[0]);
	assert(artistbio_kept(root, "Nirvana", "en", &again, &fresh) && !strcmp(again.place, "United Kingdom")); // what there was stays

	// No answer, a hotspot's page, something else's JSON: nothing is kept.
	set(0, "artist?", BUSY);
	assert(look("Queen", "en", NULL, 0) == DEEZER_NETWORK && searches == 10 && waits == 9);
	set(0, "artist?", "<html>Sign in</html>");
	assert(look("Queen", "en", NULL, 0) == DEEZER_NETWORK);
	set(0, "artist?", "{\"error\":\"x\"}");
	assert(look("Queen", "en", NULL, 0) == DEEZER_NETWORK);
	assert(!artistbio_kept(root, "Queen", "en", &again, &fresh));

	// The card gone meanwhile: shown, not kept.
	set(0, "artist?", LIST(ARTIST("aa-1", "Queen")));
	card = false;
	assert(look("Queen", "en", NULL, 0) == DEEZER_OK && !artistbio_kept(root, "Queen", "en", &again, &fresh));

	// Cut short, a text ends in a whole letter.
	char cut[] = "ab\xE5\xAE", whole[] = "ab\xE5\xAE\x87", tag[] = "a < b > c <i>d</i> &lt;e&gt; <";
	clean(cut, true), clean(whole, true), clean(tag, true);
	assert(!strcmp(cut, "ab") && !strcmp(whole, "ab\xE5\xAE\x87") && !strcmp(tag, "a < b > c d <e> <"));
	// A line break inside a sentence is none of a paragraph.
	char lines[] = "They are\nan English\nBand (\"pop\").\nSecond!\n\u201cQuoted.\u201d\n\u6b4c\u624b\u3002\n\u5973\u6027";
	clean(lines, true);
	assert(!strcmp(lines, "They are an English Band (\"pop\").\nSecond!\n\u201cQuoted.\u201d\n\u6b4c\u624b\u3002\n\u5973\u6027"));
	// The three dots of a text cut short stay together.
	char dots[] = "In the US, 5 Seconds...", name[] = "Wait...";
	clean(dots, true), clean(name, false);
	assert(!strcmp(dots, "In the US, 5 Seconds\u2026") && !strcmp(name, "Wait..."));
	// What was kept before namesakes were told apart properly is asked again.
	kept_path(root, "Linkin Park", path, sizeof path);
	FILE *before = fopen(path, "wb");
	fputs("sonix-bio 1\nen\n\n\n\n\n\n\n0\n", before), fclose(before);
	assert(!artistbio_kept(root, "Linkin Park", "en", &again, &fresh) && !fresh);
	assert(!strcmp(artistbio_language("Čeština"), "cs") && !strcmp(artistbio_language("Klingon"), "en"));

	// Who is told where this player comes from, and who is not.
	static const char *const told[] = {"musicbrainz.org", "www.wikidata.org", "de.wikipedia.org", "JA.Wikipedia.org"};
	static const char *const not_told[] = {"api.deezer.com", "notwikipedia.org", "wikipedia.org.example.com", "org", ""};
	for (int i = 0; i < 4; i++) assert(strstr(http_user_agent_contact(told[i]), "github.com/"));
	for (int i = 0; i < 5; i++) assert(!http_user_agent_contact(not_told[i])[0]);
	puts("artistbio ok");
	return 0;
}
