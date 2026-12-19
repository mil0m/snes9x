# Strength maps: buttons that move a rule's strength (UX-19, 2026-12-19)

Erik's ask: next to each rule's strength slider in the panel, a **Map** button opens a
**Strength Map**: a list of entries, each *an input*, *what it does to the strength* and *a
value*. A press of that input then sets, raises or lowers the rule's strength while you play.
Rules with a map show an icon in the panel's Rules list.

This is not the *When I press a button* trigger (which fires a rule on the panel's 1-9
buttons): that stays as it is. A map changes **how strong** a rule is, not when it fires.

## What a map entry is

| Column | Choices |
|---|---|
| **Input** | *Unassigned*; **a key or button** (any input Snes9x reads: keyboard, a joystick's button or axis, captured like Settings > Shortcuts); or **a game pad button** (the SNES pad's A, B, X, Y, L, R, Start, Select, Up, Down, Left, Right) on **P1 to P5 or any pad** |
| **Change** | **Set while held** (the strength is the value only while the input is down; let go and it is back); **Set** (each press sets it); **Add** and **Subtract** (each press); **Add while held** and **Subtract while held** (every frame it is down) |
| **Value** | 0 to 100, with one decimal (for the per-frame changes: 0.5 a frame is 30 a second) |

## Choices

1. **In the engine, not the front end.** The map is part of the rule (`Rule::strength_map`,
   saved in the recipe as `"strength_map"`), and the engine applies it at the start of each
   frame from what is held. Why: the engine already runs ahead (*Test before applying*) and
   rolls back (the crash guard); if the front end moved the strength, a run ahead of 60 frames
   with *Add while held* down would add 60 times for real. In the engine, the map's state rides
   in the rule's `RuleRuntime`, so snapshots and restores carry it like the rest of the run.
2. **The game pad is read from the core, the keys from the front end.** A game pad entry
   reads the SNES pads the game sees (`CoreAccess::pads()`), so a kept moment, which replays
   the pads, replays the strength changes too. A key entry is told by the front end
   (`EmuApplication::reportBinding`, the one path every key and joystick input takes) and is
   not part of a replay: the docs say so.
3. **Whole numbers, decimals underneath.** The engine keeps the strength as a decimal (so 0.4
   a frame adds up) and the rule uses it rounded to a whole percent. *Set while held* sets
   the rule's strength itself while held (so the panel's slider shows it) and puts back the
   whole number from before when let go; a Save while held saves what shows.
4. **Moving the slider by hand** while a map runs: the hand wins, and the map goes on from
   there.
5. **No restart.** Editing a map doesn't restart the rule (it isn't a new rule), as Strength
   doesn't.
6. **Only while corrupting.** As the rules themselves: nothing moves while stopped.
7. **The window** is a dialog over the panel, its list like the panel's Rules list: **+**
   adds an entry, a bin removes one; the Input cell is a button with a menu (*Map to a Key or
   Button…*, *Map to the Game Pad…*); *Map to a key* listens for the next input as Settings
   > Shortcuts does (Esc cancels); *Map to the game pad* opens a small dialog with the pad
   (P1 to P5, Any) and the button. Each entry and choice has its tooltip.

## Steps

