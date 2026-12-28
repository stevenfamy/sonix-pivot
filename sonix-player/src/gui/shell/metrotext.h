#ifndef GUI_METROTEXT_H
#define GUI_METROTEXT_H

#include <stdbool.h>
#include <stddef.h>

// Text for the Metro home screen. No LVGL here, so it can be tested on its own
// (tools/test-metrotext.sh). Every function writes a NUL-terminated string and
// cuts it at size - 1 bytes.

// The big words are lowercase, the subtitles uppercase.
void metro_lower(const char *in, char *out, size_t size);
void metro_upper(const char *in, char *out, size_t size);

// "All tracks", "Albums" -> "ALL TRACKS ALBUMS".
void metro_join_upper(const char *const *words, int count, char *out, size_t size);

// 45600 s, "Week" -> "12H 40M / WEEK"; under an hour, "40M / WEEK".
void metro_listening_text(double seconds, const char *week_word, char *out, size_t size);

// The stats subtitle: the week's time, or blank when the read found no
// library or came from a card that has since been swapped out.
void metro_stats_subtitle(bool available, bool current_session, double seconds, const char *week_word, char *out,
						  size_t size);

// Which of the `count` sections on show music opens on: `saved` when it is one
// of them, else the first; -1 when there are none.
int metro_pick_section(const char *saved, const char *const *ids, int count);

#endif
