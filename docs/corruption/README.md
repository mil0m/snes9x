# Corruption in Snes9x

This fork of Snes9x corrupts games while you play them: their working memory, graphics,
sound or the ROM itself, from **recipes** you can save, replay and share, with a **crash
guard** that rolls back and plays on when the game falls over.

**How to use it: [the guide](./GUIDE.md).** It's also in the app, under **Guide** in the
Corruption panel. Start with its first section; it takes a minute.

## Build and run

```sh
./build-mac.sh qt        # macOS; needs: brew install qt pkgconf libpng ninja
build/qt/snes9x-qt path/to/game.sfc
tools/make-mac-launcher.sh   # once: "Snes9x Corruptions" in ~/Applications (Spotlight, Dock)
```

The launcher keeps itself current: when the clone has commits the build doesn't (after a
`git pull`, or a feature just landed), it rebuilds first, says so in a notification, and then
opens. If that build fails it says so and opens the last one that built.

**Windows:** every push to `master` builds the app on GitHub (`.github/workflows/windows.yml`,
MSYS2 clang with its Qt); the run's page has a zip (*Artifacts*) with `snes9x-qt.exe` and
everything it needs. Unzip it anywhere and run the exe. Building it yourself: the same steps in
an MSYS2 CLANG64 shell, with `-DSNES9X_SYSTEM_QT=ON`.

On Linux, build `qt/` with CMake as upstream Snes9x does. The corruption code
is plain C++20 with no extra dependencies.

## The library

