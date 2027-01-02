# UX tasks: the backlog for how the app feels to use

One place for UX work: what a player sees, reads and clicks. Several people work in this repo
with Claude at once, so each epic keeps to its own files. This file is the UX epic's list.
It says which files UX work owns, which it shares, and how to claim a task so two people
don't change the same thing at once.

Earlier UX work, for background: the [UX pass](./2026-10-31-ux-pass-plan.md) (#49), the
[visual UI pass](./2026-10-31-ui-pass-plan.md) and
[Cockpit and Workshop](./2026-11-02-cockpit-workshop-plan.md) (#63). Read them before
reopening a choice they made.

## What counts as UX

- Wording, labels, tooltips, empty states and error messages in the app.
- Layout, spacing, icons, colours, light and dark, keyboard use, accessibility.
- Where things live: what goes in the Cockpit, what goes in a Workshop page, menus.
- First-run and "how do I..." paths, and the in-app guide (`GUIDE.md`).

Not UX: new corruption ops, the crash guard, the tracer, measurements. Those belong to their
own epics, even when they need a new control. That control is built in their epic, and this
backlog can polish it afterwards.

## Files

**UX lane: edit freely while you hold a task that names them.**

- `qt/src/Cockpit.*`, `Workshop.*`, `SoundPage.*`, `WorkshopPage.hpp`, `WorkshopPages.*`, `RuleEditor.*`,
  `FunctionsPage.*`, `FunctionEditor.*`, `SurvivorsPanel.*`, `MemoryViewer.*`, `MemoryView.*`,
  `GuideWindow.*`, `ButtonsBar.*`, `IntensitySlider.*`, `ExploreCharts.*`
- `qt/src/UiKit.*` and `qt/src/resources/corruption-icons/`
- Their tests in `tests/qt/`, and `tests/qt/ui_tour*.sh`
- `docs/corruption/GUIDE.md`

**Shared: other epics edit these too. Keep changes small and in their own section, and pull
right before editing.**

- `qt/src/CorruptionSession.*`, `CorruptionControl.hpp`, `SessionControl.*`,
  `RecipeActions.*`, `EmuMainWindow.cpp` (the menu), `CorruptionDock.*`
- `tests/qt/fake_control.h`
- `docs/corruption/FEATURES.md`, `QA.md`, `README.md`, `docs/site/`

**Not UX: leave to their epics.** `corrupt/`, the core, `tests/corrupt/`, `tests/headless/`,
`corrupt-smoke`. If a UX task needs a change there, write it under the task as *Needs from
another epic* and ask for it instead of making it.

## How to add and take a task

1. Add it under *Open* with the template below. Give it the next free `UX-N` number. If it
   also gets a card on the roadmap, add the card's `#N` to its title.
2. To start it, move it to *In progress*, fill in *Who* and *Files*, and commit and push
   that edit to this file first. That push is the claim: pull before starting, and if
   someone else already holds a task with the same files, pick another.
3. One task, one commit (or a short run of commits). Edit the shared files last, in a
   section of their own (a QA.md section, a FEATURES.md entry).
4. Check it like any app change: `./build-mac.sh test`, `./build-mac.sh qt`, and the UI tour
   (`tests/qt/ui_tour.sh <out> <rom>`); read the PNGs. The `qt-widgets-ui` skill has the
   house rules.
5. When it's done, move it to *Done* with the commit and one line on how it went.

Template:

```markdown
### UX-N: short title
- **Who:** name (or empty while open)
- **Files:** the files it will touch, marking any shared ones
- **Problem:** what a player trips over today, and where
- **Done when:** what a player can do afterwards, checked how (tour shot, QA step)
- **Needs from another epic:** (optional) anything outside the UX lane
```

## Open

Erik's list (2026-12-09), in his order. Erik's second-highest priority is still to be named.

*Nothing open.*

## Later

Not ready to take yet: each needs the task before it, or a plan first.

- ~~**Test before it lands, per rule**~~: built 2026-12-21, `2026-12-21-spread-test-plan.md`.
- **All Workshop pages in the main panel**: UX-8 chose to keep the panel short (choice A),
  so this needs its own plan first.
- **Paint layers** and **a painted area as a named area**: now the areas plan (UX-11 to
  UX-15).
- ~~An eraser for paint~~: built 2026-12-10, see the
  [paint plan](./2026-11-02-paint-draft-plan.md#an-eraser-2026-12-10-from-uxmds-later).
- **Areas that aren't rectangles**: drawing them (a brush, a lasso) after UX-17.
- **Memory triggers** (Erik, 2026-12-20): a place in memory, down to a bit, with a value and
  a name, as a strength map input (Mario in the air corrupts the picture; on the ground it
  comes back). Merged with horizons idea 2 (a rule's When from the game's memory) in the
  [memory triggers plan](./2026-12-20-memory-triggers-plan.md), milestones M1-M7. The
  windows (M3 Triggers page, M4 the map's Input menu) are UX work; the engine and Find's
  *Make a Trigger* touch Mikael's #89, so who takes what is agreed first. **Built by Mikael
  as #90 (2026-12-20):** M1 (the engine), M7 (a rule's When) and Find's part, which adds one
  row to `RuleEditor`'s When and one to its Where. M2 to M6 are open. **M2 (triggers as strength map inputs) built by Mikael as #91
  (2026-12-21):** the engine, the recipe format and how the Strength Map window shows a trigger
  input (through `describe_input`, no window code changed); M4 (the window's Input menu,
  *Map to a Trigger ▸*) is all that's missing to set Erik's example up in the app. **M4 built
  by Mikael as #92 (2026-12-21):** `StrengthMapDialog` (the Input menu, the Change words for a
  trigger) and what `Cockpit` hands it. M3 (the Triggers page) is built as
  UX-25. M5 (Super Mario World, measured) is done too, and M6 (sharing) as UX-26: the plan is finished.
- ~~**Strength maps, next**~~ (Erik, 2026-12-19, after UX-19): taken as UX-21. A **Revert** change that puts the
  rule's own changes back gradually while held (hold Right to corrupt, Left to go back to
  normal; for the ROM and picture memory at least). (Inputs that count while **not held**:
  built, UX-20.) Questions and leanings in the
  [strength map plan](./2026-12-19-strength-map-plan.md#next-eriks-notes-after-trying-it-2026-12-19).

## Ideas (2026-12-11)

From Claude's walk through every tour picture, logged at Mikael's request. Not tasks yet:
move one to *Open* with a number when it's wanted.

- **Undo instead of asking.** One recipe-level undo (Cmd+Z) for removed rules, kept lines
  and areas, wrong edits and moved areas; most "are you sure" questions can then go.
- **Plain sentences for rules.** `wram 0x00000..0x01FFF: random 0..255 x3, every 90 frames`
  becomes "Every 1.5 s, sets 3 bytes of work RAM to random values". Also shortens the
  lines cut off in the Areas list and the panel. Seconds beside frames everywhere.
- **Shorter intros.** Explored opens with eight lines of prose, Functions with five. One
  sentence in place, the rest behind "How this works" (the guide's section). Pushes
  against "explain in place", so Mikael and Erik decide.
- **A calmer Memory page.** Find Copies and Picture into one Tools menu; *What's where*
  folds away once an area is picked.
- ~~The bin on a selected row stays dark on the highlight~~: fixed 2026-12-11. The bin
  asks its list whether its line is selected (`ui::rowBinOnSelection`) and is then drawn
  in the highlight's text colour; test in `ui_kit_test.cpp`.
- **The panel is cut off in a small window** (the tour's 640 px shot loses the Workshop
  button and Save): the window could grow to fit when the panel first opens.

## Ideas for other epics

Came up with the UX list; not UX work. Each also goes in
[horizons](./2026-10-31-horizons.md) until an epic takes it.

- **A soft lock as its own signal** (for UX-9): should *It Soft Locked* teach the crash map
  or the blame something different from *It Crashed*?
- **Tile operations** (VRAM only): find the tiles and corrupt them as tiles: switch, swap
  and so on.

## In progress

### UX-43: Only while, in the Map window
*Erik, 2027-01-02.* A rule's **Only while** sits in the rule window and what moves its strength sits behind **Map** in the
Rules list, though both are about when the rule acts on the game. So you can't see that two things steer one rule.
- **Only while** moves to the top of the rule's Strength Map window, above *Base strength on reset*. Same choices, used
  at once like everything there (no restart of the run).
- Greyed, with the reason, for a rule that fires as the run starts or each time a trigger turns.
- The rule window keeps one line under **When** that says what the rule waits for and where to change it. Editing the
  rule keeps it.
- In the Rules list, a rule that waits gets the mark mapped rules have, and **Map**'s tooltip says so.
- The recipe file doesn't change.

## Done

### UX-42: a new seed every start
- **Who:** Erik, with Claude (2026-12-31)
- **What:** a tick beside **Seed**, *Always new*. Each firing already had dice of its own, from the seed, the
  rule and how many times it fired; what repeated was the whole run, since every start used the recipe's seed. Ticked,
  each start (Corrupt, or loading the recipe) rolls another. Kept in the recipe as `"seed": "new"`. Unticking keeps the
  seed that is showing, so a good run can still be saved; typing a seed unticks it. Not a new seed at each firing, as
  Erik first put it: a run would look no different, and the crash guard, the test ahead and kept moments play frames
  again and need the same dice. QA 103.

### UX-38 to UX-41: triggers that do more, and a small script
- **Who:** Erik, with Claude (2026-12-31)
- **What:** a rule can fire once each time a trigger turns true or false (UX-38); a trigger can be true on several
  values, `$0B, $0F-$13` (UX-39); a trigger, the game pad or a key can reset the whole recipe while it corrupts,
  **Map** beside the big reset button (UX-40); and the Workshop has a **Script** page, with variables, `if` and
  triggers of its own (UX-41). Plan: [trigger scripts](./2026-12-31-trigger-scripts-plan.md). QA 99 to 102.

### UX-37: type an area's size to resize it
- **Who:** Erik, with Claude (2026-12-31)
- **What:** in the Areas list, a double-click on the size opens it for typing: `12`, `$C`, `64 KB`, or `16 x 8` for a
  rectangle. The first byte stays, the rules follow, paint stays where it is, and too big stops at the memory's end.
  It works on the selection, the recipe's areas, places rules share (they become an area) and the game's kept areas.
  Those ask when recipes use them, change only on Return, and refuse a size that a trigger reading them can't have.
  Flags (one bit) and drawn shapes have no size to type. QA 98.

### UX-36: the Areas list's size isn't a second name field
- **Who:** Erik, with Claude (2026-12-31)
- **What:** a double-click on an area's size ("2 bytes") opened a text field, and what was typed there renamed the area.
  Only the name opens for typing now. QA 97.

### UX-35: paste addresses from a RAM map
- **Who:** Erik, with Claude (2026-12-31)
- **What:** the Memory page's **Go to** and the rule editor's address fields read `$7E160E`, `7E:160E` and ranges of them
  (`$7E160E-$7E1619`, `$7E160E+12`, `$7E160E 12 bytes`). Go to picks the place (it only scrolled), ready to be an area
  or get a rule; From or To takes a range for both. An address in work RAM switches the memory. The Memory page shows
  work RAM's bytes in that form too. Before, the rule editor took `$7E160E` for the last byte of memory. CPU addresses in
  the ROM (`$00:A37B`) aren't read. QA 96.

### UX-34: corrupt without resetting the game
- **Who:** Erik, with Claude (2026-12-29)
- **What:** a recipe that changes the ROM as it starts (paint, kept lines, *Once, when the run starts* on the ROM) resets
  the game, so it boots from the changed ROM. **Start by resetting the game**, in the panel and only there for such a
  recipe, is ticked as before; unticked, the game plays on from where it is. Kept in the recipe
  (`"reset_at_start": false`), and it counts from the next start. QA 95.

### UX-33: back to normal without stopping
- **Who:** Erik, with Claude (2026-12-29)
- **What:** **Reset to Normal and Continue Corrupting**, under *Normal, Stay Here*, cleans the ROM (paint, kept lines
  and switched-off functions included), the picture and the sound, and the rules go on from there: no stop, no reset of
  the game. The round arrows in a rule's row do it for that rule alone; greyed on the RAMs, where an old value can crash
  the game. The run isn't restarted, because a start with painted ROM bytes power-cycles the game. The panel is one row
  taller for it. QA 94.

### UX-32: the Memory page's picture stays put
- **Who:** Erik, with Claude (2026-12-28)
- **What:** nothing moves or resizes the picture by itself. Before, a long description of the byte under the mouse
  pushed it aside, and with *Row: Auto* could change how many bytes a row has. What the byte is has two lines of its own
  under the picture now, and that, the status line and the draft's status keep their size (`ui::FixedLines`: cut with
  "…", all of it in the tooltip). The paint bar's place is kept free when not painting, and holds **Value** and **Brush** too. QA 93.

### UX-31: calmer overlays in the Memory page
- **Who:** Erik, with Claude (2026-12-28)
- **What:** in Hex, Pixels and Tiles, every **Colour by** covers a byte by half at most, and what fades (Activity,
  Reads, Writes, Live) takes twice as long. A fading mark now goes all the way out: *Activity* used to leave a
  faint tint for over a minute. QA 92.

### UX-30: more contrast in the Memory page's Pixels view
- **Who:** Erik, with Claude (2026-12-28)
- **What:** with any **Colour by**, a byte's grey is its value: 0 black, 255 white (it was at most a fifth of
  that). *Plain* was white at 255 already. QA 91.

### UX-29: the rule editor's Area list follows the memory
- **Who:** Erik, with Claude (2026-12-28)
- **What:** **Area** lists only the areas in the memory picked above it, instead of every memory's. Memory can be
  changed with an area picked: that leaves the area. The recipe's own areas on *picture* and *sound* are listed
  too now. Also: the Mac's native menus ignore hidden rows, so what earlier tasks hid (the ops of *What*, the
  chips' settings, the Memory page's *Highlight*) was only greyed there; those lists open as Qt's own popup now
  (`ui::ownPopup`), which hides them and shows each entry's tooltip. QA 90.

### UX-28: try a rule from its editor
- **Who:** Erik, with Claude (2026-12-28)
- **What:** **Try** in the rule window fires the rule once in the running game. The next try, or closing, puts
  back what it changed; a crash within ten seconds goes back to just before it. The game plays on while you
  try, also when it pauses out of focus otherwise. Not for time echoes. QA 89.

### UX-27: Surprise Me
- **Who:** Erik, with Claude (2026-12-28)
- **What:** a button on the panel's start card, and in the menu beside Save, that starts a random starter: only
  the 12 that showed or sounded within 5 seconds on both games tried (no buttons, no ROM, no work RAM). QA 88.

### #54: viewers run the corruption
- **Who:** Erik, with Claude (2026-12-28)
- **What:** a **Viewers** page in the Workshop: Twitch chat, or any backend over a WebSocket, presses the
  recipe's buttons and more, one after another or by vote; who may do what is yours to set. Off by default.
  [How it went](./2026-12-28-viewers-plan.md#how-it-went). QA 87. Left: a stream overlay, signing in to Twitch, Crowd Control.

### UX-26: a recipe brings its triggers (M6 of the memory triggers)
- **Who:** Erik, with Claude (2026-12-25)
- **What:** shared recipes and kept moments carry the triggers they use; importing adds them without
  changing yours; the panel says when one is missing.
  [How it went](./2026-12-20-memory-triggers-plan.md#how-m6-went). QA 86.

### UX-25: a Triggers page in the Workshop
- **Who:** Erik, with Claude (2026-12-25)
- **What:** M3 of the memory triggers plan: the game's triggers in a list, each with a mark that is
  lit while it's true; **+ Trigger** from an address typed as RAM maps write it (`$7E0072`), edit,
  rename (recipes follow) and delete (recipes stay, and are named first).
  [How it went](./2026-12-20-memory-triggers-plan.md#how-ux-25-went). QA 84.

### UX-24 (#93): the sound chip's desk, and the rule editor on the two chips
- **Who:** Mikael, with Claude (2026-12-22)
- **What:** a **Sound** page in the Workshop: a slider for each setting, heard as it moves, its value in
  words, the eight voices with meters, *Only*, and **+** to make a rule from any of them. The rule
  editor on picture and sound: *Setting* with headings, no address rows, *Random value* in words and
  below 0; Memory can be changed with a setting picked. For every memory: no gap under a short
  page, and the summary never lies over the last row. The Workshop button reopens the last page,
  *Find* and *Explored* included. [How it went](./2026-12-22-sound-chip-plan.md#how-it-went). QA 76.

### UX-23: Base strength on reset in the Strength Map
- **Who:** Erik, with Claude (2026-12-19)
- **What:** a *Base strength on reset* tick, slider and number at the top of the Strength Map
  window: the strength the rule starts at each time corrupting starts (or re-rolls), so a
  map's changes don't carry over to the next run. Stopping leaves it where it got to. A new
  map gets it ticked at the rule's strength; older maps have it unticked (as before) until
  ticked. Kept in the recipe as `"strength_reset"`. QA 71, step 17.

### UX-22: Change in words for a Not held input
- **Who:** Erik, with Claude (2026-12-19)
- **What:** with **Not held** ticked, the Strength Map's Change choices and their tooltips say
  it: *Set while not held*, *Set on release*, *Add every frame not held*, and so on; unticked,
  as before. The chosen one stays chosen. QA 71, step 16.

### UX-21: Revert: strength map inputs that put a rule's changes back
- **Who:** Erik, with Claude (2026-12-19)
- **What:** **Revert** and **Revert while held** in a strength map's Change, by firing or by
  byte: the rule's own changes go back, newest first, all the way to normal if held long
  enough (hold Right to corrupt, Left to go back). Decisions:
  [the plan](./2026-12-19-strength-map-plan.md#revert-decided-ux-21-2026-12-19).
- **Files:** new `corrupt/revert_log.*`; `corrupt/strength_map.*`, `rule.h`, `engine.cpp`,
  `recipe_json.cpp`, `qt/src/StrengthMapDialog.*`, `Cockpit.cpp`, the tests.
- **How it went:** built as decided; the record is the extent of what the rule changed (it
  grows with the bytes touched, never the writes), 3 % slower on Super Mario World with
  90,000 bytes recorded. QA 71, steps 13-15.

### UX-20: Strength map inputs that count while not held
- **Who:** Erik, with Claude (2026-12-19)
- **What:** a **Not held** switch on a strength map entry: the input counts while it is up
  (grow while jump is held, shrink while it isn't). Plan: the
  [strength map plan's notes](./2026-12-19-strength-map-plan.md#2-an-inputs-absence-while-not-held).
- **Files:** `corrupt/strength_map.*`, `recipe_json.cpp`, `engine.cpp`, `qt/src/StrengthMapDialog.*`,
  `tests/corrupt/strength_map_test.cpp`, `tests/qt/cockpit_test.cpp`.
- **How it went:** a *Not held* checkbox column; a map now starts from the frame before's
  inputs, so a not-held input isn't a press the moment the run starts. QA 71, steps 11-12.

### UX-19: Strength maps: buttons that move a rule's strength
- **Who:** Erik, with Claude (2026-12-19)
- **What:** a **Map** button beside each rule's strength in the panel opens a *Strength Map*:
  entries of an input (a key or button, or the game pad's button on P1-P5 or any pad), a
  change (set while held, set, add, subtract, add or subtract while held) and a value (0-100,
  decimals). An icon on mapped rules. Plan: [strength maps](./2026-12-19-strength-map-plan.md).
- **Files:** new `corrupt/strength_map.*`, `qt/src/StrengthMapDialog.*`; shared: `corrupt/rule.*`,
  `engine.*`, `recipe_json.cpp`, `Cockpit.*`, `CorruptionSession.*`, `CorruptionControl.hpp`,
  `CorruptionDock.cpp`, `EmuApplication.*`.
- **How it went:** built as planned; the Map button became a compact one so rule names keep
  their room, and the main window now passes every key to the panel (only bound ones
  arrived before). Keys don't replay with a kept moment; pad buttons do. QA 71.

### UX-18: Pause and Play in the panel, with the hotkey
- **Who:** Erik, with Claude (2026-12-19)
- **Files:** `qt/src/Cockpit.*`, `tests/qt/cockpit_test.cpp`, an icon
  (`player-pause`); shared: `CorruptionDock.cpp` (the key and the hook),
  `EmuMainWindow.*` (a `setPaused` the hook calls).
- **Problem:** pausing the game takes the Emulation menu or knowing the key (P by
  default). The panel says *Paused · Emulation > Run starts it* but has no button.
- **Done when:** a **Pause** button at the top of the panel pauses and plays the game the
  way Emulation > Pause and Run do (the same pause, so the menu, the key and the button
  agree), says **Play** while paused, and shows the Pause/Continue hotkey when one is set
  (*Pause (P)*). Disabled with no game. Plan: the
  [Cockpit plan](./2026-11-02-cockpit-workshop-plan.md#pause-and-play-in-the-panel-ux-18-2026-12-19).
- **How it went:** one button under the game's name, Pause or Play with the key; the
  name got its own line (beside three buttons it was a few letters), and the panel's keys
  now follow Settings > Shortcuts without a restart. QA 70.

### UX-17: Areas that aren't rectangles, step 1: the shape in the engine
- **Who:** Erik, with Claude (2026-12-10)
- **Files:** engine: `corrupt/area_ops.*`, `recipe_json.cpp`, `rule.*`, `recipe_areas.*`,
  `tests/corrupt/`. No UX yet (Erik, 2026-12-10: the data structure first).
- **Problem:** an area is one run of bytes or one rectangle. A brushed or lasso shape needs a
  Where that is neither, and the areas plan calls it the larger change (every op's pick,
  the aim, validation).
- **Done when:** a shape of any bytes in one memory can be made, saved and read back in a
  recipe's areas, a rule and `regions.json` (old files unchanged), and asked what it holds.
  A plan section first, with the choice of representation. Drawing one comes later.
- **How it went:** `corrupt::Shape`, runs of bytes with a row width, in rules, a recipe's
  areas and `regions.json` (`"shape"`). Rules pick its bytes; area ops write only inside it.
  The app shows one as its size in bytes and keeps it through the rule editor. Drawing one is
  next (Later). QA 68.

### UX-16: Reorder areas and their rules by dragging
- **Who:** Erik, with Claude (2026-12-10)
- **Files:** `qt/src/AreasList.*`, `MemoryViewer.hpp` (`MemorySource`),
  `tests/qt/memory_viewer_test.cpp`; shared: `CorruptionSession.*`, `CorruptionDock.cpp` (a
  move each); engine: `corrupt/engine.*` (moving a rule or an area in the recipe)
- **Problem:** the Areas list's order is the recipe's order (rules fire top to bottom, so
  where areas overlap a later rule works on what an earlier one left), but nothing changes
  it: a rule added first stays first.
- **Done when:** dragging a rule within its area, or an area among the memory's areas,
  changes the recipe's order, saved with it; the list and the Recipe page show the new
  order. A plan section first, in the [areas plan](./2026-12-10-areas-plan.md).
- **How it went:** drag a rule among its area's rules, or a recipe's area above or below
  another (its rules move with it as a block); the game's areas and *Other paint* stay put.
  Live, no restart. QA 67, the areas plan's
  [How it went](./2026-12-10-areas-plan.md#how-it-went-ux-16-and-ux-17-2026-12-10).

### UX-8: The Recipe page in the main panel
- **Who:** Erik, with Claude (2026-12-10)
- **Files:** `qt/src/Cockpit.cpp`, `Workshop.cpp`, `WorkshopPages.cpp` (`RecipePage`);
  shared: `RecipeActions.cpp`, `CorruptionDock.*`
- **Problem:** saving and loading a recipe, and adding and removing rules, needs the
  Workshop window.
- **Done when:** the panel can load, save, add, edit and remove rules without the Workshop.
  This reverses part of #63's split, which kept the panel short enough to play beside
  ([plan](./2026-11-02-cockpit-workshop-plan.md)): write a plan section first that says
  what the panel gains and how it stays usable at its width.
- **Plan (2026-12-10):** written, three choices, A recommended:
  [The recipe without the Workshop](./2026-11-02-cockpit-workshop-plan.md#the-recipe-without-the-workshop-ux-8-proposed-2026-12-10).
  Erik chose A (2026-12-10). Since UX-5 the panel removes rules; what's
  missing is adding one and New, Save As, Share, Import.
- **How it went:** choice A. **+ Rule** and an arrow to the Recipe page on the Rules
  heading's row, and a **⌄** menu beside Save with New Recipe, Save As, Share and Import,
  all through `RecipeActions`. The Rules section now shows for a blank Untitled recipe too,
  or + Rule would be hidden when you start from nothing. No extra height; the narrowest
  panel still fits the row. Duplicating a rule stays on the Recipe page for now. QA 66,
  the plan's [How it went](./2026-11-02-cockpit-workshop-plan.md#how-it-went-ux-8-choice-a-2026-12-10).

### UX-7: Keep the game window on top
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** shared: `qt/src/EmuMainWindow.cpp` (the menu), `EmuConfig.*` (upstream's
  settings; keep the change small)
- **Problem:** when the Workshop or another app has the focus, the game window can end up
  behind it.
- **Done when:** a menu toggle, *Keep Game on Top*, keeps the game window above other
  windows and is remembered between launches. The Workshop and dialogs can still be used
  over it.
- **How it went:** Built in a worktree beside the others. View > Keep Game on Top is a
  checkable item under Fullscreen, remembered as KeepGameOnTop (one field and one line in
  EmuConfig). ui::keepOnTop sets the stays-on-top hint on the game window and on every
  window it owns (the Workshop, the guide, dialogs), each shown again where it was, and the
  dock gives it to a Workshop or guide made while it is on. So with it on, those float above
  other apps too. A Vulkan or OpenGL canvas is made again around the change, since the hint
  makes the native window anew; the Mac has only the Qt canvas, so that path hasn't run.
  Checked on the real Mac with a game running: the window's level goes up and back, a
  Workshop opened while on comes up above it, the setting survives a restart. Not checked:
  the Mac's full screen with it on (QA 64 step 4). Tests in ui_kit_test and workshop_test.
  QA 64.

### UX-5: A delete button on each entry of every list you fill
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/Cockpit.cpp` (the Rules table), `qt/src/WorkshopPages.cpp` (the Recipe
  page and *Also in This Recipe*), others found along the way, `tests/qt/cockpit_test.cpp`,
  `tests/qt/workshop_test.cpp`; shared: `CorruptionControl.hpp` if the Cockpit has no
  remove-rule action yet
- **Problem:** removing a rule from the main panel means opening the Workshop's Recipe page.
- **Done when:** every row of a list the player fills (rules, kept switches, changes,
  protects, pins, named areas, moments) has its own remove button on the row. A removal
  that loses work asks first or can be undone.
- **How it went:** ui::rowBin is a small frameless bin whose tooltip names what it removes;
  every line of a list the player fills ends in one. The panel's Rules (which had no way to
  remove a rule) and the Recipe page's Rules use RecipeActions::removeRule, which already
  asked. Also in This Recipe (switches, changes, protects, pins, paint) asks now too, since
  a pin or paint can't be had back with a click. Moments: each deletes its own file after
  the same question as before. The Areas list: each area, rule and Paint line has its own; a
  selection that isn't kept has none. The buttons that removed "the selected one" are gone
  (Recipe page, Also in This Recipe, Moments, the Areas heading), so there is one way to
  remove a line. A bin answers its click after the event (a queued call): removing the row
  deletes the button. Explorations are picked from a dropdown, not a list of rows, and keep
  their one button. Not done: the bin's icon stays dark on a selected row's highlight in the
  Fusion pictures. Tests in cockpit_test, workshop_test, memory_viewer_test. QA 63.

### UX-9: "It Soft Locked" beside "It Crashed"
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/Cockpit.cpp` (*It Crashed*), `WorkshopPages.cpp` (the Safety page's
  *It Crashed: Go Back*); shared: `CorruptionControl.hpp`, `CorruptionSession.*`
- **Problem:** a game that still draws but stops responding is not a crash in the
  player's words, but *It Crashed* is the only button.
- **Done when:** an *It Soft Locked* button sits beside *It Crashed*, does at least what
  it does (go back to before), and its tooltip says so.
- **Needs from another epic:** whether a soft lock should be recorded differently from a
  crash (crash map, blame). See *Ideas for other epics* below.
- **How it went:** Built in a worktree beside the others. It Soft Locked is its own action
  (CorruptionControl::markSoftLock, CrashGuard::mark_soft_lock) on the same path as It
  Crashed: the same manual signal, way back, blame, crash counts and journal format, so the
  crash map and the blame learn what they do from a marked crash. Only the words differ
  ("Soft lock: went back", "marked as soft locked" in the journal's text). In the panel the
  two buttons moved to a line of their own under the guard's line: beside its words, two
  buttons left the words no room at 360 px. No hotkey (It Crashed has none), and the remote
  page keeps only its It Crashed button. What a soft lock should teach differently stays
  open under *Ideas for other epics*. Tests in crash_guard_test, cockpit_test,
  workshop_test. QA 62.

### UX-6: Input fields refuse what isn't valid; clicking outside leaves a field
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/UiKit.*` (one helper for number fields), `RuleEditor.cpp`,
  `MemoryViewer.cpp`, the other pages with fields
- **Problem:** text fields take any characters and complain only on apply. Clicking empty
  space in a window doesn't take the focus out of a field.
- **Done when:** hex fields take only hex digits, number fields only digits, and values out
  of range clamp (UX-3). Clicking a window's background clears the focus from a field, in
  every window.
- **How it went:** Two helpers in UiKit. ui::numbersOnly gives a field a validator for what
  the recipe's number parser reads (digits, or hex after 0x or $, spaces around it so a
  pasted address goes in): a key or paste that doesn't fit changes nothing. ui::numberField
  adds a clamp on leaving, written the way it was typed (0x1FF becomes 0xFF). The rule
  editor's seven address fields take numbers only and keep UX-3's clamp to the memory; its
  four byte values (Fill, Freeze, the shift's fill, the bit mask) clamp to 0..255; the
  panel's seed and the Memory page's Go to take numbers only. The spin boxes already did
  both. Names and filters stay free text. ui::leaveFieldsOnClickAway is one event filter on
  the application, installed by the dock, so it covers every window including Snes9x's own:
  a click that wouldn't move the focus itself (background, words, and on the Mac buttons and
  checkboxes) clears it from a line of text or a number box, which takes what was typed as
  Tab does. A click in another window (a menu, a dropped-down list) is left alone, and so is
  the focus of anything that isn't a field. Tests in ui_kit_test (three cases, UX-6). QA 61.

### UX-10: Paint: grey out the options that don't fit the memory
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/MemoryViewer.cpp` (`overlay_combo`, paint tools),
  `tests/qt/memory_viewer_test.cpp`
- **Problem:** the highlight list shows every mode on every memory. Reads and Writes are
  WRAM only; Code, Data, DMA and Changes are ROM only. They are labelled that way but can
  still be picked.
- **Done when:** picking a memory greys out, with a tooltip saying why, the highlights and
  paint tools that don't apply to it. If the current highlight doesn't apply, the viewer
  switches to Activity.
- **How it went:** The list already left out the highlights a memory doesn't have
  (filterOverlays hides their rows), with two holes, which is how they could still be
  picked. The page opened on work RAM without filtering, so the ROM's highlights were
  offered until the memory was switched once; and a hidden row was still on, so the arrow
  keys and the wheel stepped onto it with the list closed. Now the filter runs from the
  start and the left-out entries are off too, each with a tooltip that says which memory has
  it. They stay hidden, not greyed, as in the rule editor (UX-4): a greyed row would only be
  seen by opening the list, where it is gone. No paint tool depends on the memory (the ROM's
  draft row already shows only there), so nothing changed there. Test: "the keyboard can't
  step onto a highlight...(UX-10)". QA 12 step 8.

### UX-4: Rule editor: only the options that apply to the chosen memory
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/RuleEditor.cpp`, `tests/qt/rule_editor_test.cpp`
- **Problem:** options that only work on some memory stay on screen for every memory, for
  example the *Code: the ROM only* ops in What, and the aim choices with their hint
  "choose rom (the game)".
- **Done when:** picking a memory removes the options that can't apply to it. If removing
  one would make a loaded rule's choice vanish, it stays, greyed, with a tooltip saying
  why (the UX pass found unexplained greyed controls confusing).
- **How it went:** Off the ROM the code options and their heading are no longer in What
  (hidden rows, and off, so the arrow keys and the wheel pass them); on the ROM they are
  back. The "choose rom (the game)" hint under Where is gone. The case the task feared, a
  loaded rule whose choice vanishes, was already handled for What (#69: it becomes Random
  value and a line says why), so that stays. The greyed-with-a-reason case is the memory
  list: a memory the game doesn't have (save RAM without a battery) is left out of Memory
  and of Copy from, and a loaded rule on one keeps it, greyed, with a tooltip saying the
  game has none. The Memory page's + Rule menu already left the code ones out. Tests: "What
  follows Where", "a memory the game lacks isn't offered...(UX-4)". QA 45 steps 1, 2, 9, 10.

### The areas plan, UX-11 to UX-15 (done)
The Where is picked on the Memory page's picture: plan and what was built differently in
[2026-12-10-areas-plan.md](2026-12-10-areas-plan.md).

### UX-15: Paint on an area
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/MemoryViewer.*`, `PixelView.*`, `AreasList.*`,
  `tests/qt/memory_viewer_test.cpp`; shared: `CorruptionSession.*`
- **Problem:** paint goes straight onto the memory: a stray stroke can cross the ROM, and
  nothing says which strokes belong together.
- **Done when:** Paint Mode needs a selected area and the brush writes only inside it;
  strokes are listed under their area; the draft, history, undo and crash watch (#66) work
  as before; *Select All, then Paint* does what paint does today.
- **Needs from another epic:** `Patch` knows its area (the plan's *Needs from the engine*).
- **How it went:** Paint Mode switches on only with an area picked, and keeps a bare
  selection as an area first (*Select All, then Paint Mode* is paint as it was). The brush
  is clipped to the area (`PixelView::setPaintClip`); the painted bytes are listed under
  their area as **Paint · N bytes**, and the bin forgets them. `Patch` was left alone: an
  area's paint is the patches inside its place, so overlapping areas both list them, and
  paint outside every area is **Other paint**. Imported pictures and the remote page's
  paint aren't clipped. While painting, Paint History takes the place of *What's where*.
  The draft, history, undo and crash watch are untouched. QA 60 steps 16-19.

### UX-14: Areas saved with their shape, in the recipe and the library
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/MemoryViewer.*`, `AreasList.*`, `RuleEditor.*` (Where picks an area);
  shared: `CorruptionSession.*`, `README.md` (the recipe and `regions.json` formats)
- **Problem:** a named area is two addresses: a rectangle loses its shape, and every named
  area goes to the shared library.
- **Done when:** an area is saved in its recipe with its rectangle; **Keep for This Game**
  copies it to the library, where it keeps its shape too; old recipes and libraries load
  unchanged.
- **Needs from another epic:** the engine changes in the plan's *Needs from the engine*
  (areas in `Recipe`, the rectangle in `regions.json`).
- **How it went:** the engine part landed first (`3369ca51`: `Recipe::areas`, `Rule::area`,
  `Region` with its rectangle in `regions.json`). In the app, the rule editor's **Area**
  lists the recipe's areas and the game's; a rule on one takes its place and shape and
  follows it. The bookmark is **Keep for This Game**. README has both formats. The open
  choice in the plan (an area is the recipe's until kept, rather than shared when named)
  is built the recipe-first way and still wants Mikael's and Erik's word. QA 60 steps 9, 13
  and 15.

### UX-13: Draw an area, name it at once, add a rule to it
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** as UX-12, and `qt/src/RuleEditor.*` (*More…* opens it on the area)
- **Problem:** *New Rule from Selection…* opens the whole rule editor, and naming a
  selection is a separate button and a dialog.
- **Done when:** letting go of a drag adds the area to the list with its name open for
  typing (Return keeps it, doing nothing keeps the made-up name); **+ Rule** offers all of
  What, adds the rule with defaults and shows that op's settings in place; a typed From and
  To still works.
- **How it went:** a drag draws a rectangle (Alt-drag a run), and on letting go the place is
  the list's first line with its name open. Return keeps it (typed or made-up); a typed
  name is kept even when the next drag starts; a place nobody named or used is replaced by
  the next selection, so looking around leaves nothing behind (the plan said the made-up
  name is kept by doing nothing: that filled the recipe with areas). **+ Rule** lists the
  rule editor's What groups; it opens a short rule editor (that op's settings, When, How
  Much, one line for the place) rather than settings inside the list: every op's page
  already lives in the editor. **More…** is the whole editor on the area. *New Rule from
  Selection…* and *Name Selection…* are gone. QA 60 steps 2-10.

### UX-12: The Areas list beside the map
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/MemoryViewer.*`, `PixelView.*`, a new `AreasList.*`,
  `tests/qt/memory_viewer_test.cpp`, `tests/qt/ui_tour.sh`; shared: `CorruptionControl.hpp`
  if rule on/off and Strength aren't reachable from the page
- **Problem:** a rule's place can't be seen on the map, and the map doesn't say what is
  done where.
- **Done when:** the list shows, for the memory viewed, every area the recipe uses (rules
  by their range, paint) with its operations under it; each rule has on/off and Strength;
  each area is outlined and named on the map; clicking either selects the other; a name is
  changed in place (double-click or F2).
- **How it went:** `AreasList` sits above *What's where*: the recipe's areas, the places of
  rules without one (named for the first rule), the game's areas (bookmark), loose paint.
  Rule lines have the box and a Strength spin box; areas are outlined and named on the
  picture (the picked one in the highlight colour), and a click on either picks the other.
  Names are changed in place (double-click or the pencil). The Workshop still narrows to
  900: the list's buttons are split over its heading and foot. A rule's line is cut short
  at the default width (its tooltip has all of it). QA 60 steps 1, 6, 8, 11, 12, 14.

### UX-11: Memory page: Pixels by default, Select All, the view remembered
- **Who:** Mikael, with Claude (2026-12-10)
- **Files:** `qt/src/MemoryViewer.cpp`, `PixelView.*`, `tests/qt/memory_viewer_test.cpp`
- **Problem:** the Memory page opens in Hex, and selecting a whole ROM means dragging from
  its top to its bottom.
- **Done when:** the page opens in Pixels the first time and in the view last used after
  that; **Select All** selects the whole memory in every view.
- **How it went:** the page opens in Pixels; the app keeps the last view in its settings
  (`MemoryView` under `[Corruption]`) and the dock hands it to the page. **Select All** sits
  beside *New Rule from Selection…*, with Cmd+A, and selects without scrolling (a select
  normally jumps to its first byte, which threw a ROM back to its top). Tests that relied on
  Hex now ask for it. QA 12 steps 1, 9 and 10.

### UX-3: Rule editor: From and To clamp to the memory's range
- **Who:** Mikael, with Claude (2026-12-09)
- **Files:** `qt/src/RuleEditor.cpp`, `tests/qt/rule_editor_test.cpp`
- **Problem:** From and To are plain text checked only on apply (`number(first_edit,
  "from", 0, UINT32_MAX, ...)`), so an address past the end of the chosen memory is only
  caught late, or not at all.
- **Done when:** on leaving the field, an address past the memory's end becomes its last
  byte and one below its start becomes the first. The same holds for every number field
  with a range (see UX-6).
- **Also (Mikael):** switching the memory (wram, rom, vram...) sets From and To to that
  memory's first and last byte.
- **How it went:** `clamp_address` in `RuleEditor.cpp` runs on `editingFinished` for From
  and To, the fixed swap addresses and the stamp source (against Where's memory) and the
  copy source (against its own memory). Text that isn't a number, and a memory the game
  doesn't have, are left to the error line. Picking a memory fills From and To with its whole
  range, using the game's real sizes (a 1 MB ROM gives 0xFFFFF). It hooks `activated`, which
  only a person's pick fires, so loading a rule or a named region keeps that rule's range.
  Test: "From and To clamp...(UX-3)". QA 45 steps 6-8.

### UX-2: Tooltips on everything
- **Who:** Erik, with Claude (2026-12-09)
- **Files:** every file in the UX lane; `qt/src/UiKit.cpp` (`ui::audit`)
- **Problem:** many controls have no tooltip. The UX pass counted 58 controls and 2
  tooltips in the rule editor; more controls came after.
- **Done when:** every control in the Cockpit, the Workshop pages, the rule editor and the
  memory viewer has a tooltip, and `ui::audit` (which today checks only icon-only buttons
  and unnamed inputs) reports any control without one, so a new one can't slip in. The
  rule is in CLAUDE.md.
- **How it went:** `ui::audit` now also lists every button, checkbox, field, slider, list,
  table and link without a tooltip, and every combo box entry without one (separators,
  table headers, a table's cell editor and OK/Cancel are left out). Every window's test
  already asserts the audit is empty, and the tour writes it to `audit.txt`, so a new
  control without a tooltip fails a test. Turning it on found 178 gaps (most of them
  dropdown entries); all are filled: `ui::itemTips` sets a combo's entry tips in order,
  `targetTip` says what each memory holds (rule editor and viewer), lists made from data
  (recipes, named areas, explorations) build theirs from it, and `IntensitySlider` passes
  its tooltip to its slider. The tour on Super Mario World: `audit.txt` empty. QA 59.

### UX-1: A tooltip on every entry of the rule editor's What list (highest priority)
- **Who:** Erik, with Claude (2026-12-09)
- **Files:** `qt/src/RuleEditor.cpp`, `tests/qt/rule_editor_test.cpp`
- **Problem:** the What list (`op_combo`) has one tooltip for the whole list ("What to do
  to each picked byte"). Its entries and their group headings (Bytes; Areas, like a
  picture; Code: the ROM only) say nothing about what they do.
- **Done when:** hovering each entry in the open list shows one or two plain sentences on
  what it does to the game and which memory it works on. A test checks that every op item
  has `Qt::ToolTipRole` text.
- **How it went:** `op_tip` in `RuleEditor.cpp` gives each op two lines: what it does to
  the game (worded as in GUIDE.md), then which memory it works on. The three headings say
  what their group is for. A greyed code op keeps its own tip and adds why it is greyed
  (before, the greyed ones only said to choose rom). Plain text with line breaks, since a
  plain tooltip doesn't wrap: the longest is about 480 px wide. The test checks every entry
  on work RAM and the ROM (none empty, none just its label, no two alike) and saves the two
  longest tips as pictures (`rule-editor-what-tip-*.png`). QA 45 step 5.
