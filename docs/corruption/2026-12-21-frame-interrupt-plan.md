# Games without a frame interrupt: no false "frame interrupt off" crashes

**Status (2026-12-21):** built by Erik (with Claude). See *How it went*.

## What went wrong

Erik played Star Wing (Starwing, Europe Rev 1) with a live ROM recipe. Every change was
followed, about 5 seconds later, by the crash guard calling it a crash, rolling back 6 to 10
seconds, re-rolling and finally giving up. His journal for the game
(`journal.<user>.jsonl` in the game's library folder) has the same line every time, on three
days (2026-12-09, 12-10, 12-21):

```
"signal": "nmi_off", "text": "frame interrupt off for 5.0 s", "frame": 600, "since_frame": 301
```

The guard's *frame interrupt off* check (`CrashSignal::NmiOff`, phase 2) assumes every game
keeps the SNES frame interrupt (NMI, `$4200` bit 7) on, and that it staying off for 5 s means
the game died. Star Wing never turns it on: it runs on the SuperFX chip and paces itself
another way. Measured with `corrupt-smoke … --guard` and a recipe that never changes
anything:

| Stretch of Star Wing | Frames | Frame interrupt on in |
|---|---|---|
| Boot (from power on) | 600 | 0 |
| Attract mode (after 600 frames) | 1,800 | 0 |
| Play, from Erik's save state of 2026-12-10 | 3,600 | 0 |
| Play, from his state of 2026-12-21 (just before the crashes above) | 3,600 | 0 |

The check is a heuristic: the guard only trusts it once something was corrupted (with nothing
changed, *a calm screen is just a calm screen*). So a clean Star Wing never trips it, and a
corrupted one always does, 5 s after the first change, whether or not the game ever ran the
changed bytes. In a `--ahead` run the guard rolled back a run whose two changed bytes the game
had not used at all.

Any game that doesn't use the frame interrupt has this problem; SuperFX games are the
likeliest (the GSU signals the CPU with its own interrupt).

## The fix

**The frame-interrupt check only arms once the game has had its frame interrupt on.** The
detector remembers whether it has seen the interrupt on since it last started watching (its
`reset()`: a new run, a rollback, a new recipe or crash setting). Until then, *frame interrupt
off* says nothing. A game that uses the interrupt has it on in its very first frame, so for
those nothing changes. A game that never turns it on is never judged by it.

The other signals are untouched and still watch such a game: the CPU stopping, running code
from I/O or open bus, a frozen picture or a black screen while you press buttons, and a
reboot. So are *It Crashed* and *It Soft Locked*.

### Design choices

- **Learn it from the game as it runs, not from a setting.** A recipe can already switch the
  check off (`"crash_detection": { "nmi_off_seconds": 0 }`), but a player has to know the
  check exists, that their game is the kind it misjudges, and that a JSON key turns it off.
  Erik didn't, and nobody would. The detector can see it for itself.
- **Since the detector's last reset, not since the game loaded.** The detector is reset at
  every run start and every rollback. A game that turns the interrupt on only in some
  places (a menu) and runs without it elsewhere would, with *ever seen on*, arm the check for
  good after one menu. With *since the last reset*, the check is armed only within a run (or
  since a rollback) in which the interrupt was on. Rollbacks land on a checkpoint where a
  normal game has it on, so for those it re-arms in the first frame.
- **Not a per-game flag in the library.** A learned "this game has no frame interrupt" kept
  in the game's folder would need a first clean run to learn from, and could be wrong for a
  game that switches modes. Seeing it live costs one bool and needs no file.
- **Not a longer threshold.** Star Wing has the interrupt off for good: no threshold is long
  enough.
- **What it can't catch:** a corruption that keeps the interrupt from *ever* being turned on
  in a run that starts with it off (a run started during a loading screen, broken at load).
  That crash is no longer caught by this signal; the others (frozen, black, CPU stopped)
  and the player's *It Crashed* still are. Before this fix such a game wasn't protected by
  the check either: it fired on every corrupted run, so the guard re-rolled until it gave up.

### Where it shows

- The guard's status line and the journal don't change: the signal just doesn't fire.
- The Workshop's Safety page and the guide's *When the game crashes* say that the frame
  interrupt check waits until the game has used the interrupt.

## Tests

1. Unit (`tests/corrupt/crash_detector_test.cpp`): off from the first frame never fires,
   however long; on, then off for 300 frames fires as before (the stretch counted from when
   it went off); `reset()` forgets that it was seen on; on for one frame is enough to arm.
2. Real core (`tests/headless/guard_integration_test.cpp`): a test ROM that never enables
   NMI and changes nothing runs 600 frames corrupted without a crash; the existing NMI-off
   test ROM (enables NMI, then turns it off) is still caught.
3. `corrupt-smoke --guard` with the example *Code drip* on six games before and after:
   Super Mario World, Chrono Trigger, Donkey Kong Country 2, F-Zero, Lufia (all use the
   interrupt: nothing should change) and Star Wing (no more `nmi_off` crashes).

## How it went

Built as planned, in one bool: `CrashDetector` sets `nmi_seen_on` the first frame NMI is
on and clears it in `reset()`; the NMI-off stretch is only tracked while it is set
(`nmi_armed()` says so). Nothing else in the guard changed.

**Tests.** Four new unit tests (off from the first frame for 3,600 frames: nothing; one
frame on arms it, and the stretch is counted from when it went off; `reset()` disarms it and
a frame on re-arms it; an armed game that stays off is reported again 5 s later, as before).
A new test ROM, `testrom::build_no_nmi()`, never enables NMI and counts frames by polling
`$4210`; with a rule poking WRAM every 30 frames the real-core test ran 1,200 frames without
a crash. Without the fix that test fails (the guard took it for a crash); the old *NMI
switched off* test ROM is still caught. All tests pass, under ASan too.

**`corrupt-smoke --guard`, 7,200 frames (2 minutes) after a 600-frame warmup, before and
after:**

| Game | Recipe | Crashes caught before | After | Signals |
|---|---|---|---|---|
| Super Mario World | Code drip | 5 | 5 | 4 reboots, 1 CPU stopped (output identical line for line) |
| Chrono Trigger | Code drip | 0 | 0 | |
| Donkey Kong Country 2 | Code drip | 4 | 4 | 4 running code from unmapped memory |
| F-Zero | Code drip | 0 | 0 | |
| Lufia | Code drip | 9 | 9 | 8 reboots, 1 CPU stopped |
| Star Wing, attract mode | Live ROM drip | **10** | **0** | before: all 10 *frame interrupt off for 5.0 s* |
| Star Wing, from Erik's save state of real play | Live ROM drip | **10** | **0** | before: all 10 *frame interrupt off for 5.0 s* |

Before, every Star Wing change was rolled back 6 to 16 s and re-rolled, and the run ended
with no changed bytes. After, the 24 changed bytes all stay and the game plays on. The five
games that use the frame interrupt had it on in 98-100% of frames and caught exactly the same
crashes.

(Code drip wrote nothing to Star Wing: it only changes bytes the code map has seen the CPU
run, and in 2 minutes of attract mode it saw none it picked. Hence the Live ROM drip there.)

**Learned on the way.**
- `corrupt-smoke` now takes `CORRUPT_STATE=<file>`: an uncompressed save state loaded after
  the warmup (gunzip a Snes9x `.000` or `.oops`), so a measurement can start from real play
  instead of the attract mode.
- On Star Wing the tracer reports *0 of 24 changed bytes used by the game*. The tracer
  follows the main CPU; the SuperFX chip reads ROM on its own and the tracer doesn't see it.
  So *blame by use* and the instant revert can't tell which Star Wing ROM bytes the SuperFX
  ran: a crash they caused is rolled back by the guard, but the bytes aren't singled out.
  Not fixed here; noted for whoever looks at SuperFX games next.
- The test-before-applying freeze Erik also felt on Star Wing is a separate thing (#52 plays
  each live ROM change ahead inside one frame: 215 ms per change on Star Wing). Not changed
  here.
