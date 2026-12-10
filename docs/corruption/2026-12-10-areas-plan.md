# Areas: choose the Where on the pixel map (plan, UX-11 to UX-15)

Status: planned, 10 December 2026. Nothing is built. Written from a talk with Mikael; Erik
to read it before work starts, because it changes how paint works and what the shared
library holds.

## What's wrong now

**The Where is the hard part of making a rule.** The rule editor asks for a memory and two
addresses. Nobody knows addresses; people know what they see in the Memory page's pixel
view.

The pieces to work from the picture exist, but they don't join up:

- The pixel view selects a rectangle (Alt-drag), but Hex is the default view.
- *New Rule from Selection…* opens the whole rule editor, and from then on the rule is
  addresses again. The selection is gone from the screen.
- *Name Selection…* keeps a named area, but a named area is only a first and a last byte
  (`Regions = std::map<std::string, AddressRange>`): a rectangle's row width, width and
  height are lost.
- Paint works on its own, straight onto the memory, with nothing tying it to a place.

Mikael's ask: *create selections based on the visual pixel map (also pixel should be
default)... Then ON those selections (layers like in Photoshop) one could apply any modifier
that is region based.* A typed From and To must stay possible.

## The design

### An area is the Where, and only the Where

- An **area** is a place in one memory: a rectangle drawn on the pixel map, the whole
  memory (**Select All**), or a typed range. Rectangles first; other shapes later.
- **Everything done to an area is an operation on it.** A rule is one kind: it keeps its
  What, When and How Much exactly as today, and only how its Where is chosen changes. Paint
  is the other kind.
- An area can hold several operations: two rules and some paint, say.
- All of What is offered on an area, grouped as in the rule editor (*Bytes*, *Areas, like a
  picture*, *Code: the ROM only*), not just the area ops.

In Photoshop's words: the area is the selection, a rule is an adjustment layer on it, its
on/off box is the eye, and Strength is the opacity.

### The Areas list, beside the map

The Memory page gets a list beside the pixel view:

```
Areas in rom                          [Select All]
▾ title screen tiles        0x12000  64 x 32
    ☑ Shift right 2, every 30 frames      80 %
    ☑ Paint · 3 strokes, 54 bytes
▾ Area 2                    0x40000  16 x 16
    ☑ Random value x3, every 90 frames   100 %
  [+ Rule ▾]  [Paint]
```

- It lists the areas of the memory being viewed; choosing another memory changes the list.
  The Recipe page still shows every rule of the recipe in one place.
- Each area is outlined on the map, with its name beside it. Clicking a row selects the
  area on the map and scrolls to it; clicking an outline selects its row.
- Each rule row has its on/off box and Strength, and opens the full rule editor on a
  double-click. **+ Rule** on the selected area is a short What menu; picking one adds the
  rule with that op's defaults and shows its few settings in place. The full editor is
  behind **More…**.
- The list's order is the recipe's order: rules fire top to bottom, so where areas overlap,
  a later rule works on what an earlier one left. Dragging to reorder comes later.

### Naming an area, at once

Mikael: *one needs to be able to name a layer. And it should be easy to do that right after
selecting it. It shouldn't be hidden.*

- Letting go of a drag adds the area to the list with its **name open for typing**: the
  cursor is in it and the made-up name (*Area 2*) is selected, so typing replaces it and
  Return keeps it. No dialog and no button to find.
- Doing nothing keeps the made-up name; the next click or drag works as usual. Naming is
  never a step in the way.
- Later: double-click the name, or F2, to change it. Rules that use the area follow.
- The name is drawn on the map beside the outline, so a named area is found by reading.

### Areas live in the recipe; the library is a choice

- An area belongs to the recipe it was drawn in and is saved with it.
- **Keep for This Game** on an area copies it into the game's shared library (what a named
  area is today), where every recipe and the other person can use it. Library areas are
  listed under the recipe's own, and using one copies nothing: the rule points at it by
  name, as `Rule.region` does today.
- *Open choice, for Mikael and Erik:* we first agreed that naming an area shares it. With
  naming made this easy, almost every area gets a name, and the shared library would fill
  with *test* and *Area 7*. This plan therefore splits the two: a name is local, sharing is
  one click. Say if naming should share after all.

