# Metro quick panel and page motion — design (short)

Branch: `metro-home`. Follows `2026-12-28-metro-now-playing-design.md`.

## Why

Steven filmed funeOS and asked for its quick panel (the pull from the status
bar) and its page transitions. Approved from a clickable mock-up.

## Goals (Metro theme only)

**Quick panel**
- It fades in over the dimmed page instead of sliding down as a sheet.
- The buttons chosen in Settings > Control centre are flat grey square tiles,
  four to a row. White is on, grey is off. A tap switches, a hold opens the page.
- Gain shows its value; a sleep timer shows OFF or its length.
- Brightness is − / value / + instead of a slider.
- Artist and title, then previous, a large play ring and next at the bottom.
- All sixteen buttons fit at once, on 800 px and on 720 px. No stretching.
- A swipe up or a tap on an empty spot closes it. The status bar stays on top.

**Page changes**
- Ordinary pages and Now Playing turn like a page hinged on the left edge: the
  old one away in 150 ms, the new one in over 250 ms.
- Home to music: the other words fade, "music" grows into a big heading cut off
  by the status bar, the section names slide in, the list fades in. Going back
  plays it the other way round.
- Any other Home word grows and fades, then its page fades in.

## Non-goals

- A Playing/Pins page to the left of Home (Steven: not needed).
- Swipes. Swipe back, and Now Playing pulled in or out, keep following the finger.
- Steps inside one page: browser folders, sections of the music page, a re-sort.

## Anti-goals

- Any change to Dark, Light or SimpleDark.
- Work for the processor when nothing is moving.
- A page change that waits: the new page is loaded at once and takes touches at
  once; only its picture arrives over time.

## Approaches

LVGL has no perspective, and blending a whole live page every frame is too much
for the R1.

- **Pictures (picked).** Copy what is on the glass, take one picture of the new
  page while the screen is empty, and draw every frame from those with small
  loops of our own (`flipmap.c`, tested on its own; `pageflip.c` runs them).
- Live LVGL objects with transforms. Rejected: no perspective, and slow.

An object laid over the page, as its last child, draws the frames, so LVGL
skips everything it covers. They go straight into the display page that is out
of sight, with no picture of the frame in between, and the next one starts as
soon as the display has taken the last. No memory for the pictures (768 KB each,
one for a page change, two for the panel, given back afterwards) means no
motion, never a missing page.

## Calls made while building

- The music page has no back arrow: the big heading is the way back, as on the
  Zune, and swiping back still works. Its search, play, sort and layout buttons
  sit two by two at the right of the heading.
- The quick panel's fade follows the finger while it is being pulled.