1. Engine: `corrupt/strength_map.{h,cpp}` (the entry, its JSON, one frame's step), the rule's
   field, the engine's frame step, tests with fakes. The format in README.
2. Panel: **Map** beside each rule's strength; the icon on mapped rules.
3. The Strength Map window, the key capture and the game pad dialog.
4. The front end's held keys and the pads into the engine each frame.

## How it went (2026-12-19)

- Built as planned, in three commits: the engine (11 tests with fakes: each change, decimals
  and the whole percent, entries together, pads and any pad, the file format and its errors,
  frames while corrupting only, runs ahead and restores, the hand on the slider, live edits),
  then the panel's **Map** and the window, then the inputs.
- **Found on the way:** the main window only passes on keys that are bound to something, so a
  map's key alone would never have arrived. The key filter now tells the panel of every key
  (bound or not, not swallowed), and `reportBinding` of every joystick input.
- **Changed on the way:** the **Map** button is a compact tool button: a full push button took
  half the rule's name at the panel's width. The pad dialog lays its buttons out as the pad
  (d-pad left, A B X Y right, Select and Start between).
- **Not done:** a key held while the game window loses focus stays held until pressed again
  (its release goes elsewhere); a key with Shift held is a different input (as in Settings >
  Shortcuts). The Workshop's Recipe page has no Map yet: the panel is where you play.
- Not measured with `corrupt-smoke`: a map changes nothing unless an input is held, and a
  recipe without one runs exactly as before (all engine and real-core tests unchanged).

## Next: Erik's notes after trying it (2026-12-19)

Not planned or built yet; each needs its design choices made (below are the questions, with
a leaning) before it gets a UX number.

### 1. Moving back to normal: a change that reverts the rule's own changes

**The example:** hold **Right** and the corruption grows (Add while held); hold **Left** and it
goes back towards normal, gradually, not only weaker from now on. *Subtract* lowers the
strength, so fewer new changes come, but what is already changed stays changed. Erik wants
both, as separate choices in Change: keep *Subtract (while held)*, add a **Revert** one.

**What it needs:** the rule has to remember what it changed, in order, so it can put it back
newest first. What exists to build on:
- The engine's event log (`LoggedEvent`: the frame, the rule, each write's old and new
  value), but it holds the last 10,000 writes of all rules together and is cut on restores:
  not enough for a long run. A per-rule undo list in `RuleRuntime` (like a kill's
  `put_backs`) would ride in snapshots and restores as the map's state does.
- A kill's put-back (#61) already puts a byte back only if it still holds what was written,
  so a byte the game has since changed is left alone. Revert should do the same.
- *Back to Normal* and the crash guard's *skip its last changes* undo too, but all at once
  or by frames, not one rule's bytes gradually.

**Which memories it suits:** where a change stays until something undoes it: the **ROM**, the
**picture** settings (#88: held, used only while drawing), and paint. VRAM, CGRAM and OAM half
(the game redraws them, so a revert may put back a byte that no longer matters or was already
fixed). **Work RAM** least: putting an old value back into a live variable can itself break
the game; probably offer it there with a warning, or not at all.

**Questions:**
- The rate: what does the value mean for Revert? Leaning: *changes put back per frame* while
  held (or per press for a one-press Revert), so 0.5 puts one back every other frame.
- Does Revert also lower the strength, or only undo? Leaning: only undo; map Subtract to the
  same input as well when both are wanted (entries already work together).
- How long a memory? Leaning: the rule's last few thousand changes (a cap like
  `kEventLogLimit`), oldest forgotten first; *Back to Normal* still undoes everything.
