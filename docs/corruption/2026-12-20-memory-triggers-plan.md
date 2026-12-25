# Memory triggers: the game's own state as an input

**Status (2026-12-21):** M1, M7 and Find's part built by Mikael as #90 (see
[Taken as #90](#taken-as-90-mikael-2026-12-20)); M2 built by Mikael as #91 (see
[Taken as #91](#taken-as-91-mikael-2026-12-21)); M4 built by Mikael as #92 (see
[Taken as #92](#taken-as-92-mikael-2026-12-21)); M3 done as UX-25, M5 done (see [How M5 went](#how-m5-went)), M6 done as UX-26 ([How M6 went](#how-m6-went)). Two visions merged into one plan:

- **Erik's notes (2026-12-20):** a place in memory, down to a single bit, with a value and a
  name, becomes an *input* of the strength maps (UX-19 to UX-23). Not held works on it too.
- **Horizons idea 2, *Triggers from the game itself*** (Claude's walk through the app,
  logged at Mikael's request, 2026-12-11): a new *When* for rules: this byte changed, went
  up, went down. Corruption then follows play ("every time you take damage").

They meet in the middle: both need a named condition on the game's memory, kept for the game
and checked every frame. Mikael's **Find a value** (#89) is how you find the place: today
its **Name It** keeps a named area, and a trigger is one step further.

## The example that started it

Super Mario World: a self-corrupting setup where the picture gets more corrupted for every
frame Mario is in the air and slowly comes back while he's on the ground.

- [SMW Central's memory map](https://www.smwcentral.net/?p=memorymap&game=smw&region=ram&address=7E0072&context=)
  lists `$7E0072` as Mario's jump state; Erik read one of its bits as the "in the air" flag.
  To check in the Memory page (or with Find) before M5 relies on it: which bit it is, and
  whether it is a flag at all or a state number.
- The trigger: *Airborne*, `wram $0072`, that bit, is 1.
- The picture rule's strength map: *Airborne*, **Add every frame**; *Airborne*, Not held,
  **Revert every frame not held** (or Subtract, for a slow fade of the strength only).

## What a trigger is

A **trigger** is a name for a condition on the game's memory. It's a fact about the game, not
about a recipe or a person, so it's kept per game in the library, beside the named areas:
`triggers.json` in the game's folder (one shared file, like `regions.json`, not one per
person).

- **Where:** one of the memories (any target: work RAM first, but reading is cheap
  anywhere) and an address, or a named area from `regions.json` (what Find's Name It
  makes). One or two bytes, as Find does; optionally **one bit** of the first byte.
- **What:** one of two kinds:
  - **A state**, true for as long as it holds: *is N* (for a bit: is 0, is 1). It acts
    like a held button. (Erik's.)
  - **An event**, true for the one frame it happens: *changed*, *went up*, *went down*.
    It acts like a press. (Idea 2's.)
- **Its name**, unique within the game: shown wherever it can be picked.

## Choices (leanings, to be confirmed)

**The engine checks triggers, not the app.** The engine reads them from memory each frame,
before the strength maps step, the same way the app hands it the keys today. So triggers
work with the crash guard's rollbacks and run-aheads, and **a kept moment replays them
exactly**: they come from the game's memory, unlike a key. Read at the frame hook, so they
see memory as the previous frame left it: a frame late, which nobody will see.

**One input system.** In a strength map, a trigger is a third kind of input beside a key and
the game pad: `{"input": {"trigger": "Airborne"}}`. Not held needs nothing new: a state that
isn't true is "up", and a one-press change on a Not held trigger happens when it stops
being true. The UX-22 wording may want trigger words ("while not true") instead of "held"
(open question 3).

**Feedback is the point, and also the risk.** A rule that changes the trigger's own byte
changes the trigger (corrupt Mario's jump state and the picture follows). That's the fun of a
self-corrupting setup, but it can also lock into "always true". The Triggers page shows each
trigger's state live, so you can see it happen.

**A recipe that names a missing trigger** (shared with someone whose library lacks it): the
input is never true, and the panel says which trigger is missing. A shared recipe
(`.s9xrecipe`) carries the definitions of the triggers it uses, and importing one offers to
add them to the game (M6).

## Milestones

Each one is a commit that works on its own, with tests; the numbers come from the roadmap
when one is taken.

1. **M1: Triggers in the engine.** `corrupt/memory_trigger.{h,cpp}`: the trigger (where,
   bit, kind, value, name), checking it against memory, reading and writing
   `triggers.json`, validation. Unit tests with `FakeMemory`: a bit, a byte, two bytes,
   each kind, a named area as the place.
2. **M2: Triggers as strength map inputs.** `MapInput` gets a trigger name; the engine
   checks the game's triggers each frame and treats the true ones as held. Not held, the
   recipe format, the session loading `triggers.json` with the game. Engine tests, and a
   real-core test with a test ROM that flips a bit every N frames.
3. **M3: A Triggers page in the Workshop**, beside Find: the game's triggers as a list
   (name, memory, address, bit, kind, value, and a light that's on while it's true), +
   Trigger, a bin, a tooltip on everything. Find's places list gets **Make a Trigger**
   beside Name It; later the Memory page's selection too.
4. **M4: The Strength Map window.** The Input menu gets **Map to a Trigger ▸** with the
   game's triggers; the input reads *Trigger: Airborne* (with Not held: *Not: Airborne*).
5. **M5: Super Mario World, measured.** The airborne setup above, checked by hand first,
   then `corrupt-smoke` with the pseudo-player: how often the trigger is true, how far the
   picture gets from clean and how fast it comes back, against the same rule without a
   map. An example recipe in `docs/corruption/examples/`.
6. **M6: Sharing.** A shared recipe carries its triggers; a missing one is said in the
   panel.
7. **M7: Triggers as a rule's When** (idea 2 as it was first written): a rule fires *while*
   a trigger is true, or *when* an event trigger happens ("every time you take damage").
   It needs a when-type and the rule editor's When section; its own plan section first.

## Open questions

1. **Events in the first version?** M1 can do *is N* only (enough for Erik's example) and
   leave changed, went up and went down to M7, where idea 2 needs them most.
2. **One name list with named areas, or two?** A trigger on a named area could just be
   "Lives, is 0". Leaning: two lists, the trigger naming the area it reads.
3. **Words for Not held on a trigger:** "Add every frame not held" reads oddly for
   *Airborne*. Perhaps "while false" / "when it stops".
4. **Any memory, or work RAM first?** Find is work RAM only. Leaning: any memory in the
   engine; the page offers work RAM first.
5. **Who owns it.** The window work (M3, M4) is the UX epic's; the engine (M1, M2, M7) and
   Find's *Make a Trigger* touch Mikael's #89. To agree before M3.

## Taken as #90 (Mikael, 2026-12-20)

Mikael asked for two things the day this plan was written: Find down to a single bit, and
"when the airborne bit is set, activate this rule". That is M1, M7 and Find's *Make a
Trigger*, so those are taken together as roadmap **#90**. **M2 to M6 stay open** (triggers as
strength map inputs, the Triggers page, the map's Input menu, the Super Mario World
measurement, sharing): M2 can build straight on M1's engine part.

**Files:** `corrupt/memory_trigger.*` (new), `corrupt/trigger.*`, `engine.*`, `rule.*`,
`area_ops.h`, `recipe_json.*`, `rule_text.cpp`, `library.*`, `value_search.*`; app
`FindPage.*`, `CorruptionSession.*`, `CorruptionControl.hpp`, `SessionControl.*` (shared),
and from the UX lane `RuleEditor.*` (one row in When, one in Where) and `GUIDE.md`.

### What is built, and the choices made

**1. The trigger (M1), as planned above**, with these answers to the open questions:

- *Question 1, events:* states only. **Is N**, **Above N**, **Below N** (for a bit: is 1,
  is 0). They need nothing remembered between frames, so a rollback or a run ahead can't get
  them wrong. *Changed*, *went up* and *went down* need the value of the frame before in the
  engine's snapshot: left for later, and nothing here is in their way.
- *Question 2, names:* two lists. A trigger may read a named area (`"range": "Lives"`), and
  it takes the area's bit when the area is one bit.
- *Question 4, memories:* any memory in the engine; Find makes them in work RAM.
- The file is `triggers.json` in the game's folder:
  `{"format": 1, "triggers": {"Airborne": {"target": "wram", "range": ["0x00072", "0x00072"], "bit": 3, "is": 1}}}`.
  One or two bytes (low byte first); `bit` 0 to 7 is a bit of the first byte.
- The engine is handed the game's triggers (`Engine::set_memory_triggers`) and checks them
  once at the start of each frame, before the strength maps step (where M2 will want them)
  and before any rule writes.

**2. A rule's When (M7): a gate, not a new kind of When.** `"when": {"every_frames": 10,
"while": "Airborne"}` (or `"while_not"`). The rule keeps its own timing (every N frames, a
chance, a button, once) and only fires in frames where the trigger is true. "Every frame
while airborne" is *every 1 frame* with the gate; a button rule with a gate only answers
while the trigger is true. It sits beside the frame window, which is the same kind of thing.
Why a gate: a When of its own ("while true") could only mean every frame, and would lose
chance, the beat and the button.

- A gated frame is skipped before the rule draws anything, and a rule's values come from its
  count of firings, so a rule replays the same whenever the trigger is true at the same
  frames.
- *Once, when the run starts* has no gate (it fires before frame 1, like the window).
- A rule naming a trigger the game doesn't have never fires; the rule editor says so. (The
  panel saying it is M6.)
- Feedback is possible, as this plan says: a rule gated on a byte it also writes.

**3. Find, down to one bit.** A third size, **One bit**: Start remembers every bit of work
RAM (1,048,576 places), and the answers read *Stayed the Same*, *Changed*, *Turned On*,
*Turned Off*, *Is On*, *Is Off*. A place is listed as its byte and bit. **Make a Trigger…**
is a new button beside Name It, for any size: it asks the name and the condition (a bit: on
or off; a number: is, above or below a value, starting from what it holds now).

**4. A place can be some bits of its bytes** (so a named bit is also something to write to,
not only to read). A rule and a named area get `"only_bits": "0x08"`: the rule's writes
change only those bits of each byte, whatever the What is (Set, Freeze, Random, Flip bits,
the area ops). Find's **Name It** on a bit keeps the byte with that bit. In the engine it is
one wrapper around the memory a rule writes through, so no op had to learn about it.

**Not in #90:** a list of the game's triggers with rename and delete (M3; until then
`triggers.json` is edited by hand), triggers in strength maps (M2, M4), events, a recipe
carrying its triggers when shared (M6).

### How #90 went

Built as planned above, in one commit. What the measurements say (`corrupt-smoke`, the
pseudo-player, five games):

**A gated rule follows its trigger exactly (`--gate`, 3,600 frames a game).** A bit of work
RAM that was on about half the time stood in for a flag. A rule on the picture lens (which
can't change the game) gated on it, every frame:

| Game | Flag on in | Rule fired | *While not* fired | Recipe gated, twice |
|---|---|---|---|---|
| Goof Troop | 1,800 frames | 1,800 | 1,800 | same state, 15 firings (30 ungated) |
| Pocky & Rocky | 1,702 | 1,702 | 1,898 | same state, 14 (30) |
| FE4 | 1,906 | 1,906 | 1,694 | same state, 14 (30) |
| Zelda | 1,842 | 1,842 | 1,758 | same state, 14 (30) |
| FF6 | 1,774 | 1,774 | 1,826 | same state, 16 (30) |

Every frame went to the rule or to its *while not* twin, never both or neither, and the
gentle WRAM noise recipe gated on the flag ended in the same state both times it was played.
No cost that could be measured: 1.098 ms a frame gated and 1.095 ungated on Zelda, 1.325 and
1.320 on FF6 (the other three ran beside other jobs and their timings are noise).

**Finding a bit is harder than finding a number (`--find-bits`, a look every two seconds for
two minutes, truthful answers, 100 bits of each kind).** No search lost its target. Searches
that got down to 10 places, answering at every look:

| Game | Busy bits | Changed 4+ times | Changed 2 or 3 times | Changed once |
|---|---|---|---|---|
| Goof Troop | 82 of 82 (7 answers) | 94 of 100 (9) | 87 of 100 (24) | 23 of 36 (39) |
| Pocky & Rocky | 79 of 100 (7) | 49 of 100 (10) | 10 of 100 | 0 of 100 |
| FE4 | 25 of 25 (4) | 32 of 100 (17) | 2 of 100 | 0 of 100 |
| Zelda | 18 of 18 (4) | 14 of 100 (8) | 10 of 100 | 0 of 100 |
| FF6 | 7 of 7 (23) | 20 of 100 (26) | 2 of 100 | 0 of 100 |

- A bit that flips often is found, in a median of 4 to 7 answers on four games (23 on FF6).
- A bit that flips a few times in two minutes is found on Goof Troop and mostly not on the
  others: it flips together with hundreds or thousands of others (FF6: 121,816 bits changed
  2 or 3 times), and one answer about a bit tells less than one about a number.
- Answering only when it flipped (never *Stayed the Same*) is clearly worse, as with numbers.
- Whether the direction is said (*Turned On*) or not (*Changed*) matters little.

What this does not say: these are random bits with answers every two seconds, not a flag a
person picked. A flag like "in the air" flips on the player's own action, many times a
minute, which is the kind that is found. **Nobody has searched for a real flag by hand yet,
and the Super Mario World example (`$7E0072`) is unchecked** (that is M5, and QA 73).

Tests: 31 new engine cases, 3 on the real core (a rule gated on a bit of the test ROM's
frame counter fires in the frames that bit is set; a rule on one bit of the counter holds it
while the game counts on in the other seven; bit 0 found among 1,048,576), 8 for the Find
page and the rule editor. All pass, also under AddressSanitizer; the tour's audit is empty.

Left for later, beside M2 to M6: events (*changed*, *went up*, *went down*), a list of the
game's triggers in the app, the panel saying a trigger is missing, triggers on the remote
page, and Make a Trigger from the Memory page's selection.

## Taken as #91 (Mikael, 2026-12-21)

**M2: triggers as strength map inputs**, so Erik's example can be set up: the picture gets
more corrupted for every frame Mario is in the air and comes back on the ground. #90 built the
trigger and a rule's *Only while*; a gate turns a rule on and off, but only a strength map
builds up and fades.

**Files:** `corrupt/strength_map.*`, `engine.*`, `recipe_json.cpp`, tests. From the UX lane
nothing but what the Strength Map window already prints through `describe_input` (it shows
a trigger input and keeps it when the map is edited); **M4, the window's Map to a Trigger ▸,
stays open.**

### The choices

- **A third kind of input**, as planned: `MapInput::trigger`, a name from the game's
  `triggers.json`. In the recipe: `{"input": {"trigger": "Airborne"}}`, with `"not": true`
  for Not held. An input is one kind: a key, a pad button or a trigger.
- **True is held.** A trigger that is true counts as held, so every change works unchanged:
  *Add while held* adds every frame it's true, *Add* adds when it becomes true, a Not held
  *Subtract* takes off when it stops being true, *Revert while held* (Not held) puts the
  rule's changes back while it's false.
- **Read where #90 reads them:** once at the start of the frame, from memory as the frame
  before left it, the same answer for gates and maps. Only triggers some rule names are read.
- **Presses survive rollbacks.** Whether an input was down the frame before already rides in
  the map's state (`MapState::held`), which the engine's snapshot carries; a trigger needs
  nothing more. A kept moment replays a trigger-driven map exactly, because the trigger comes
  from the game's memory, unlike a key.
- **No press at the start:** a map that starts while its trigger is already true counts it as
  held, not as a press, as a key already down does (UX-20). The same when the map is edited.
- **A trigger the game doesn't have** is never down, also Not held (as a gate on one never
  fires), and `missing_triggers()` names it as it names a missing gate.
- **Words:** the input reads *Trigger: Airborne*, Not held *Not: Airborne* (M4's wording);
  the Change words stay the key words (*Add every frame not held*), open question 3 is M4's.

### To measure

- Engine tests with fakes: each change on a trigger, presses, Not held, a missing trigger,
  the start, a rollback; the recipe format both ways.
- The real core: a test ROM's frame counter bit as the trigger, *Add while held* and Not held
  *Subtract while held*: the strength follows the bit exactly.
- `corrupt-smoke --gate` grows a map part: on five games a busy bit as the trigger, the
  picture rule's strength goes up while it's true and down while it isn't; played twice, the
  same strengths and the same end state.

### How #91 went

Built as chosen above, in one commit. The engine part was small: an input asks a map of
the triggers read this frame instead of the keys, and everything else (presses, Not held,
the changes, rollbacks) was already there.

**A mapped rule follows its trigger exactly (`--gate` part 4, 3,600 frames a game).** The
same bit as #90's gate (on about half the time) drove a picture lens rule from strength 0: up
1 a frame while on, down 0.5 while off. The strength was worked out from the flag where the
engine reads it and compared every frame:

| Game | Frames off the flag | Strength, average | The recipe mapped, twice |
|---|---|---|---|
| Goof Troop | 0 of 3,600 | 93 | same strengths, same state (29 firings) |
| Pocky & Rocky | 0 of 3,600 | 50 | same (17) |
| FE4 | 0 of 3,600 | 61 | same (20) |
| Zelda | 0 of 3,600 | 55 | same (18) |
| FF6 | 0 of 3,600 | 50 | same (17) |

- The gentle WRAM noise recipe with the same map on its rule played twice to the same
  strengths frame for frame and the same end state: a trigger-driven map replays.
- What the averages say about tuning, not about the engine: with the flag on half the time,
  up 1 and down 0.5 drifts to full strength when the flag flips slowly in long stretches
  (Goof Troop, 93 on average) and hovers around the middle when it flips often. For Erik's
  example, down should be about as fast as up times the share of time in the air, or the
  picture never comes back. M5 measures that on the real game.
- The #90 numbers came out the same as before, frame for frame; a frame cost the same.

Tests: 9 engine cases, 1 on the real core (a map on a bit of the test ROM's frame counter:
the strength follows it frame for frame over 64 frames), 1 for the Strength Map window. All
pass, also under AddressSanitizer.

**Left:** M4 (the window's *Map to a Trigger ▸*; until then a trigger input is added to the
recipe by hand), the words for Not held on a trigger (open question 3, with M4), the panel
saying a trigger is missing (M6), and M5's measurement on Super Mario World.

## Taken as #92 (Mikael, 2026-12-21)

**M4: the Strength Map window picks a trigger**, so Erik's example is set up in the app.
Files: `qt/src/StrengthMapDialog.*` and `Cockpit.*` (UX lane, claimed in UX.md), tests.

### The choices

- **The Input menu gets *Map to a Trigger ▸***, beside *Map to a Key or Button…* and *Map
  to the Game Pad…*: a submenu of the game's triggers by name, each with a tooltip saying
  what it reads (*wram 0x00072 bit 3 is 1*). With none it is greyed, and its tooltip says how
  to make one (the Find page's *Make a Trigger…*). Picking one keeps the entry's Not held, as
  a new key or pad does.
- **The triggers come from the panel's control** (`CorruptionControl::triggers()`, which #90
  added for the rule editor), read when the window opens.
- **Words for a trigger (open question 3):** a trigger isn't held, it is true. For a trigger
  input the Change choices read *Set while true*, *Add when it turns true*, *Add every frame
  true*, and Not held ticked: *Set while false*, *Add when it turns false*, *Add every frame
  false*; the tooltips say the same. The input reads *Trigger: Airborne*. The Not held box's
  tooltip says *false* for a trigger.
- **A trigger the game doesn't have** (a recipe from someone else) shows as *Trigger: Swimming
  (this game has no such trigger)*, the words the rule editor uses for a gate.
- **The intro line** says a trigger replays with a kept moment, as a pad does.

### How #92 went

Built as chosen above, in one commit; Erik's example can now be set up in the app without
touching a file. Nothing here needs measuring on a game: the engine is #91's.

- Found on the way: **Map to a Key or Button…** was greyed in the rows the window opened
  with, since UX-19. The rows are built in the constructor, before the panel hands the window
  its listener; only rows added later had it. It now asks when the menu opens.
- The *Not held* column keeps its name for every kind of input; for a trigger its tooltip
  (and the header's) says it counts while the trigger is false. A column header can't change
  per row.

Tests: 2 for the window (picking a trigger through the panel, the words, a key in its place,
the listener fix; none to pick and a missing trigger). All pass, also under
AddressSanitizer; the tour's audit is empty.


## Taken as UX-25 (Erik, 2026-12-25)

**M3: the Triggers page**, the last window this plan asks for. Find makes a trigger, a rule's
*Only while* and the Strength Map use it, but nothing lists them: a rename or a delete means
editing `triggers.json` by hand, and nothing shows whether a trigger does what its name says.

**Files:** new `qt/src/TriggersPage.*` and `tests/qt/triggers_page_test.cpp`; from the UX lane
`Workshop.*`, `WorkshopPage.hpp`, `WorkshopPages.cpp` (the sidebar's count), words in
`RuleEditor.cpp` and `StrengthMapDialog.cpp`, `GUIDE.md`; shared `CorruptionSession.*`,
`CorruptionControl.hpp`, `SessionControl.*`, `CorruptionDock.cpp` (tour), `fake_control.h`.
**From Mikael's lane, small additions beside #16's rename:** `Library::rename_trigger` and
`recipes_using_trigger`, `Engine::rename_trigger`. No change to how a trigger is read, stored
or used.

### The choices

- **Last in the sidebar**, after Sound, not right under Find: the app remembers the page by its
  number, and `WorkshopPage.hpp` says new ones go last.
- **The list:** name, what it reads (memory, address, bit, or the named area), when it is true,
  and **Now**: a mark that is lit while it's true, with the value it holds. Read ten times a
  second while the page is shown, or a short jump would pass between two looks. One bin a row
  (UX-5), *Edit*, *Show in Memory*, and double-click to edit.
- **+ Trigger and Edit are the same window**, checked as you type: name; where (a typed address,
  or one of the game's named areas of one or two bytes); a flag, a small or a big number; when
  it is true. It shows what the place holds right now, so a wrong address is seen before it is
  kept. Any memory, work RAM first (open question 4).
- **An address can be typed the way maps of a game write it:** `$7E0072` and `7E:0072` are work
  RAM `0x00072`. That is how SMW Central and most RAM maps give them.
- **A rename follows into the recipes** that name the trigger (a rule's gate and a strength
  map's input), in the library and the one running, as an area's rename does (#16).
- **A delete leaves the recipes as they are.** Their rules then wait for a trigger the game
  doesn't have and never fire, which the editor and the map already say; making a trigger of
  that name again brings them back. The question names the recipes first. (An area's delete can
  leave the range behind; a gate has nothing to leave, and dropping it would let the rule fire
  all the time.)
- **Find's *Make a Trigger…* stays as it is**: there the place is already known.

### Tests

The library's rename and users with real files; the engine's rename in a running recipe; the
page and its window with a fake control (list, live marks, add, edit, rename, delete, a typed
SNES address, empty state, audit); the UI tour.

### How UX-25 went

Built as chosen above. In the UI tour's real session on Super Mario World a trigger was made,
renamed, read live and deleted.

- Two things the choices didn't name: **Show in Memory** works for any memory, and the window
  greys what a named area can't hold (a two-byte area is never *a small number*).
- A test that fills the list again while the window is open found a real slip: the name being
  edited pointed into the old list, and a rename would have been saved as a new trigger.
- The address field turns `$7E0072` into `0x00072` on leaving it. Digits alone are decimal, as
  everywhere in the app, and that shows it (`72` becomes `0x00048`).
- Kept moments hold their recipe but not its triggers: one kept before a rename or an edit
  replays differently. Belongs to M6.

Tests: 4 new engine cases and 9 for the page and its window. All pass, also under
AddressSanitizer; the tour's audit is empty.

**Left:** M5 (the airborne setup on Super Mario World, checked by hand and measured; `$7E0072`
is still unchecked, and may be a byte with several values for *in the air*, not one bit) and M6
(a shared recipe and a kept moment carrying their triggers; the panel saying one is missing).

## Taken: M5, the Super Mario World example, measured (Erik, 2026-12-25)

What it settles: whether Erik's setup works on the real game, and with which numbers.

- **The byte first.** Play a level with known buttons (stand, walk, run, jump, spin jump, fall
  off a ledge, swim if the level allows) and write down what `$7E0072` holds in each, beside the
  picture. The trigger follows from that: one bit, or *is above 0*.
- **A mode for it: `corrupt-smoke --triggers <triggers.json>`.** Plays a recipe with a game's
  real triggers (where `--gate` picks a stand-in bit), and says per trigger how often it is true
  and for how long at a time, per mapped rule how its strength moves, and how far the picture is
  from the clean run while the trigger is true, while it isn't, and against the same rule with no
  map. Any game, any trigger: nothing in it knows Mario.
- **The numbers to choose:** how much to add a frame in the air, and *Revert* or *Subtract* on the
  ground. #91 says the way down should be about as fast as the way up times the share of time
  in the air.
- **The recipe** goes to `docs/corruption/examples/` and into the app's starters only if it does
  something sensible in a game that has no *Airborne* trigger (a missing trigger is never down,
  so the rule would sit at strength 0). If it doesn't, it stays a file with its trigger in the
  notes until M6 lets a recipe carry its triggers.
- Not in M5: sharing (M6).

### How M5 went

**Erik's setup works on the real game**, with two corrections: the byte isn't a flag, and the
picture needs *Revert*, not only *Subtract*.

**The byte.** `$7E0072` holds a state, seen beside the picture in Yoshi's Island 2:

| Value | When |
|---|---|
| `00` | on the ground, ducking, and on the map |
| `0B` | going up in a jump, a spin jump or a duck jump |
| `0C` | going up in a jump at full speed |
| `24` | coming down, or walked off a ledge |

- **No single bit is on in all of them** (`0B` and `24` share none), so *Airborne* is *a small
  number, is above 0*. That also means Find's *A flag* can't find it: search for a number.
- Mario dying in the air leaves the value where it was, through the fall and the fade, until the map is
  back: up to 230 frames. The corruption keeps growing through the death, which fits.
- 45 random runs of 900 frames saw no other value. Not looked at: swimming, climbing, flying, riding Yoshi.

**The recipe**, on a run with nine jumps (in the air 48% of 900 frames):

| Rule | Off, in the air | Off, on the ground | Clean again before the next jump |
|---|---|---|---|
| Picture chip at random, up 1, down 0.5 (the plan's numbers) | 94% | 71% | 0 of 9 |
| The same with *Revert* 1 a frame | 87% | 38% | 6 of 9 |
| Picture chip: only the wave, a step every 3 frames, *Revert* 0.33 | 24% | 1.5% | 8 of 9 |
| Video memory, 64 bits a frame, *Revert* 0.5 | 23% | 20% | 0 of 9 |
| Video memory, 128 bits a frame, *Revert* 1 | 23% | 17% | 0 of 9 |
| **Video memory, 128 bits a frame, *Revert* 2** | 12% | 5% | 5 of 9 |

- **Strength going down is not healing.** With *Subtract* alone the rule only stops adding; what it
  changed stays. *Revert every frame false* is what puts the picture back.
- **Video memory rather than the picture chip.** One wrong setting of the chip wrecks the whole
  picture, so each jump is blind and then it snaps back. Bits in video memory add up a tile at a
  time, and you can still see where to land.
- *Revert* takes back whole firings, one a frame, so 1 heals exactly as fast as the jump broke
  things: too slow for someone who keeps jumping. 2 heals in half the time.

**The example, over 45 random runs** (11 of them die on the way): the picture is 10.1% off in
the air and 1.7% on the ground, and clean in 59% of frames; it was clean again in 192 of 272
landings, 16 frames after landing on average, and the rest were cut short by the next jump. The same rule with no map,
held at the strength the mapped one averaged: 32.7% and 29.4%, clean in 9%. In all 45 the game's work RAM ended the
same as in the clean run, and each run played twice gave the same strengths, picture and end state.

**Where it is:** `docs/corruption/examples/super-mario-world/` has the recipe, its trigger and the
buttons it was measured with. It isn't a starter in the app: without the trigger the rule sits at strength 0
and does nothing, and a recipe can't bring its trigger until M6. To use it now, make the trigger on
the Triggers page and put the recipe file in the game's `recipes` folder (**Import…** only takes shared
files).

Tests: every game folder's recipes parse and find their triggers beside them; the example on a fake
memory, with the four values above, breaks a little more each frame of a jump and is whole again within 35 frames of a
60-frame one. **Left:** M6. Not checked by hand in the app (QA 85).

## Taken: M6 (UX-26, Erik, 2026-12-25)

A recipe names its triggers and the game's folder holds what they mean, so a recipe that leaves
that folder loses them. Three ways out of it, and one notice:

- **A shared recipe** (`.s9xrecipe`) gets a `"triggers"` object: the ones the recipe names, in the
  form `triggers.json` has. Named areas become plain addresses, as they do for its rules. The file
  stays version 1: an app from before M6 skips the key and imports the recipe as it did.
- **Importing adds them to the game** and says which. No question first: importing is already
  asking for the recipe, which does nothing without them, and the bin on the Triggers page takes one
  away. **A trigger of yours is never changed.** The same name with the same condition is used as it
  is; the same name with another condition comes in as *Airborne 2*, and the imported recipe names
  that one. Importing the same file again finds *Airborne 2* and doesn't make a third.
- **A damaged trigger in the file** is left out, the recipe still comes in, and the notice below
  names it. If your own `triggers.json` can't be read, nothing is imported and it says why:
  whether a name is taken can't be known.
- **A kept moment** gets the same object in its header. Correction to *How UX-25 went*: its
  playback never needed it. A moment replays the bytes that were written, not the recipe, so an
  edited trigger can't change it. What does need it is **the explorer**, which runs the moment's
  recipe again in a process of its own with no library: until now a rule waiting for a trigger never
  fired there. Its finds carry them on, and **Keep** on a find adds them as an import does.
- **The panel's notice:** under the rules, *No trigger called Airborne in this game ›*, in the warning
  colour, a link to the Triggers page. Shown only while the loaded recipe names one the game lacks.
- **The example** gets a `.s9xrecipe` beside it, so Mario in the air is one Import.

## How M6 went

Built as planned. Measured on Super Mario World, with M5's example kept as a 10-second moment and
explored twice with the same seed, once as it is now and once with its trigger taken out of the
file (which is how it was before):

| 40 variants | With the trigger | Without it |
|---|---|---|
| The recipe with another seed or one rule changed, visibly different | **12 of 12** | 0 of 12 |
| Every other kind (RAM, code, swaps, functions, data) | 9 of 28 | 9 of 28 |

So exploring a moment whose recipe waits for a trigger spent almost a third of its tries on nothing.
The explorer now also says so when a moment kept before this doesn't carry one it needs.

- **Names can't run into each other.** A new name is never one the recipe or its file uses for
  something else, or two renames in a row could have merged two triggers into one.
- **Only triggers the recipe names are read** from a file, however many it holds.
- `triggers.json` is written once per import, and not at all when nothing is new.
- A plain recipe `.json` still isn't something **Import…** takes; the example has a `.s9xrecipe`
  beside it, and a test keeps the two the same.

**Not done:** the import doesn't check that the trigger's address means the same in another version
of the game (the GUIDE says to look at the Triggers page); triggers on the remote page; events
(*changed*, *went up*, *went down*). Not checked by hand in the app (QA 86).

That was the last milestone of this plan.