### Paint is an operation on an area

- **Paint needs a selected area.** With none selected, Paint Mode says to draw one or press
  Select All.
- **The brush only writes inside the area**, as a selection does in a drawing program. A
  stray stroke can no longer run across the ROM. *Select All, then Paint* is today's
  behaviour.
- Paint keeps its own timing, which is not a rule's When: other memories are written as you
  drag; the ROM is drafted and goes in with Apply Paint, at once when a game is running, and
  again at the start of every run. The draft, the history, undo and the crash watch (#66)
  stay as they are.
- A stroke belongs to the area it was painted in, and is listed under it.

### Old recipes, and moving an area

- **Nothing is converted.** A rule with a typed range shows as an area made from that range,
  named after the rule; rules with the same range share one. Paint from before this shows
  under a whole-memory area. The recipe file changes only when something is added.
- **A rectangle belongs to the row width it was drawn at.** At another row width it is drawn
  as the stripes it really is, and the list says *drawn at 64 a row* with a button to go
  back to that width.
- **Moving or resizing an area moves its rules.** Paint stays where it was written: those
  bytes are already in the game.
- **A typed range stays.** The rule editor's Where keeps Memory, From and To; an area with
  typed addresses is made there, or by editing an area's numbers in the list.

## Steps

Each is a UX task, taken in order. 1 to 3 change nothing a recipe means; 4 and 5 need the
engine.

1. **UX-11: Pixels by default, Select All, and the view remembered.** Small, and useful
   with nothing else.
2. **UX-12: The Areas list**, showing what recipes already hold (rules by range, paint),
   outlines and names on the map, on/off and Strength, naming in place.
3. **UX-13: A rule from an area**: the What menu, settings in place, *More…* for the full
   editor. Drawing an area and naming it at once.
4. **UX-14: Areas in the recipe and the library with their shape.** Needs the engine: see
   below.
5. **UX-15: Paint on an area**: the brush kept inside, strokes listed under their area.
   Needs the engine.

Later, each with its own plan section: shapes other than rectangles, an eraser, reordering.
The earlier backlog items *Paint layers* and *A painted area as a named area* are this
plan.

## Needs from the engine

Outside the UX files (`corrupt/`, `tests/corrupt/`), to be asked for, not made in a UX task:

- **Areas in the recipe.** `Recipe` gains a list of areas: name, memory, first and last
  byte, and the rectangle when there is one. A rule names its area the way it names a
  library region today (`Rule.region`), and the range is filled in when the recipe loads.
  An old recipe has no list and loads as it does now.
- **Library areas keep their shape.** `regions.json` entries gain the optional rectangle;
  an entry without one is a plain range, so old files load unchanged.
- **Paint knows its area.** `Patch` gains an optional area name, so the list can group
  strokes; a patch without one is whole-memory paint. Applying patches doesn't change.
- **Not needed yet:** a Where that is neither one range nor one rectangle. That comes with
  other shapes, and it is the larger change (every op's pick, the aim, `validate_rule`).

## How it will be checked

- Unit tests with fakes for the recipe and library changes: an old recipe and an old
  `regions.json` load and save unchanged; a rule follows its area when the area is renamed,
  moved or deleted (deleting writes the range into the rule, as `delete_region` does).
- Offscreen Qt tests for the list: drawing adds a row with its name being edited; Return
  keeps it; on/off and Strength reach the recipe; the brush writes nothing outside the area.
- The UI tour gets shots of the list, empty and with a real library's recipe, light and
  dark.
- QA steps for each task; GUIDE.md's *Where* and Memory sections are rewritten around
  areas.

## How it went

Built 2026-12-10, in the order of the steps: UX-11 (`95cf6deb`), the engine part
(`3369ca51`), then UX-12 to UX-15 together, because the list, naming, + Rule and paint are
one widget (`qt/src/AreasList`) and one set of tests.

What was built as planned: the Areas list beside the picture, the selection listed first
with its name open the moment the mouse lets go, + Rule with every What, on/off and Strength
on each rule's line, outlines and names on the picture, areas in the recipe (`"areas"`,
`"area"`), rectangles in `regions.json`, Keep for This Game, paint only inside a picked
area, old recipes shown by their rules' places without converting anything.

What was built differently, and why:

- **Doing nothing doesn't keep an area.** The plan kept the made-up name when the name
  field was left alone. Tried, it filled the recipe with *Area 1..N* while just looking
  around. Now Return keeps it, typing a name keeps it (even when the next drag starts
  before Return), and adding a rule or painting keeps it. A bare selection is replaced by
  the next one.
- **+ Rule opens a short rule editor**, not settings inside the list. Each op's settings
  page already exists in the rule editor, with its checks and summary; the short form hides
  Where and the What list and keeps the rest. The left column is also too narrow for them.
- **`Patch` has no area name.** An area's paint is the painted bytes inside its place.
  Nothing in the engine changed for paint, old recipes need no conversion, and moving an
  area doesn't have to move bytes. The cost: overlapping areas list the same bytes, and
  paint outside every area gets its own line (*Other paint*).
- **A drag is a rectangle, Alt-drag a run** on the Memory page (the other way round before),
  since rectangles are what areas mostly are. `PixelView` alone keeps the old way.
- **Picking a rectangle sets the picture's row width** to the one it was drawn in; at
  another width it's drawn as the stripes it is.
- The old *Named areas* list and its three buttons, and *New Rule from Selection…*, are
  removed; the game's areas are in the same list with a bookmark.

Checked: 642 engine tests, 67 real-core tests, 209 Qt tests (10 new for areas, in `memory_viewer_test.cpp`),
both also under AddressSanitizer; the UI tour (`06a`-`06c`, `10b`), `audit.txt` empty. No
`corrupt-smoke` numbers: nothing about how rules run changed.

Left open:

- **The naming choice** above (an area is the recipe's until *Keep for This Game*) is built
  that way and waits for Mikael and Erik to say whether naming should share instead.
- Imported pictures and the remote page's paint aren't clipped to an area.
- A rule's line in the list is cut short at the Workshop's default width.
- Other shapes than a rectangle (lasso, several pieces) need the larger engine change
  noted under *Needs from the engine*.

## Shapes other than rectangles, step 1: the shape in the engine (UX-17, 2026-12-10)

Erik asked for the data structure first; drawing a shape (a brush, a lasso) comes after, with
its own section. What this step builds: a shape of any bytes in one memory that a rule, a
recipe's area and a game's named area can be, saved and read back, and that the engine runs.

### How a shape is held: three ways weighed

1. **A bit per byte over the shape's bounds.** Simple to ask "is this byte in it". But a
   shape stretched across the ROM's picture is a bit per ROM byte (up to 512 KB per area),
   picking the k-th byte needs a rank index on top, and in a recipe it would be a base64
   blob: no diff in the shared library says what changed.
2. **A rectangle and a mask of its cells.** Area ops (Shift, Flip, Filter) fit it at once,
   but it's tied to one row width, and it's a blob in the file too.
3. **Runs of bytes (chosen).** The shape is its bytes as sorted runs `[first, last]` that
   don't touch, plus the row width it was drawn at. A typed range is one run; a rectangle is
   one run a row; a brushed or lassoed shape is one or a few runs a row. Asking "is this
   byte in it" and "which is its k-th byte" are binary searches; joining a brush stroke or
   taking one out (an eraser) is a merge of two sorted lists. In a recipe the runs read like
   ranges.

So `Shape` (in `area_ops.h`) is a value: its runs, kept sorted and joined by whoever makes
one (`Shape::of_runs`, `of_offsets`, `of_rect`), the count before each run for picking, and
`row`, the row width it was drawn at (0 when none). `Region` and `Rule` get an optional
`shape` beside `rect`; a place is a run of bytes, a rectangle or a shape, never two. Its
`first` and `last` are the shape's first and last byte, so everything that reads a place as
a range (validation, the aim's bounds, sorting) still works on its bounds.

### What the engine does with one

- **Picking bytes** (Random value, Add, Flip bits...): among the shape's bytes only, as a
  rectangle picks among its cells.
- **Area ops** work on the shape's bounding rectangle at its row width (a single row when it
  has none) and **only write inside the shape**: like a selection in a drawing program, a
  Shift may bring bytes in from outside it, but never changes one there.
- **Aimed ROM rules** keep only the aimed bytes inside the shape.
- The explorer's mutation that moves a rule's range leaves shapes alone, as it does
  rectangles; a range rule that a ROM size clips (`fit_aimed_ranges`) is never a shape.
- **Paint in an area** counts the painted bytes inside the shape.

### In the files

```json
"shape": { "row": 64, "runs": [ [ "0x1200", "0x120F" ], [ "0x1240", "0x1251" ] ] }
```

In a rule (with its `target`), in a recipe's `areas` and in `regions.json`, in place of
`range` or `rect`. `row` is left out when it's 0. A file without shapes reads and writes as
before. A big shape is many short lines; if that ever gets in the way, a compact form can
come later without changing `Shape`.

### Not in this step

- Drawing one, and showing one: until then the app shows a shape as its bounds, and the rule
  editor keeps a rule's shape as long as From and To aren't changed.
- Several memories in one shape: a shape is in one memory, as every place is.

## Reordering by dragging (UX-16, 2026-12-10)

Rules fire top to bottom, so where areas overlap, a later rule works on what an earlier one
left. The Areas list shows each area's rules in that order, but nothing changed it.

- **Drag a rule up or down within its area** (or within a place nobody named): it moves in
  the recipe to just before or after the rule it's dropped on. Dropping it on another area
  would move it there, which is a different change; the list doesn't take that drop.
- **Drag an area among the recipe's areas** (the game's areas and *Other paint* don't move:
  their order isn't the recipe's): the area moves in the recipe's list, and its rules move as
  one block, to just before the first rule of the area now below it (or just after the last
  rule of the area now above it). Other rules keep their order.
- In the engine, `Engine::move_rule` turns the rules and everything kept beside them by index
  (ids, runtimes, mutes, the log) without a restart, like the other live edits; a rule's
  runtime follows it by its id. A rule's index is part of each firing's random draw, so after
  a move the moved rules draw differently: the recipe replays as it is now, not as before.
- The Recipe page and the panel show the new order, since they list the recipe.

### How it went (UX-16 and UX-17, 2026-12-10)

Built as planned, the same day.

- **The shape** (`corrupt::Shape` in `area_ops.h`): runs kept sorted and joined, the count
  before each run for picking, and the row width. `Region` and `Rule` carry an optional
  `shape`; `place_of`/`set_place` copy it, `set_rect` drops it. A place that's both a
  rectangle and a shape is an error. 13 engine tests (`shape_test.cpp`): joining, picking,
  bounds, area ops writing only inside, validation (an area op on a shape whose rectangle
  runs past a memory's short last row is refused), aim, and recipe, area and `regions.json`
  round trips, old files unchanged.
- **Found on the way:** the rule editor would have kept a stale shape when From or To was
  typed anew; it now keeps the shape only while the memory and both ends are unchanged.
- **Reordering:** `Engine::move_rule` and `move_area` through one `reorder_rules`, which
  permutes the rules and everything kept by index (ids, runtimes, mutes, the log's
  `rule_index`); what's kept by id (aimed bytes, swaps, kills, the crash guard's counts,
  snapshots) follows by itself. 5 engine tests, one Qt test that sends real drag and drop
  events to the list (Qt 6 delivers a move or a drop only after a drag-enter was taken, so
  the list takes a drag of its own lines and decides per line while hovering).
- Checked: 666 engine tests, 68 real-core tests, 222 of 226 Qt tests (the 4 that fail
  expect a decimal point and fail the same way without these changes, on a Mac set to
  decimal commas), both also under AddressSanitizer; the UI tour, `audit.txt` empty. No
  `corrupt-smoke` numbers: no recipe of the test games has a shape, and reordering changes
  only recipes someone reorders.

Left open: drawing a shape (a brush, a lasso; an eraser on an area's outline), showing one on
the picture as itself, and a compact form in the file if big shapes make recipes too long.
