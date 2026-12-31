#ifndef WEBCGI_H
#define WEBCGI_H

#include <stdbool.h>

// The player, wearing a second hat: the programs behind the transfer page.
//
// It lists folders, and it stands in front of the firmware's own six programs,
// which cannot ask who is calling: under their names it looks at the browser's
// cookie first and only then becomes the program. The cookie is got for the code
// on the player's page:
//
//     POST sonix-code   code=123456
//         -> 200 and the cookie, 403 wrong, 423 no more tries
//
// Without the cookie every other name answers 401, or 423.
//
// Why it lists folders itself. The firmware's own list.cgi refuses to show anything
// whose name starts with a dot. It is not configurable and it is not a mistake
// on their side, it is simply what the code does -- from the MIPS disassembly
// of the readdir loop, at 0x400f34:
//
//     lw    v0,48(s8)      ; entry->d_name
//     lbu   v1,0(v0)       ; d_name[0]
//     lbu   v0,0(v0)       ; '.'  (the literal at 0x409738)
//     beq   v1,v0,401194   ; equal -> straight on to the next readdir
//
// So "show hidden files" cannot be done in the page: the entries never leave
// the device. The listing has to come from something else, and the only C
// program on the device this project controls is the player itself.
//
// So the player symlinks itself into thttpd's document root as "sonix-list" and
// answers its URLs, busybox-style: main() checks whether it was run as a
// CGI before it does anything else, and if it was, answers and exits without
// ever opening a display.
//
//     GET sonix-list?path=<dir>[&hidden=1]
//         -> [{"path","name","ctime"[,"size"]}, ...]
//
// which is the shape the firmware's list.cgi returns, so the page can fall
// back to the stock one if this is somehow not there.
//
// And it renames and moves, through the player that is running, so that what is
// kept of a song goes along (webmove.h). The firmware's `move` only has an `mv`
// done, and is still there for HiBy's app:
//
//     POST sonix-move   oldPath=<path>&newPath=<path>
//         -> 200, or 409 with nothing changed

// Where the firmware's programs find the card, and so the page.
#define WEBCGI_CARD "/data/mnt/sd_0"
#define WEBCGI_PATH_MAX 1024

// Where the player answers sonix-move: "<old>\0<new>\0", and "y" or "n" back.
#ifndef WEBMOVE_SOCKET
#define WEBMOVE_SOCKET "/tmp/sonix-transfer.move"
#endif

// True when this process was started by a web server rather than by the user.
// Call it first thing in main(); everything else in the player assumes it is
// the player.
bool webcgi_should_run(int argc, char **argv);

// Answers the request on stdout and returns the process exit code. Only
// meaningful when webcgi_should_run() said yes.
int webcgi_main(char **argv);

// A transfer begins: a new code and a new cookie, or, when none is asked for, a
// note that everyone may in. Until this is called, and after the end, nobody may.
bool webcgi_session_begin(bool ask);
void webcgi_session_end(void);

// The six digits to show, into out[7]. False when no code is asked for. `locked`
// after ten wrong ones in a row: then it is worth nothing until the next begin.
bool webcgi_session_code(char *out, bool *locked);

#endif /* WEBCGI_H */