Recipes, named areas, crash maps, code maps and save backups live in a **library** folder
(the panel's **More > Choose the Library Folder…**). Each game gets a folder named after its
ROM title and the first 8 hex digits of its SHA-256, like `FF6 T-Edition 2016 [6c288894]/`:

| File | What it is |
|---|---|
| `recipes/*.json` | Recipes, and `*.anchor.frz` next to them: their start moments |
| `regions.json` | Named areas |
| `triggers.json` | Memory triggers (#90): names for conditions on the game's memory |
| `crashmap.<you>.json`, `codemap.<you>.bin` | What the crash guard and the code map learned; one file per person, everyone's added up when the game loads |
| `states.<you>.json` | The state variables' raw notes: which bytes of work RAM the game picked its routines by, and the values they held; one file per person, merged like the others |
| `jumps.<you>.json`, `calls.<you>.json` | The jump tables and the functions (call graph) the tracer learned; one file per person, everyone's merged when the game loads |
| `names.<you>.json` | Your names for the game's functions (*gravity*); everyone's shown, with who named it |
| `knobs.<you>.json` | The game's knobs you found (#126): numbers in the ROM that are speeds or places, with your names for them; their pictures are in `knobs/` |
| `journal.<you>.jsonl` | Every crash, recovery and give-up, one JSON line each |
| `save-backups/` | Copies of the game's battery save (git-ignored) |

To play with a friend, the library can be a shared git repository (ours is
`github.com/mil0m/snes9x-corruptions`): commit and pull like any repo; Snes9x never runs git
itself. For a single recipe, **More > Share…** is simpler.

### Playing together live (a library that syncs while you play)

So nobody has to push and pull during an evening's play, the library folder can be synced
live with [Syncthing](https://syncthing.net) (free, no account, encrypted) through a computer
that's always on, which also holds the git clone:

1. Install Syncthing on the always-on computer and on each player's computer.
2. On the always-on computer, share the git clone of the library as a Syncthing folder;
   add each player's computer and accept it there. Each player points Snes9x's library
   (**More > Choose the Library Folder…**) at their synced copy.
3. Copy [`tools/library/stignore`](../../tools/library/stignore) to `.stignore` in the folder
   on every computer: git's own files, ROMs, battery saves and save backups stay local.
4. While you play, each app picks up the others' learned files every 30 seconds (crash maps,
   code maps, jump tables, functions, names) and the recipe list follows when someone saves
   one. Every file but recipes is one per person, so nothing collides; if two people change
   the same recipe at once, Syncthing keeps both and the panel says so.
5. When the evening is over, run the library's `tools/push.sh` (a copy of
   [`tools/library/push.sh`](../../tools/library/push.sh)) on the always-on computer: it
   commits what's new and pushes it, and lists any conflict copies to look at.

To try it on one computer, run two copies of the app with different `SNES9X_PLAYER` names
and the same library folder.

## Recipe format

```json
{
  "format": 1,
  "name": "Palette drift",
  "notes": "Free text.",
  "seed": 1002,
  "rules": [
    {
      "name": "drift",
      "target": "cgram",
      "range": [ "0x0000", "0x01FF" ],
      "op": { "type": "add", "min": -2, "max": 2 },
      "when": { "every_frames": 30 },
      "count": 4
    }
  ]
}
```

Numbers can be JSON numbers or `"0x…"` hex or decimal strings. Unknown keys are errors,
so typos fail loudly.

**`target`**: `wram` (128 KB), `sram` (battery save RAM; needs an explicit range), `vram`
(64 KB), `oam` (544 B sprite table), `cgram` (512 B palette), `aram` (64 KB sound CPU RAM),
`rom` (the game itself, up to 8 MB; needs an explicit range), `picture` (51 B: what the
picture chip is told, one setting a byte, 0 = as the game set it; used only while a frame
is drawn, so it can't crash the game. A setting or group is named by its name as the
`range`, e.g. `"range": "Whole picture: sideways"`, `"Slabs"`, `"Every setting"`; the names
and offsets are in [the picture chip plan](2026-12-15-picture-chip-plan.md) and never move),
`sound` (41 B: the same for what you hear, played by a second sound chip, so it can't crash the
game either; `"Whole sound: pitch"`, `"Voice 3: instrument"`, `"Echo"`; [the sound chip
plan](2026-12-22-sound-chip-plan.md)), `cpu` (9 B: what the processor gets wrong, 0 = nothing; `"Sums: wrong by"`,
`"Wrong places"`; this one can crash). For settings that go both ways, `random`'s `min` and
`max` may be below 0 (-128 to 255 everywhere): `-1` is the byte 255, one step the other way.

**`range`**: `[first, last]` inclusive, relative to the target (`wram` `0x0400` is
`$7E:0400`), a name from the game's `regions.json`, or left out for the whole target.
Or **`rect`** instead: `{ "start": "0x1000", "row": 64, "width": 16, "height": 32 }`, a
rectangle with its top-left at `start`, in rows of `row` bytes. Or **`shape`** (UX-17):
`{ "row": 64, "runs": [ ["0x1010", "0x1013"], ["0x1050", "0x1057"] ] }`, any bytes, as
`[first, last]` runs (in any order; they are sorted and joined when read) and the row width it
was drawn at (`row`, optional). Per-byte ops pick among its bytes; area ops work on the
rectangle around it in rows of `row` and only change bytes inside it.

**`areas`** (optional, beside `rules`): the recipe's own named places, drawn on the Memory
page. Each has a `name`, a `target` and a `range`, a `rect` or a `shape`, as above. Their
order, and the rules', is the order rules fire in (UX-16: dragging in the Areas list changes it):

```json
"areas": [ { "name": "title tiles", "target": "vram", "rect": { "start": "0x1000", "row": 64, "width": 16, "height": 32 } } ],
"rules": [ { "name": "slide", "area": "title tiles", "target": "vram", "rect": { … }, "op": { "type": "shift", "dx": 1 }, … } ]
```

A rule with **`area`** is on that area: the area says where, and the rule's own `range` or
`rect` (written too, so the file reads on its own) must be the same place; an unknown name
or another memory is an error. Area names follow the region-name rules below. Paint isn't
tied to an area in the file: the painted bytes inside an area's place are its paint.

**`op`**, by `type`:

| type | fields | does |
|---|---|---|
| `add` | `min`, `max`, `mode` (`wrap`/`clamp`) | adds a random delta |
| `random` | `min`, `max` (0–255) | writes a random value |
| `bitflip` | `bits` (1–8) or `mask` | flips random bits, or XORs |
| `swap` | `a`, `b`, `width` (1–2) | swaps a↔b, or each picked byte with a random one |
| `copy` | `from` {`target`, `range`} or region, `length` | copies a block from a random spot in `from` |
| `freeze` | `value` (optional) | holds a value, or whatever was there when first hit |
| `follow` | `from` {`target`, `range`}, `width` (1–2), `how` (`scaled`, `same`, `moves`), `min`, `max` (−128–255), `low`, `high` (optional), `times` (−16–16) | #102: follows the value at `from`. `scaled`: `min` at its lowest to `max` at its highest, learned while it runs unless `low` and `high` say them. `same`: the value itself. `moves`: each picked place changes as the value does, `times` as far. Not on `rom`, nor with `at_load`; for following, `every_frames` 1 and `pick` `sticky` |
| `shuffle` | `window` (2–256) | permutes the bytes after each picked address |
| `shift` | `dx`, `dy`, `wrap` (default true), `value` (fill when not wrapping) | moves the whole area |
| `flip` | `axis` (`horizontal`, `vertical`, `both`) | mirrors the whole area |
| `levels` | `curve` (`invert`, `posterize`, `threshold`, `gamma`, `contrast`), `amount` | remaps every value |
| `filter` | `kernel` (`blur`, `sharpen`, `median`, `emboss`, `edges`, `max`, `min`) | 3×3 over the area's rows |
| `stamp` | `from` (the source's top-left) | copies a same-sized region onto the area |
| `fill` | `value` | sets the whole area |
| `opcode_swap` | | `rom`: an instruction becomes another of the same length and addressing mode |
| `branch_flip` | | `rom`: a conditional branch goes the other way |
| `nop_out` | | `rom`: the whole instruction becomes NOPs |
| `pointer_swap` | `reach` (`seen`, default, or `likely`), `mutual` (default false) | `rom`: a jump table entry gets another routine its dispatcher went to; `count` is entries |
| `echo` | `frames_ago` (1–600, default 60) | wram, sram, vram, oam, cgram, aram: the whole place gets what it held that many frames ago; `intensity` below 1 is the chance that it happens; not with `at_load` |
| `state_jump` | `engine` (optional: the ROM offset of one jump, `"0x01100E"`; else any) | `wram`: a state variable gets another value it has held, picking another routine; `count` is variables |
| `word_swap` | `scramble` (default false) or `say` (your words, `"frog cheese"`) | `rom`: a word of the game's text becomes another of its words of the same length, gets its letters mixed up, or becomes one of yours; `count` is words, 100000 and up all of them |

`shift` to `fill` act on the whole area at once and ignore `count` and `pick`.
`opcode_swap`, `branch_flip` and `nop_out` only pick instructions the code map knows;
`pointer_swap` only picks entries of the jump tables found so far (both are learned as you
play).

**`when`**: exactly one of `every_frames`, `chance_per_frame` (0–1), `once_at_frame`,
`hotkey` (1–9), `every_notes` (#99: on every so many notes the game's sound chip starts, with an
optional `voice`, 1–8, and `instrument`, 0–255), or `at_load: true` (once as the run starts, before frame 1; on the ROM that's
classic corruption), plus an optional `window: [start, end]`. Frames count from activation,
starting at 1. Also optional (#90, not with `at_load`): `"while": "Airborne"` or
`"while_not": "Airborne"`, the name of one of the game's memory triggers (below): the rule
keeps its timing and only fires in frames where the trigger is true (or isn't). A name the
game's `triggers.json` doesn't have is no error; the rule never fires. Two more timings (UX-38),
without `while`: `"turns_true": "Jumping"` or `"turns_false": "Jumping"`, once each time the trigger
turns. One that is already true as the run starts hasn't turned.

**`only_bits`** on a rule (#90): `"0x08"` (1 to 255), the bits of each byte the rule may
change; whatever the op writes, the other bits stay as the game has them. A rule whose
`range` names a named area takes that area's bits instead.

**Also per rule**: `count` (bytes per firing), `pick` (`fresh`, or `sticky` to keep hitting
the same bytes), `enabled`, `intensity` (0–1, scales count and add/bitflip strength; below one byte per
firing it lowers the chance to fire),
`salt` (re-rolls this rule's randomness; the crash guard sets it), `avoid_hot` (skip bytes
the crash map marks dangerous), for `rom` rules `test_first` (`true`: every change is
tested before it lands, also in a recipe with `"test_first": 0`; `false`: never, it lands as
the rule fires; left out: as the recipe says), and for `rom` rules, aiming by the code map: `role`
(`opcode`, `operand`, `code`, `data`, `dma`, `used`), `classes` and `except` (lists of
`arith`, `logic`, `shift`, `compare`, `load`, `store`, `transfer`, `branch`, `jump`,
`return`, `stack`, `flags`, `width`, `block`, `misc`). For `wram` rules, `behaviour` (#96): a
list of `still`, `flag`, `counter`, `smooth`, `jumpy`; the rule picks only bytes the game was
seen treating so in the last 5 to 10 seconds. Not with the whole-area ops or `state_jump`. Also for `wram` rules,
`showing` (#114): `true` picks only bytes that did something when the app changed them, unseen, and let the game go on.

**Strength map, per rule, optional** (UX-19): `strength_map`, a list of inputs that move the
rule's `intensity` while corrupting, each `{"input": ..., "change": ..., "value": ...}`.
`input` is `{"key": "Keyboard q"}` (a front end's input, as its settings name it), or
`{"pad": 1, "button": "A"}` (the game's pad 1 to 8, or `"any"`; buttons `A`, `B`, `X`, `Y`,
`L`, `R`, `Start`, `Select`, `Up`, `Down`, `Left`, `Right`, several joined by `+`), or
`{"trigger": "Airborne"}` (one of the game's memory triggers, #91: down while it is true; a
name the game doesn't have is never down), or `{}` (unassigned); one kind an input;
`"not": true` in it makes it count while it is up (UX-20). `revert_while_held`
and `revert` (UX-21) put the rule's own changes back instead, `value` of them a frame or a
press, `"by": "firing"` (default) or `"byte"`. `"strength_reset"` on the rule (UX-23), a whole
number 0 to 100: the strength each run starts at while the map has entries; left out, a run
starts where the last one left it. `change` is `set_while_held`, `set`, `add`, `subtract` (each press),
`add_while_held` or `subtract_while_held` (each frame it is down); `value` is 0 to 100,
decimals allowed (the rule uses the result rounded to a whole percent). At most 32 entries.
```json
"strength_map": [ { "input": { "pad": "any", "button": "R" }, "change": "add_while_held", "value": 0.5 } ]
```
Grow while a trigger is true, shrink while it isn't (#91):
```json
"strength_map": [ { "input": { "trigger": "Airborne" }, "change": "add_while_held", "value": 1 },
                  { "input": { "trigger": "Airborne", "not": true }, "change": "subtract_while_held", "value": 0.5 } ]
```

**What resets the whole recipe, optional** (UX-40): `reset_on`, a list of inputs written as a strength
map's `input`; each press does what *Reset to Normal and Continue Corrupting* does.
```json
"reset_on": [ { "trigger": "Loading a level" }, { "pad": 1, "button": "Select" } ]
```

**A script, optional** (UX-41): `script`, a list of lines (or one text). The language is in the guide,
*Scripts: count, compare, combine*. The triggers it makes (`trigger Name`) can be named wherever the
game's can, and go before one of the game's of the same name. A script with a mistake is an error, with its
line; so are more than 64 KB, 256 variables or 64 triggers. Numbers are 32-bit and stop at their ends;
dividing by zero gives 0.
```json
"script": [ "var jumps = 0", "trigger Three jumps", "on Jumping", "    jumps += 1",
            "    if jumps > 2", "        jumps = 0", "        fire Three jumps", "    end", "end" ]
```

**Per recipe, optional**: `intensity` (0–1, default 1; the *Strength, all rules* slider, once called Chaos), which multiplies
every rule's intensity, `anchor_state`, the file name of the recipe's saved moment, and
`patches`, the painted bytes: `[{ "target": "rom", "at": "0x21A3F", "bytes": "EAEA" }]`, and
`pins`, kept ROM changes: `[{ "rom": "0x21A3F", "value": "0xF0", "was": "0xD0", "note": "…" }]`
(`was` is the clean value; a pin that doesn't match the ROM is skipped). `seed` can also be `"new"` (UX-42): the app rolls
another one every start, and the seed of a run isn't written. `reset_at_start` (default `true`): a recipe
that changes the ROM as it starts resets the game, to boot from the changed ROM; `false` plays on from where the game is.

**Crash settings, per recipe, optional**:

```json
"crash_policy": "escalate",
"rom_policy": "revert",
"instant_revert": true,
"test_first": 1,
"crash_detection": { "enabled": true, "cpu_stopped": true, "runaway_frames": 30,
                     "nmi_off_seconds": 5, "frozen_seconds": 5, "black_seconds": 8, "min_presses": 3,
                     "reboot": true }
```

Any detection field can be left out to keep its default; `0` switches a signal off.
`nmi_off_seconds` (the frame interrupt staying off) only counts once the game has had the
frame interrupt on since the run started or last rolled back: a game that never turns it on
(Star Wing and other SuperFX games) is never judged by it, so it needs no setting
(`2026-12-21-frame-interrupt-plan.md`). `black_seconds` counts while the screen is off or dark
*and* the whole picture is black, so games that switch the screen off below their picture (Star
Wing, Chrono Trigger) need no setting either (`2026-12-23-black-screen-plan.md`). After
`frozen_seconds` of the same picture the game is first asked: each button is pressed once, ahead and
unseen, and if the picture changes it isn't a crash (`2026-12-23-still-screens-plan.md`).
`rom_policy` is what happens to changed ROM bytes blamed for a crash: `revert` (back to
clean, the default) or `reroll` (a fresh random value). `instant_revert` (on by default) fixes
a changed ROM byte the moment it sends the CPU into non-code (the middle of an instruction,
empty ROM, open bus) and plays that frame again, the same way `rom_policy` says; `false` leaves
those crashes to the guard. `test_first` (seconds, default 1, `0` off) plays each live ROM
rule's change that far ahead, unseen, before it lands: a change that crashes the game is
re-rolled, and skipped after three tries. The test runs beside the game, three test frames
per real frame on every machine, so the game doesn't stop: the change is held back instead
and lands when its test is over, after a third of `test_first` (a third of a second by default)
(`2026-12-21-spread-test-plan.md`). A rule's own `test_first` beats this one; the player's
switch on the Safety page, unticked, beats both.

**What was done to functions** is kept beside the rules, written by the Functions page:

```json
"switches": [ { "entry": "0x0019EE", "return": "0x60", "was": "0xA9", "hotkey": 3, "start_off": true, "while": "Airborne" } ],
"changes": [ { "function": "0x0019EE", "at": "0x0019F2", "kind": "number", "value": "6903", "was": "6901", "hotkey": 4, "start_on": true } ]
```

Offsets are in the ROM, a change's bytes are pairs of hex digits, a switch's `return` is `0x60` (RTS) or `0x6B` (RTL), and `was` is what the clean ROM has there (another version of the game: skipped).
`kind` is `number`, `branch`, `math`, `skip`, `redirect`, `store` (a write to memory, #111), `repeat` (runs again; needs `stub_at` and
`stub`, #97), `stand_in` (another function runs instead, #116), `data` (bytes the game reads, #118: `function` is the same as `at`) or
`bytes` (a line of code as a rule once left it, #124). A change with `after` goes in when so many frames have been played (#124). Both can have a timer (`every` and `for`, in frames), or follow a trigger: `while` or
`while_not` with its name (#110).

A shared recipe (`.s9xrecipe`, from **More > Share…**) is `{"format": "snes9x-shared-recipe",
"version": 1, "recipe": {…}, "triggers": {…}, "moment": "<base64 save state>"}`. `triggers` holds
the memory triggers the recipe names, as in the game's `triggers.json`; it and `moment` are left
out when there are none.

**`regions.json`**, per game (the memory viewer writes it; hand edits work too, and
`notes` are kept):

```json
{ "format": 1, "regions": { "player stats": { "target": "wram", "range": [ "0x0F00", "0x0F3F" ], "notes": "HP, MP, level" } } }
```

A region can be a rectangle: `"rect": { "start", "row", "width", "height" }` in place of
`"range"`, or a shape (`"shape"`, as in a rule). **Keep for This Game** in the Memory page's Areas list writes them; a rule that
names one in its `range` gets the rectangle.

Region names have 1–40 characters, start with a letter, and use letters, digits, spaces,
`_` and `-`. A region can be some bits of its bytes: `"only_bits": "0x08"` (the Find
page's **Name It** on a flag writes one byte with one bit).

**`triggers.json`**, per game (#90; the Triggers page and Find's **Make a Trigger…** write it, hand
edits work too, `notes` are kept):

```json
{ "format": 1, "triggers": {
  "Airborne": { "target": "wram", "range": [ "0x00072", "0x00072" ], "bit": 3, "is": 1 },
  "Nearly dead": { "range": "Lives", "below": 2 } } }
```

A trigger reads one or two bytes (two: low byte first) of any memory: a `[first, last]`
range, or the name of a named area. `bit` (0–7) makes it one bit of the first byte, read
as 0 or 1; a named area that is one bit brings its bit. Exactly one of `is`, `above`,
`below` and `any_of` says when it is true. `any_of` (UX-39) is a list of values and `[first, last]`
ranges: `"any_of": [ 11, 12, [ 15, 19 ] ]`. Names follow the rules of region names.

## Design and plans

What exists and where (for developers and coding agents): [FEATURES.md](./FEATURES.md).

How it was designed and built, with measurements from real games:
[RAM corruption design](./2026-10-30-ram-corruption-design.md) ·
[engine and recipes](./2026-10-30-phase1-engine-recipes-plan.md) ·
[crash rollback](./2026-10-30-phase2-crash-rollback-plan.md) ·
[live panel](./2026-10-30-phase3-live-panel-plan.md) ·
[reboot detection](./2026-10-30-reboot-detection-plan.md) ·
[crash map](./2026-10-30-crash-map-plan.md) ·
[memory viewer](./2026-10-30-memory-viewer-plan.md) ·
[WRAM access map](./2026-10-31-access-map-plan.md) ·
[crash frequency](./2026-10-31-crash-frequency-plan.md) ·
[ROM corruption](./2026-10-31-rom-corruption-plan.md) ·
[UX pass](./2026-10-31-ux-pass-plan.md) ·
[visual UI pass](./2026-10-31-ui-pass-plan.md) ·
[jump tables and pointer swap](./2026-11-01-pointer-swap-plan.md) ·
[functions: call graph and kill switches](./2026-11-01-functions-plan.md) ·
[functions, deeper: bodies, guards, names, changes, timers](./2026-11-02-function-changes-plan.md) ·
[safety: live heat, instant revert, testing ahead (and two ideas removed)](./2026-11-01-safety-plan.md) ·
[remote control](./2026-11-01-remote-plan.md) ·
[playing together live](./2026-11-02-live-library-plan.md) ·
[areas: the Where on the pixel map (planned)](./2026-12-10-areas-plan.md) ·
[what could come next](./2026-10-31-horizons.md).
Manual test steps: [QA.md](./QA.md). UX tasks, open and done: [UX.md](./UX.md).

## For developers

```sh
./build-mac.sh test                                    # engine, real-core and panel widget tests
./build-mac.sh asan                                    # the same, under AddressSanitizer
build/tests/corrupt-smoke game.sfc recipe.json 600 600 # a recipe in the real core, headless
```

`corrupt-smoke` runs the same frames clean and corrupted from one save state, and reports
how many frames look different and which memory changed. It also checks that every write
the engine logged really landed in emulator memory. With `--replay` instead, it starts the
recipe the way the app does, plays on, starts again from the saved moment, and checks the
second run ends with identical memory and picture. With `--copies` it lists where WRAM
holds copies of the sprite table and palette after the warmup, `--map` prints the
VRAM and ARAM map with how much of each area holds data, `--learn [held=3]` learns a crash map
over five seeds and then plays `held` other seeds plain, avoiding it, and avoiding as many
random blocks (a control: if random does as well, the map learned nothing),
`--codemap [file]` records the code map for `frames` frames (twice, alternating with
plain runs) and prints the tracing cost, coverage, the banks with the most code and a few
disassembled instructions, writing the map to `file` if given,
`--jumps [file]` records the indirect jumps too and prints the jump tables found behind them
(writing the jump log to `file`), `--swaps [seeds=10] [count=3]` boots each seed's picked
jump table entries three ways, unguarded (pointer-swapped, random bytes, clean), and counts
which keep running, and
`--dump <dir>` writes every
memory's raw bytes to `<dir>/<target>.bin`. Point `CORRUPT_DUMP_DIR` at such a folder when
running the widget tests and they draw it through the pixel and tile views into the shots folder. With
a `rom.codemap.bin` there too (from `--codemap`), they also draw the ROM with the Code, Data
and DMA overlays.

The real-core tests (`tests/headless/guard_integration_test.cpp`) boot tiny generated ROMs
that crash on cue (`STP`, NMI off) and check that the guard catches, rolls back and plays
on.

The panel widget tests (`tests/qt/`, built when Qt 6 is found) run on Qt's offscreen
platform, so they need no screen. They also write PNGs of the rule editor to
`build/tests/shots/`, which shows the layout on a machine without a display.

**The UI tour** screenshots every corruption window of the real app with a game running:
the main window, the panel without and with a recipe, the rule editor, the memory viewer
(WRAM hex and pixels, the ROM with the Code overlay, VRAM tiles) and the survivors dialog.

```sh
SNES9X_UI_TOUR=/tmp/tour XDG_CONFIG_HOME=<scratch config> QT_QPA_PLATFORM=offscreen \
  timeout -s KILL 30 build/qt/snes9x-qt <copy of a ROM>
```

Use a scratch config (`snes9x/snes9x-qt.conf` with `Mute=true`,
`PauseEmulationWhenUnfocused=false`, `PanelVisible=true` and `LibraryRoot` pointed at a
scratch folder) and a copy of the ROM, so nothing real is written. The pictures land in the
folder with a `done` file at the end.
