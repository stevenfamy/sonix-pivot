# Metro stats

Picked by Steven on 2026-12-29 from three drawings: "A. Swipe the period".

## Why

Stats is the last page of the listening side with the old look: cards, blue
buttons, bold headings. It should feel like the music page. What it counts, and
the database behind it, stay as they are.

## The page

- The big "stats" is the heading and the way back; under it the words week,
  month, year, all. The same parts as the music page (`pivothead.c`), so the
  word on Home grows into the heading as "music" does.
- One page per period, scrolling down: the listening time in large light type,
  "38 plays · 28 Dec – 3 Jan", the chart, then artists, albums and tracks, three
  each. Tapping a section's title line opens its top 50.
- Week and month: square bars, a thin line for a day without music.
- Year: the whole year at once in two halves of 27 weeks. No scrolling sideways
  inside the page any more, as that is now the way to the next period.
- Rows as in the music lists: 72px cover, light 32px name, one quiet line with
  the plays first. The top 50 has the rank at the right.

## Going sideways

- A word tapped, or a swipe on the page: left for the next period, right for the
  one before. The page follows the finger and the new one slides in.
- At the ends the usual swipes are still there: right on "week" goes back, left
  on "all" opens the player.

## Not in it

- Any change to what is counted, stored or ranked.
- The legend under the year and the cards.

## Approaches

- **Periods as the words (picked).** One page answers "how was my week".
- Sections as the words, period in a small row. More room for the lists, but
  never the whole on one page.
- Tiles. Striking, shows least.
