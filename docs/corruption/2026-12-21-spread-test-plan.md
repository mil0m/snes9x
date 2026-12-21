# Test before applying without freezing the game, and a per-rule choice

**Status (2026-12-21):** built (Erik with Claude, Mikael agreed), S1 to S6; see *How it went*.
Left: the crash comparison on Goof Troop, Pocky & Rocky and FE4 (Mikael's Mac has them).
Decided: a change is held until tested, and today's in-frame test stays as a second,
injectable backend. It changes #52 (*test before applying*, `2026-11-01-safety-plan.md`).
Files: `corrupt/test_ahead.*`, `engine.*`, `rom_keeper.*`, `rule.*`, `recipe_json.cpp`,
`CorruptionSession.*`, `RuleEditor.*`, `corrupt_smoke.cpp`.

## The problem

*Test ROM changes before they reach the game* (#52, on by default) plays each live ROM
change up to 3 s ahead, unseen, and only lets it land if the game survives. It does all of
that **inside one frame**: the picture freezes and the sound runs dry until the test is
done. Erik noticed it as stuttering, picture and sound, every time the ROM changed.

Measured with `corrupt-smoke … --ahead` (Mario: two seeds of 30 s; Star Wing: one of 20 s):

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

A real frame lasts 16.7 ms. **With 3 test frames per real frame** (why a fixed number:
*The same pace on every machine*, below), a step costs, on Erik's Mac:

| Game | 3 test frames and the swap |
|---|---|
| Super Mario World, Chrono Trigger | 2.3 ms |
| Donkey Kong Country 2 | 2.5 ms |
| Star Wing | 3.5-3.8 ms |

How long until a change lands, the same for every game and machine:

| Test | Test frames | Real frames until it lands |
|---|---|---|
| Every changed byte used at once, then 60 frames held up (*settle*) | 61 | 21 (0.35 s) |
| The full window | 180 | 60 (1 s) |
| The worst case: 3 picks and a control run, each the full window | 720 | 240 (4 s) |

Most changes in the safety plan's runs weren't used within the window, so 1 s is the usual
wait. The worst case is rare: a pick that crashes ends its run there.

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
  (load its state, its engine snapshot, its ROM bytes), play up to 3
  unseen frames, swap the real game back. The run's verdict rules are today's: a landing
  blamed on a written byte, a definite crash, or every byte used and held up for 60 frames.
- **A step is always 3 frames**, on every machine (next section).
- **The ROM has two timelines while a test runs.** The real one goes on changing (other
  rules, the guard's fixes) while the test has its own changes. The `RomKeeper` gets a *side
  timeline*: the test's changed bytes against the clean ROM, swapped in for a step and out
  again, without touching the real journal. Rollbacks of the real game never see the test's
  bytes.
- **The code map flags** are swapped the same way: the tracer learns nothing from frames
  that didn't really happen (today's `flags_before` copy, per step).
- **Sound and picture:** test frames stay undrawn and unheard as today (`begin_unseen`).
  To check while building: that their sound samples don't reach the output between steps.

### The same pace on every machine

The first version of this plan picked the step size from a time budget: 4 ms divided by how
fast the game runs unseen. Erik asked whether the test's depth would then depend on the
hardware. The depth wouldn't: a test always plays the same frames (up to 180) and reaches
the same verdict. But **the frame the change lands on would**: a fast machine finishes the
test sooner. From there the runs differ, and the guide promises that the same recipe with
the same seed, from the same start, does exactly the same thing. A shared recipe would have
played differently on Mikael's machine than on Erik's.

So the pace is a constant, 3 test frames per real frame, never measured or adapted. The
landing frame then follows from the test alone.

- **A slow machine pays in time instead.** One three times slower than Erik's Mac would
  spend 7-11 ms a frame while a test runs, on top of the frame itself, and could drop frames
  on a SuperFX game. It would be a slight slowdown instead of a freeze, and the Safety page's
  switch and the per-rule choice still turn testing off.
- **No automatic slowing down.** A safety valve that lowers the pace on a slow machine would
  bring back the difference between machines. If S4 shows 3 is too much, lower the constant
  for everyone.

### When does a tested change land?

**It is held until tested** (Erik's decision, 2026-12-21). The firing is held back from the
real game (a veto, as a skipped pick is today) and lands when its test passes, as tested. The
cost is the delay: a rule tied to a key, a strength map or *Only while* acts late. That is
what the per-rule choice below is for: such a rule says *Never*.

The engine needs two things it doesn't have: a held firing that is part of its snapshot (so
rollbacks and runs ahead carry it), and a late landing that writes and logs the pick at the
frame it lands. Kept moments need nothing: they record the writes as they happen, so a late
landing plays back exactly.

**What it doesn't promise:** a pick that crashed in its test never lands, but one that passed
was tested from the moment it fired, and the game has moved on by up to a few seconds when it
lands. It can still crash there. The guard and the instant revert stay on for that.

*Not chosen: land at once and test behind it*, taking the change back if the test crashes. No
delay and simpler to build, but the real game would run an untested change for as long as the
test takes.

### Firings that come while a test runs

A rule firing every 20 frames is faster than a test. Firings that come while a test runs
wait in a queue and are **tested together** as one batch when it ends, from that moment
(the watched bytes are all of theirs). A batch that crashes is handled as today's run with
several rules: a landing names the bytes' rules, otherwise every rule that wrote is re-rolled.
So a fast rule is tested in batches instead of firing by firing, and nothing piles up.

### Things that cancel a test

A guard rollback, a restart (Corrupt, re-roll, a recipe loaded), going back to normal and a
loaded state drop the running test and the queue. The engine replays those frames and
fires again, so nothing is lost; held firings that belonged to the abandoned timeline never
land.

### Two backends behind one interface

Erik's decision: today's in-frame test is kept, behind an interface, and can be injected. It
isn't offered in the app, since a choice between two ways of testing is more for a player to
understand than it is worth.

- **The interface** (working name `ChangeTester`, in `corrupt/`): called last between frames,
  where `testAhead()` runs now. It answers *nothing to test*, *still testing*, or today's
  `AheadResult` (kept, re-rolled, skipped). It also has `cancel()`, the config and the counts
  the Safety page shows.
- **`InFrameTester`:** today's `TestAhead`, moved behind the interface with its behaviour
  unchanged. It never answers *still testing*, and its changes land on the very next frame,
  with no hold.
- **`SpreadTester`:** the job above. It is its own class and not the in-frame test with
  smaller steps, because the two land changes differently.
- **Shared:** the rules for a verdict (what counts as a crash, guilty, used, settled) live in
  one place that both use, so they can't drift apart.
- **Injected:** `CorruptionSession` holds a `ChangeTester` it is given instead of a
  `TestAhead` member; the app gives it the spread one. The test harness and `corrupt-smoke`
  pick either: `--ahead` keeps measuring the in-frame test, a new `--ahead-spread` the other.
- **One set of tests for both:** the cases about verdicts, re-rolls, skips and leaving
  everything as it was run against each backend, so the unused one can't rot.
- *Change It* (#78) keeps testing in one go (`try_change`, on `RunAhead`): you asked for that
  change and wait for its answer.

## A per-rule choice

Each ROM rule gets **Test before it lands**: *As the recipe says* (the default),
*Always*, *Never*.

- **Why per rule:** the test helps some rules and not others. In the safety plan's numbers it
  took Goof Troop's opcode drip from 7 rollbacks to 0, while for random data changes most
  bytes weren't used within the window at all. And a rule that must act at once
  (a key, a strength map) wants *Never*.
- **Why not per memory type:** only the ROM is ever tested. Changes to work RAM, video
  memory, sprites, sound or picture memory live in the save state, so the guard's rollback
  already undoes them; a switch for them would do nothing. The choice shows only for rules
  on code memory (`is_code_memory`), greyed with a tooltip that says so elsewhere.
- **Precedence:** the Safety page's switch, when unticked, still turns all testing off
  (the player's word wins, as today). Otherwise a rule's *Always* or *Never* beats the
  recipe's `test_first`; *Always* in a recipe with `"test_first": 0` uses the default (3 s then, 1 s now).
- **Recipe file:** `"test_first": true` or `false` on the rule; left out means as the recipe
  says.
- **Where:** a row in the rule editor (the same place as the rule's other safety bits),
  with a tooltip for the box and each of its entries (UX-2).

## Milestones

1. **S1 The interface:** `ChangeTester`, today's test as `InFrameTester`, injected into the
   session, the harness and `corrupt-smoke`. Nothing changes for the player; the existing
   tests pass, and `--ahead` gives the same results as before.
2. **S2 Engine, the spread test:** `SpreadTester` as start/step/finish; held firings in the
   snapshot and the late landing; the queue and batches; cancelling. Tests with fakes: the same
   verdict as in one go; the real game's state, ROM and flags untouched between steps; the same
   seed lands on the same frame every time; a rollback drops what is held. A real-core case: a
   kept moment plays a late landing back.
3. **S3 The app:** the session gets the `SpreadTester`; the side ROM timeline and the flag
   swap; the status line (*Testing a change ahead…* while one runs, today's headline on a
   re-roll or skip); the Safety page's counts.
4. **S4 Measure:** `corrupt-smoke --ahead-spread`: the longest frame (the stall) and the sound
   buffer, rollbacks, delay to landing, on Super Mario World, Chrono Trigger, DKC2 and Star Wing
   against the in-frame test and against no test. Then the three games below.
5. **S5 Per-rule choice:** the rule field, JSON, validation, the engine's preview filter, the
   rule editor row; unit and Qt tests.
6. **S6 Docs:** FEATURES, GUIDE (*Safety*), README (`test_first` on a rule), QA, the safety
   plan's #52 section pointing here, and *How it went*.

S5 doesn't depend on the rest and can come first: it already lets a player turn the freeze
off for the rules that don't need it.

## What needs Goof Troop, Pocky & Rocky and FE4

Building it doesn't: the unit tests use fakes, the real-core tests use our own test ROMs, and
the freeze shows on any game. The three games are the house baseline (CLAUDE.md, *How work is
done here*) and the ones #52 was measured on, so comparing its crash numbers with the old ones
takes them. They aren't on Erik's Mac. S1 to S3, S5 and S4's first part can be done without
them; the comparison is Mikael's to run before the spread test is called done.

## Decided (Erik, 2026-12-21)

1. A change is **held until tested**.
2. The pace is **the same on every machine** (from Erik's question about the 4 ms budget).
   The number, 3, is a first guess for S4 to check.
3. The in-frame test **stays, injectable, without a setting in the app**.

## How it went

Built on 2026-12-21, all six steps. The game no longer stops for a test, on any game tried.

**The stall is gone** (S4; `corrupt-smoke` release build, nothing else running, three seeds
of 20 s, starter *Code drip*):

| Game | In-frame: longest / average frame | Spread: longest / average frame | Wait before a change lands |
|---|---|---|---|
| Super Mario World | 109 / 46 ms | 4.4 / 1.1 ms | 63 frames on average, 136 at most |
| Chrono Trigger | 75 / 38 ms | 1.8 / 1.2 ms | 62, 121 at most |
| Donkey Kong Country 2 | 79 / 41 ms | 2.2 / 1.2 ms | 64, 121 at most |
| Star Wing | 218 / 98 ms | 4.5 / 1.7 ms | 69, 122 at most |

A frame lasts 16.7 ms (20 in PAL games), so 3 test frames per real frame stays.

**It protects about as well** (*Code drip*, 24 seeds of 30 s a game, 72 runs an arm; all
three arms have the instant revert):

| Game | No test: rollbacks / instant reverts | In-frame | Spread |
|---|---|---|---|
| Super Mario World | 11 / 107 | 14 / 41 | 11 / 46 |
| Star Wing | 9 / 90 | 4 / 31 | 7 / 42 |
| Donkey Kong Country 2 | 0 / 26 | 0 / 1 | 3 / 1 |
| All | 20 / 223 | 18 / 73 | 21 / 89 |

- Both ways keep most bad jumps out of the game (67% and 60% fewer instant reverts).
  **Neither lowers the number of rollbacks**: those are mostly changes the game doesn't use
  within 3 s (75-90% of the bytes here), as the safety plan already found.
- The two judge alike: one identical change per seed, 40 seeds, and the same 10 seeds failed.
- **Landing late has a price**, as the plan said: Mario with seed 5138 and *Code drip*'s rule
  firing once, at frame 120, is fine with the change landing at frame 120, and reboots 1.7 s
  after the same two bytes land at 180. The test vouches for the moment it began.
- For rare changes to data (*Live ROM drip*) no way crashed anything: nothing to choose
  between, except the stall.

**A shorter look-ahead catches nearly as much** (Erik asked for changes to land sooner; the same
72 runs an arm, *Code drip* on Mario, Star Wing and DKC2):

| Look-ahead | A change lands after, on average | Instant reverts | Rollbacks |
|---|---|---|---|
| No test | at once | 223 | 20 |
| 0.5 s | 11 frames (0.2 s) | 91 | 19 |
| 1 s | 21 frames (0.35 s) | 117 | 15 |
| 1.5 s | 31 frames (0.5 s) | 94 | 19 |
| 3 s (the default then) | 59 frames (1 s) | 89 | 21 |

The differences between the lengths are noise: a changed byte crashes the game almost at once,
or long after any of these windows. So the recipe's `test_first` got a field, **Look ahead** on the
Safety page (0 to 30 s, 0 is *Off*). It is the recipe's and not the app's, because it decides
which frame a change lands on, and a shared recipe must play the same everywhere. **The
default went from 3 s to 1 s** (Erik's decision, on these numbers): a change lands after a third
of a second. A recipe that says nothing uses it, so its changes land on earlier frames than
before; `"test_first": 3` is the old behaviour. The tables above were measured at 3 s. Mikael's
runs on the three baseline games should compare both lengths.

**What turned out differently from the design above**

- **No preview and no vetoes.** The engine holds the rules' ROM writes itself
  (`CodeWrites::Hold`): a firing goes through the rule as always, but its writes are kept as a
  `HeldFiring`, and rules see held bytes as written (so an Add adds up). The test starts from
  the frame *after* the firing, with the held writes landing first. The preview stays for the
  in-frame test.
- **One test at a time, in batches.** What fires while a test runs waits and is tested
  together after it. A crash in a batch re-rolls or skips only the rules to blame.
- **The Safety page says when something is being tested**, not the panel's message line: with
  a rule firing every second the line would say little else. Re-rolls and skips are still
  told there.
- A test drops itself when a rule is edited, the guard goes back, or a state is loaded. Held
  changes are part of the engine's snapshot, so they are what they were at that moment.

**Found on the way**

- **Every test frame's state load cost sound.** Loading a state clears the waiting samples
  (`S9xReset`): up to a millisecond of sound a step, a buzz for as long as a test ran.
  `S9xSetSoundUnheard` (`apu/apu.cpp`) leaves the real queue alone while frames are unseen. A
  real-core test compares picture, memory and every sample with and without a test.
- **A crash could repeat itself.** After a landed change crashed the game, the guard went back
  to when it was still held and re-rolled the rule, but the held change came back with its old
  pick, passed its test again and landed again. Held changes now carry the salt they were
  picked with and roll again when the rule's is another (`Engine::repick_stale`,
  `roll_held_again` for a rule turned down). Mario, 24 seeds: 15 rollbacks and 4,535 frames
  lost before, 11 and 3,054 after.
- S1 was pushed with a broken app build (a parameter named `signals`, a Qt macro), fixed in S3:
  a header the app includes can't use Qt's keywords.

**Limits**

- The tracer follows the main CPU only, so bytes the SuperFX chip reads (Star Wing) never
  count as used: such a test always plays its full window, and a crash there is found, but no
  byte is singled out.
- MSU-1 games: a state load seeks the audio track's file, twice a step. Not tried on one.
- A test costs time every frame on a slow machine instead of a stall (1-2 ms here).