- A crash-guard rollback restores the undo list with the rest of the run (it's runtime).

### 2. An input's absence: "while not held"

**The example:** hold **jump** and the corruption grows; whenever jump is *not* held it shrinks.
Today that needs two inputs. Erik wants the absence of a press as an input condition.

**Leaning:** a **Not** switch on the entry (a checkbox, or *Map to… not held* in the Input
menu), which flips the input before the change is applied: *Add while held* on *jump, not
held* adds every frame jump is up; a one-press change on a not-held input fires when it is
let go. The engine's step already works on held bits, so it's one flag in `MapInput`
(saved as `"not": true`) and a negation in `held_bits`. An unassigned input stays inert
either way. A key's *not held* is true while the game window doesn't have the keys, so a
not-held key entry keeps working when you click away: worth a line in the tooltip.

### How it went: not held (UX-20, 2026-12-19)

- Built as leant: a `not_held` flag on the input (`"not": true` in the file), a negation in
  `input_down`, and a **Not held** checkbox column in the window (the input's text stays as
  it was; the panel's hover says *Not held: …*). A new input picked for the row keeps the
  tick.
- **Found on the way:** a not-held input is "down" from the first frame, so a one-press
  change on it fired the moment the run started. A map now starts from the frame before's
  inputs (`Engine::last_inputs`), so nothing counts as a press until something changes; an
  edited map starts from what is held now.
- Checked: 3 engine tests (counting while up, the press at letting go, grow and shrink on one
  button, no press at the start or after an edit, the file), the window's test; the tour's
  audit empty; the suites as before.

### Revert: decided (UX-21, 2026-12-19)

Erik's answers to the questions above, and the leanings he took for the rest:

1. **Whose changes:** the rule the input is mapped to.
2. **One step back:** an option on the entry, **by firing** (all the bytes one firing changed,
   so a shifted area comes back whole) or **by byte**. Erik wants to try both.
3. **The value:** firings (or bytes) put back per frame while held (0.5: one every other
   frame), or per press for the one-press **Revert**. No *Revert all*: Back to Normal is that.
4. **Order:** newest first.
5. **A byte changed since** (by the game or another rule) is left alone; only bytes that still
   hold what this rule wrote go back. The Revert choices' tooltips warn that this can stop a
   revert short of normal.
6. **The rule doesn't fire** in a frame it reverts, so holding Revert reaches normal.
7. **Strength** is left alone; map Subtract to the same input for both.
8. **Memories:** offered for ROM, picture, VRAM, CGRAM and OAM; greyed for WRAM, SRAM and
   ARAM, the tooltip saying why (an old value in a live variable can crash the game).
9. **How far back: all the way.** Not a capped list of writes but the **extent** of what the
   rule changed: each byte it has changed, once, with its value from before the rule first
   changed it, filed under the firing that changed it last. The record grows with how many
   different bytes the rule has touched, not how many writes, and a revert can always reach
   the start. Putting back a byte's firing restores its value from before the rule's first
   change (not the one in between): a revert is towards normal, not a step-by-step undo.
10. **Freeze** rules stop holding while they revert (6) and get their old values back.

**Also:** the record is kept only for rules whose map has a Revert entry, from when it has
one (changes made before can't be reverted, and other rules cost nothing). It lives in the
rule's runtime, so the crash guard's rollbacks and runs ahead carry it.

### How it went: Revert (UX-21, 2026-12-19)

- Built as decided. `RevertLog` keeps the extent: a map from each changed byte to its value
  before the rule, its last written value and the firing that changed it last, plus the
  firings in order. A byte written again moves to the newer firing; the old entry goes stale
  and a sweep drops stale entries once they outnumber the live ones, so the record stays
  about the size of the bytes touched (10,000 firings on 16 bytes: 16 kept).
- Reverting a byte gives it its value from before the rule's first change, and only if it
  still holds what the rule last wrote; either way it is forgotten. A firing that put nothing
  back doesn't count as a step.
- **Cost, Super Mario World**, 3,600 frames after 600 of warm-up (`corrupt-smoke`), two rules
  (rom random, 8 bytes a frame; vram add, 256 a frame) with and without a Revert entry never
  pressed: the same results byte for byte, 9.21 s against 8.96 s (3 %, the clean run
  included), with about 28,000 rom and 62,000 vram bytes recorded. Goof Troop, Pocky & Rocky,
  FE4 and FF6 weren't on this machine.
- **Changed on the way:** the window's Change column now fits its widgets itself, as *by
  firing / by byte* comes and goes beside Revert.
- Checked: 6 record tests (by firing, by byte, a byte changed since, the record's size, writes
  that change nothing, which memories), 4 engine tests (credits, the rule not firing while
  reverting, a whole area firing back, the file and dropping the record), the window's test
  (greyed on wram with the reason, the warning, the by-choice); tour audit empty; the suites as
  before.

### Base strength on reset (UX-23, 2026-12-19)

Erik asked for a slider at the top of the map: what the strength goes back to when corrupting
is stopped and started again. Choices made: it applies when a run *starts* (Corrupt from off,
starting from a saved moment, a re-roll), not on stopping, so you can still see where the
strength got to; only while the map has entries; a kept moment's playback is left alone (it
doesn't start a run). A tick turns it off, so older recipes behave as before; a new map gets it
on, at the rule's strength when the first input is added. 3 engine tests, a window test.

