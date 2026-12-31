// Built twice into one program, as two files that hold the screen.
#include <assert.h>
#include <stdio.h>

#include "src/system/device/power.h"

#ifdef OTHER_FILE
void other_hold(bool hold) { power_hold_screen_on(hold); }
#else
void other_hold(bool hold);

static int holds;
void power_screen_hold_count(bool hold) { holds += hold ? 1 : -1; }

int main(void) {
	power_hold_screen_on(false); // never taken, nothing to give back
	assert(holds == 0);
	other_hold(true); // a scan
	other_hold(true); // which asks again
	assert(holds == 1);
	power_hold_screen_on(true); // the power menu over it
	assert(holds == 2);
	power_hold_screen_on(false);
	power_hold_screen_on(false);
	assert(holds == 1); // the scan still has its own
	other_hold(false);
	assert(holds == 0);
	puts("screen hold: ok");
	return 0;
}
#endif
