# Find a value (roadmap #89)

**Status (2026-12-19):** planned and built the same day, at Mikael's request. From the ideas
list in [horizons](./2026-10-31-horizons.md), idea 3 of the walk through the app. Work RAM
only, as he asked.

## What it is

A game keeps its numbers somewhere in work RAM: lives, energy, money, a position, a timer.
Rules can already aim at any place, but nothing says *which* of 131,072 bytes is the lives.
This finds it the classic way.

1. **Start**: the app remembers every byte of work RAM.
2. Play until the number you're after has changed (or make sure it hasn't).
3. Say what it did since the last answer: **Stayed the Same**, **Changed**, **Went Up**,
   **Went Down**, or type what it shows now and press **Is This Number**.
4. Every place that doesn't fit is thrown out. Repeat from 2 until a handful are left.
5. Check a place with **Set Now** (lives jump to 9: that's it), then **Name It**: it is
   kept as a named area of the game, and every recipe's rules can aim at "Lives".

It lives on its own page of the Workshop, **Find**.

## Choices

**Its own page, not a part of the Memory page.** The Memory page is already the fullest
page (UX.md has "a calmer Memory page" as an open idea), and a search is a task with its
own steps, done while playing, not while looking at the picture of memory. The two are
linked: **Show in Memory** opens the Memory page with the place selected, where a rule can
be put on it or it can be painted.

**The search lives in the engine layer** (`corrupt/value_search.{h,cpp}`), a plain class
over a span of bytes. It knows nothing of the SNES or of work RAM, so it is tested with a
byte array, and another memory could be searched later without touching it.

**One or two bytes.** Lives and energy are one byte; money, scores and positions are often
two (low byte first, as the SNES stores them), at any address, even or odd. The size is
chosen before Start. Three and four bytes and decimal-coded scores are left out: rare, and
each would need its own explaining.

**Five answers.** Stayed, Changed, Up, Down and *Is N*. "Went up by exactly N" is left out:
when you know the amount you nearly always know the number, and *Is N* says more.
*Is N* also works as the very first answer, without a Start (the search starts there).

**Undo Last Answer.** A wrong answer throws the right place out and there is no way to
notice except that nothing is left. Every answer keeps the list from before it; Undo puts it
back. When an answer leaves nothing, the page says so and offers Undo.

**The places left are listed live.** Up to 200, each with what it held at the last answer
and what it holds now, updated twice a second. Often the right one is plain to see before
the list is down to one: it is the only one that reads 3.

**Set Now writes once and is not kept.** It is a check, not a corruption: no rule, no paint
in the recipe. (It does go to the moment recorder like every write, so a kept moment still
plays back exactly.) Holding a value is a rule's job (*Freeze*), made from the Memory page
or the rule editor once the place has a name.

**Name It keeps the place for the game, not for the recipe.** Where the lives are is a fact
about the game, true for every recipe and for everyone in the library. So it goes straight
to the game's named areas (`regions.json`, what *Keep for This Game* writes), one or two
bytes long.

**Nothing in the core.** The page reads work RAM between frames through the session, under
its lock, as the Memory page does.

## Tests

- Unit (`tests/corrupt/value_search_test.cpp`): each answer keeps the right places, one
  and two bytes, a two-byte value on an odd address, *Is N* as a first answer, Undo, an
  answer that leaves nothing, a memory that changed size.
- Real core (`guard_integration_test.cpp`): a test ROM counts frames in `$7E:0011`; Went Up
  and Stayed answers find it among 131,072 bytes; Set Now changes what the game counts from.
- Qt (`tests/qt/find_page_test.cpp`): the buttons give the answers, the list shows what is
  left with live values, Name It keeps a region, Show in Memory asks for the place, every
  control has a tooltip.
- Real games (`corrupt-smoke --find`): how many answers a search takes. The pseudo-player
  plays, work RAM is looked at every two seconds, and for many target bytes the search is
  played out with truthful answers for that byte. Reported: how many answers until 10 or
  fewer places are left, and how many are left in the end, per kind of target.

## How it went

Built as planned. 10 unit cases, 1 real-core case, 10 Qt cases; the full suites pass, also
under AddressSanitizer; the UI tour's audit is empty (picture `17e`).

**Real games** (`corrupt-smoke <rom> <recipe> 7200 600 --find 120 200`, lead 5000: two
minutes of pseudo-play, work RAM looked at every two seconds, 60 answers at most). Targets
are bytes picked at random, sorted by how many times they changed between looks. No search
ever lost its own target (about 2,900 searches played out per way of answering).

Searches that got down to 10 places or fewer, answering Up, Down or Stayed at every look:

| Target changed | Goof Troop | Pocky & Rocky | FE4 | Zelda | FF6 |
|---|---|---|---|---|---|
| in most looks (busy) | 121 of 121 | 115 of 115 | 77 of 77 | 31 of 31 | 12 of 12 |
| 4 times or more | 200 of 200 | 66 of 200 | 55 of 200 | 60 of 200 | 21 of 200 |
| 2 or 3 times | 23 of 23 | 49 of 200 | 61 of 200 | 30 of 200 | 0 of 200 |
| once | 9 of 9 | 2 of 200 | 1 of 200 | 6 of 200 | 2 of 200 |

What the numbers say:

- **A number that changes often is found fast**: busy bytes were down to 10 places in a
  median of 3 to 9 answers on every game.
- **Stayed the Same does much of the work.** Answering only when the target changed (never
  Stayed) left far more: on Goof Troop's 2-3-times bytes, a median of 52 places instead
  of 1; on Pocky & Rocky's, 238 instead of 44. The guide says to press it often.
- **Direction helps.** Changed/Stayed instead of Up/Down/Stayed reached 10 places less
  often in every row that wasn't already at all or nothing (Pocky 4+: 47 against 66).
- **A random byte that changes rarely is usually not found**, and that is a limit of this
  measurement more than of the page. On Pocky & Rocky, FE4, Zelda and FF6, thousands of
  bytes change together at the same few moments (a new screen: FF6 has 33,151 bytes that
  changed 2 or 3 times), and a byte among them can't be told from its neighbours by what
  it did. A person's lives change at moments of their own (a hit), not with a screen
  load, so this says little about them. **How a real search for lives goes on these games
  is not measured**: it needs a person (QA 72). Goof Troop, where few bytes change, shows
  the good case: every target found, most down to one place.
- *Is This Number* and two-byte searches were not part of the measurement.

Left out, as planned: three and four bytes, decimal-coded scores, "went up by exactly N",
other memories than work RAM.

## Next: memory triggers (2026-12-20)

A found place can become a **trigger**, a named condition on it ("Airborne: bit 0 is 1"),
which strength maps take as an input and, later, rules as a When. Planned in
[memory triggers](./2026-12-20-memory-triggers-plan.md); this page would get *Make a
Trigger* beside Name It (M3).

