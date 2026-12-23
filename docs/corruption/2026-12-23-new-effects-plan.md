# Three effects: time echo, function audition, aim at RAM by behaviour (#94, #95, #96)

**Status (2026-12-23):** taken by Erik (with Claude). Ideas 6, 8 and 4 of
[horizons](./2026-10-31-horizons.md#ideas-from-a-walk-through-the-app-2026-12-11). Built in the
order below, one commit each.

## #94 Time echo

An area goes back to what it held a moment ago, again and again: sprites stutter back to where
they were, the picture remembers the last room, a position rubber-bands.

- **A new What, `echo`** (`"type": "echo", "frames_ago": 60`): every byte of the rule's place
  gets what it held `frames_ago` frames ago (1 to 600, 10 s). An area op: it takes the whole
  place, a rectangle or a shape, and Strength below 100% is the chance that a firing happens,
  as for the others. When says how often.
- **What is remembered** is the place as each frame starts, before any rule writes. That
  includes what earlier echoes left there, so an echo that keeps firing feeds on itself.
- **Which memories:** wram, sram, vram, oam, cgram and aram. Not the ROM, picture or sound:
  only corruption changes those, so an echo there would only undo other rules (Revert and
  *Back on after* do that).
- **Not enough remembered yet:** the first `frames_ago` frames of a run do nothing. An
  `at_load` echo could never do anything and is an error.
- **Rollbacks and tests ahead:** the memory of the past is part of the rule's runtime, which
  every snapshot and fork copies. It is kept as shared pages of 256 bytes, so a copy costs
  pointers and a frame costs only the pages that changed.
- **A disabled rule keeps remembering**, so switching it on works at once.

Not here: stamping an area from a *kept moment* into the running game (the sibling idea).

## #95 Function audition

Finding "gravity" on the Functions page takes a tick, a look, an untick and the next row. With
audition: **hold H and the selected function is off, let go and it's back**. Arrow down while
holding goes on to the next one.

- **The key is H**, in the function table. Space is taken: it ticks the box under the cursor,
  which is how the table is used without a mouse. A **Hold to Turn Off** button beside *Change
  It…* does the same with the mouse, and tells people the key.
- **It only puts back what it turned off.** A function that was off already stays off, and one
  the crash guard or a rule took over in the meantime is left alone (`Flip::ours_only`).
- **Never left off by accident:** letting go, leaving the page or the window, and closing it all
  put the function back.
- Nothing goes in the recipe. *Off* and *Keep in Recipe* are for that.

## #96 Aim at RAM by behaviour

A ROM rule can aim at opcodes or data. A RAM rule hits any byte alike: a pointer, a counter, a
sprite's position. The app can watch what the game does with each byte and let a rule choose.

- **The watch** (`corrupt/ram_behaviour.{h,cpp}`) compares work RAM once a frame with how the
  frame's corruption left it, so it sees the game's own changes and not a rule's. It keeps two
  windows of 5 s and judges over both: 5 to 10 s of play.
- **Kinds**, each byte exactly one, checked in this order:

  | kind | what the game does with it |
  |---|---|
  | `still` | hasn't changed it |
  | `flag` | switches it between two values |
  | `counter` | changes it at least 4 times, 9 in 10 by the same step |
  | `smooth` | changes it at least 4 times, 9 in 10 by at most 8 up or down |
  | `jumpy` | anything else |

- **A rule** says `"behaviour": ["smooth", "counter"]` beside `count`: it picks only among
  those bytes of its place. Work RAM and the byte ops only. Which bytes those are is worked out
  when it first fires and again every 5 s, since the next room has other bytes in play. Sticky
  picks stay.
- **In the rule editor:** a row of tick boxes for work RAM, each saying how many bytes are of
  that kind now. None ticked: any byte, as today.
- Nothing is saved in the library: it takes 5 s to learn.

### The bar, set before any numbers

The idea says "only the smooth ones" should survive far better than any byte. With the guard on,
the same moments and seeds, 3 random bytes in all of work RAM every 30 frames for 30 s, on Super
Mario World, Star Wing, Donkey Kong Country 2 and Chrono Trigger: *any byte* against each kind.

- **Control:** untouched, to see what moves and runs by itself.
- **It helps** if `smooth` has fewer rollbacks than *any byte* in clearly more pairs than it has
  more (sign test over the pairs, p < 0.05).
- **It must still do something:** the picture has to differ from the untouched run in at least as
  many runs as *any byte*'s. Picking dead bytes also survives.

It's built whichever way that goes, because Erik asked for the choice itself and a kind can be
worth aiming at for its look. The numbers decide what the app *says* about it: no claim of safety
in a tooltip or the guide that the runs don't show.

## Order

1. This plan, claimed on master.
2. #94, #95, #96: tests first, then engine, then app.
3. The measurements above, the docs (FEATURES, GUIDE, README, QA) and *How it went*.
