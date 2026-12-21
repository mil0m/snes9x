# Test before applying without freezing the game, and a per-rule choice

**Status (2026-12-21):** planned by Erik (with Claude); not started. It changes Mikael's
#52 (*test before applying*, `2026-11-01-safety-plan.md`), so agree on it with him before
building.

## The problem

*Test ROM changes before they reach the game* (#52, on by default) plays each live ROM
change up to 3 s ahead, unseen, and only lets it land if the game survives. It does all of
that **inside one frame**: the picture freezes and the sound runs dry until the test is
done. Erik noticed it as stuttering, picture and sound, every time the ROM changed.

Measured with `corrupt-smoke … --ahead 2` (two seeds, 30 s each):

| Game | Recipe | Firings tested | Freeze per firing |
|---|---|---|---|
| Super Mario World | Erik's *SMW:Tests* (opcode swaps every 2 s) | 26 | 170 ms (about 10 frames) |
| Star Wing | the example *Live ROM drip* | 2 | 215 ms (about 13 frames) |

The safety plan measured 126-214 ms per firing on Goof Troop, Pocky & Rocky and FE4.

## What a spread test would cost

`corrupt-smoke … --swap-cost` (new with this plan): how fast a game runs unseen, and what
one swap between the real game and a test costs (save the real state, load the test's, and
back again).

| Game | Unseen frames a second | ms a frame | One swap out and back |
|---|---|---|---|
| Super Mario World | 1,487 | 0.67 | 0.29 ms |
| Chrono Trigger | 1,466 | 0.68 | 0.29 ms |
| Donkey Kong Country 2 | 1,343 | 0.74 | 0.29 ms |
| Star Wing (attract) | 852 | 1.17 | 0.29 ms |
| Star Wing (play) | 940 | 1.06 | 0.30 ms |

A real frame lasts 16.7 ms, and emulating and drawing it takes about 1-2 ms. **With 4 ms of
testing a frame** a test plays about 5 frames ahead per real frame on Mario and 3 on Star
Wing, after the swap. A test usually ends after 61 frames (every changed byte used and 60
frames held up; the safety plan's *settle*) and at most after 180:

| | 61 frames | 180 frames |
|---|---|---|
| Super Mario World (5 a frame) | 12 real frames, 0.2 s | 36 real frames, 0.6 s |
| Star Wing (3 a frame) | 20 real frames, 0.35 s | 60 real frames, 1 s |

Re-rolls add one more test each (up to 3 picks, plus a control run after an unclear crash).
On top: copying the code map's flags in and out (the ROM's size: 0.5 MB for Mario, 4-6 MB for
FF6; well under a millisecond) and the changed ROM bytes of each side (a few hundred).

## The design

### A test is a job that runs a few frames at a time

Today `TestAhead::before_frame` previews the next frame's ROM writes and plays every run to
the end before returning. It becomes a **job**: started from the moment the change fires,
then stepped between real frames.

- **Starting** keeps what the test needs: the core's state, the engine's snapshot (with its
  pressed hotkeys and pending flips), the planned writes, and the code map flags of the
  written bytes.
- **Each step** (last thing between frames, where `testAhead()` runs now): swap the test in
  (load its state, its engine snapshot, its ROM bytes), play up to `frames_per_step`
  unseen frames, swap the real game back. The run's verdict rules are today's: a landing
  blamed on a written byte, a definite crash, or every byte used and held up for 60 frames.
- **The step size is counted in frames**, not milliseconds, so the engine and the headless
  tools stay deterministic. The app picks it from a time budget: 4 ms divided by the game's
  unseen speed, measured once when the run starts (`run_unseen_frame` timings), clamped to
  1-10.
- **The ROM has two timelines while a test runs.** The real one goes on changing (other
  rules, the guard's fixes) while the test has its own changes. The `RomKeeper` gets a *side
  timeline*: the test's changed bytes against the clean ROM, swapped in for a step and out
  again, without touching the real journal. Rollbacks of the real game never see the test's
  bytes.
- **The code map flags** are swapped the same way: the tracer learns nothing from frames
  that didn't really happen (today's `flags_before` copy, per step).
- **Sound and picture:** test frames stay undrawn and unheard as today (`begin_unseen`).
  To check while building: that their sound samples don't reach the output between steps.

### When does a tested change land?

This is the one real choice, and it is Erik's.

- **A. Held until tested (my leaning).** The firing is held back from the real game (a veto,
  as a skipped pick is today) and lands when its test passes, 0.2-1 s later, as tested. It
  keeps #52's promise: a change that crashes in the test never reaches the game. The cost is
  the delay: a rule tied to a key, a strength map or *Only while* acts a little late. That
  is what the per-rule choice below is for: such a rule says *never test*.
- **B. Lands at once, tested behind it.** The change lands as it fires and the test plays
  ahead of the real game; if the test crashes, the change is taken back (or re-rolled, as
  `rom_policy` says) before the real game gets there. No delay, and simpler (taking back a
  byte later is what blame and the instant revert already do). But the real game runs the
  change for the 0.2-1 s the test takes, and a crash in that window, or damage done to the
  game's memory by running the byte, isn't prevented; the guard and the instant revert catch
  what they can.

With A the engine needs two things it doesn't have: a held firing that is part of the
engine's snapshot (so rollbacks and runs ahead carry it), and a late landing that writes and
logs the pick at the frame it lands. Kept moments need nothing: they record the writes as
they happen, so a late landing plays back exactly.

### Firings that come while a test runs

A rule firing every 20 frames is faster than a test. Firings that come while a test runs
wait in a queue and are **tested together** as one batch when it ends, from that moment
(the watched bytes are all of theirs). A batch that crashes is handled as today's run with
several rules: a landing names the bytes' rules, otherwise every rule that wrote is re-rolled.
So a fast rule is tested in batches instead of firing by firing, and nothing piles up.

### Things that cancel a test

A guard rollback, a restart (Corrupt, re-roll, a recipe loaded), going back to normal and a
loaded state drop the running test and the queue. The engine replays those frames and
fires again, so nothing is lost; with A, held firings that belonged to the abandoned
timeline never land.

### What stays

- `corrupt-smoke --ahead` keeps measuring today's in-frame test (one step, unlimited frames:
  the job with `frames_per_step` large), and a new `--ahead-spread` measures the spread one.
