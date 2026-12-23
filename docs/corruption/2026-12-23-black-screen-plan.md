# Black screens: look at the picture, not only at the screen switch

**Status (2026-12-23):** built by Erik (with Claude). See *How it went*.

## What went wrong

Found while measuring #96 (`2026-12-23-new-effects-plan.md`): Star Wing and Chrono Trigger had
the same rollbacks at the same frames in nearly every corrupted run, whatever was corrupted, all
of them *black screen for 8.0 s despite button presses*. Nothing had crashed.

The guard samples the game between frames, just after the last visible line, and called the screen
black when `$2100` said *off* or *brightness 0* at that point. Star Wing and Chrono Trigger switch
the screen off below their picture in nearly every frame (all 1,800 of 1,800 in the runs below).
So 8 seconds of corrupted play with three button presses was "a crash" there.

The same rule hid real trouble: a frozen picture is only looked for while the screen isn't
black, so in those games a freeze was reported as a black screen, 3 seconds later than elsewhere.

## The design

- **Black means both**: the screen is off (or at brightness 0) as the frame ends *and* every pixel
  drawn in that frame is black. `FrameSignals::picture_black` is found in the loop that already
  hashes the picture, so it costs no extra pass and no change to the core.
- **It only takes alarms away from the black check**: what it still reports, it reported before.
- **A frame that wasn't drawn** (fast-forward) says nothing about the picture: the last drawn frame
  stands. Before any drawn frame there is no verdict.
- **Not black means the frozen check applies**, with its own 5 seconds, as in any other game.
- **Not done: learning per game** that it ends its frames with the screen off, as the
  frame-interrupt check does. The picture answers the question directly.
- **Text drawn into the picture** (*Inscreen* messages, the frame rate) makes a black picture not
  black. A dead game with still text on it is then caught as frozen.

## How it went

`corrupt-smoke <rom> <any recipe> 1800 0 --ram-kinds 4 3` with `CORRUPT_ARMS=any,none` and
`CORRUPT_CLIP_LEAD=3000`: three moments a game, 30 seconds each with a pseudo-player. *False
alarms* is what the detector says of the three untouched runs; *rollbacks* is over 12 runs with
3 random work RAM bytes every half second.

| Game | False alarms before | after | Rollbacks before | after |
|---|---|---|---|---|
| Star Wing | 9 black | 0 | 25 | 3 |
| Chrono Trigger | 9 black | 1 frozen | 24 | 4 |
| Lufia | 2 frozen | 2 frozen | 4 | 4 |
| Super Mario World | 0 | 0 | 2 | 2 |
| Donkey Kong Country 2 | 0 | 0 | 0 | 0 |
| F-Zero | 0 | 0 | 0 | 0 |

- A black screen is still caught: one of Star Wing's three rollbacks after the fix is one, and a
  test ROM that ends its frames with the screen off is caught when its picture goes black.
- **Left: the frozen check's own false alarms.** A still screen that ignores the buttons for 5
  seconds is "frozen" (Lufia, and now Chrono Trigger, where the black check used to hide it; all 4
  of Chrono's rollbacks are at that one place). Not new and not part of this; fixed the same day in
  `2026-12-23-still-screens-plan.md`.
