#ifndef WEBMOVE_H
#define WEBMOVE_H

// Renaming and moving on the Wi-Fi transfer's page. The program behind the page
// (webcgi.h) is a process of its own and has nothing but the files; everything
// that is kept of a song by its path is here, in the player. So it asks the
// player, which moves it as its own files page does (pathmove.h).

// From here on it is answered. Any thread; more than once does nothing.
void webmove_start(void);

#endif /* WEBMOVE_H */