- *Change It* (#78) still tests in one go: you asked for that change and wait for its answer.

## A per-rule choice

Each ROM rule gets **Test before it lands**: *As the recipe says* (the default),
*Always*, *Never*.

- **Why per rule:** the test helps some rules and not others. In the safety plan's numbers it
  took Goof Troop's opcode drip from 7 rollbacks to 0, while for random data changes most
  bytes weren't used within the window at all. And with A, a rule that must act at once
  (a key, a strength map) wants *Never*.
- **Why not per memory type:** only the ROM is ever tested. Changes to work RAM, video
  memory, sprites, sound or picture memory live in the save state, so the guard's rollback
  already undoes them; a switch for them would do nothing. The choice shows only for rules
  on code memory (`is_code_memory`), greyed with a tooltip that says so elsewhere.
- **Precedence:** the Safety page's switch, when unticked, still turns all testing off
  (the player's word wins, as today). Otherwise a rule's *Always* or *Never* beats the
  recipe's `test_first`; *Always* in a recipe with `"test_first": 0` uses the default 3 s.
- **Recipe file:** `"test_first": true` or `false` on the rule; left out means as the recipe
  says.
- **Where:** a row in the rule editor (the same place as the rule's other safety bits),
  with a tooltip for the box and each of its entries (UX-2).

## Milestones

1. **S1 Engine, the job:** `TestAhead` as start/step/finish with `frames_per_step`; today's
   behaviour is the job with one unlimited step, and today's `test_ahead_test.cpp` cases pass
   unchanged. New fake-core tests: a test spread over steps reaches the same verdict as in one
   go; the real game's state, ROM and flags are untouched between steps.
2. **S2 Engine, landing (A or B):** with A, held firings in the snapshot and a late landing,
   with tests that a rollback drops them and a kept moment replays them; with B, the take-back.
   The queue and batches. Cancelling.
3. **S3 The app:** the session steps the job between frames with the time budget; the side ROM
   timeline and the flag swap; the status line (*Testing a change ahead…* while one runs,
   today's headline on a re-roll or skip); the Safety page's counts.
4. **S4 Measure:** `corrupt-smoke --ahead-spread`: the longest frame (the stall) and the sound
   buffer, rollbacks, delay to landing, on Super Mario World, Chrono Trigger, DKC2 and Star Wing
   against today's in-frame test and against no test. (Goof Troop, Pocky & Rocky and FE4
   aren't on Erik's Mac: Mikael can run them.)
5. **S5 Per-rule choice:** the rule field, JSON, validation, the engine's preview filter, the
   rule editor row; unit and Qt tests.
6. **S6 Docs:** FEATURES, GUIDE (*Safety*), README (`test_first` on a rule), QA, the safety
   plan's #52 section pointing here, and *How it went*.

S5 doesn't depend on the rest and can come first: it already lets a player turn the freeze
off for the rules that don't need it.

## Open questions

1. **A or B** (above). Leaning A, with S5 for rules that must act at once.
2. **The budget:** 4 ms a frame is a guess that leaves room on a slow machine. Leaning: fixed,
   measured in S4, a setting only if it needs one.
3. **Should the old in-frame test stay as an option in the app?** Leaning no: it stays in the
   engine for measurements, the app only spreads.
4. **Ownership:** #52 is Mikael's. Who builds S1-S3?

## How it went

*(not started)*
