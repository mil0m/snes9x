# The picture chip as a memory (roadmap #88)

**Status (2026-12-15):** planned and built the same day, at Mikael's request ("let's build
this"). From the ideas list in [horizons](./2026-10-31-horizons.md), idea 1, *hardware
register glitching*, narrowed by what he asked for: not values that jitter on every write,
but **changes that hold**, like the whole picture moved.

## What it is

Every frame a game tells the picture chip how to draw: which mode, where each layer is
scrolled to, which layers show, how colours mix. Rules could already change the chip's
*memories* (tiles, sprites, palette). This adds what the game *tells* it.

It is one more memory in the Memory list, **picture**, 47 bytes long. Each byte is one
setting of a lens between the game and the screen: 0 means "as the game said", any other
value changes it. A rule writes to it like to any memory, and what it wrote stays until
something writes again. So "every 2 seconds, a random value in *Whole picture: sideways*"
moves the whole picture somewhere new every two seconds and holds it there.

**It can't crash the game.** The lens is used only while a frame is drawn, and taken away
before the game's code runs again: the chip's real settings, and everything the game can
read back, are never touched. The game plays exactly as it would without it. That is
measured, not assumed (see *Tests*).

## Choices

**A memory, not a new kind of rule.** The other way was a set of "effect" operations with
their own state. As a memory, everything that exists works on it unchanged: every byte
operation (random, add, freeze, flip bits, swap), When and How Much, the journal, kept
moments (they record writes), the crash guard's rollback, Paint and patches, the remote
page. The cost is one new `Target` and a table of what each byte means.

**One byte per setting.** Byte operations pick and write single bytes, so a setting that
needed two would get half-written. 0..255 covers a whole screen width, which is enough.

**Applied when drawing, not when the game writes.** Changing the byte on its way into the
register (the first idea) has three problems: a game that writes its scroll once and never
again would show nothing; scroll and mode 7 registers are written in two halves; and the
changed value would sit in the chip's state, so in save states, in what the guard rolls
back to, and in the few registers games do read. Instead the core calls a hook as it
starts to draw a run of lines and again when it has drawn them. The hook swaps the
changed settings in, and swaps the game's own back.

**Per line where the core already is per line.** Scroll is captured per line (that is how
games make wavy water), so up-and-down changes can differ per line for free: upside down,
stretch, the tall wave.

**The whole picture is moved after it is drawn** (changed while building, see *How it
went*). Sideways, up and down, slabs, lean, wave and mirror work on the finished lines in
the screen buffer, in the same hook's second call: each line is rolled round, and after
the frame's last line the picture is rolled down. Layers, sprites, windows and colour
maths then move together, and nothing leaves a black gap.

**Sound is left for later** (built as #93, [the sound chip](./2026-12-22-sound-chip-plan.md)). The sound chip's registers are written from the sound CPU,
not drawn, so the same trick doesn't apply; it needs its own plan.

## The settings

Offsets are fixed: recipes name them. New settings go at the end.

| # | Name | A value other than 0 |
|---|---|---|
| 0, 1 | Whole picture: sideways, up and down | rolls the drawn picture right, or down, by that many pixels: what leaves at one edge comes back at the other |
| 2–9 | Layer 1–4: sideways, up and down | the same for one background layer |
| 10, 11 | Sprites: sideways, up and down | the same for the sprites only |
| 12–14 | Slabs: how far, height, pattern | cuts the drawn picture into bands of that many lines (0: 16) and rolls each sideways by up to *how far*, sprites and all; *pattern* picks another arrangement |
| 15 | Lean | each drawn line rolls a little more than the one above: 1..127 leans right, 255..129 left |
| 16–18 | Wave: how far, length, phase | a sine sideways down the drawn picture, that many lines long (0: 32); adding to *phase* makes it travel |
| 19 | Upside down | odd values turn the layers and the sprites' places upside down |
| 20 | Stretch | 1..127 squeezes the picture up towards the top, 255..129 stretches it downward |
| 21 | Mode | 1..8 draws in background mode 0..7 whatever the game chose |
| 22, 23 | Layers shown, main and second screen | each bit turns one layer's showing around: 1, 2, 4, 8 for layers 1–4, 16 for sprites |
| 24 | Colour mixing | flips bits of the colour math: 128 adds↔subtracts, 64 halves, 1..32 which layers take part |
| 25 | Mosaic | 1..15: every layer in blocks of 2..16 pixels |
| 26–29 | Layer 1–4 draws | 1..4: that layer draws layer 1..4's map and tiles instead of its own |
| 30–33 | Layer 1–4: tiles from | reads the layer's tile graphics from further on in video memory (steps of 8 KB) |
| 34–37 | Layer 1–4: map from | reads the layer's tile map from further on (steps of 2 KB) |
| 38 | Tile size | bits 1, 2, 4, 8: that layer's tiles are 16 pixels where they were 8, and the other way |
| 39 | Sprite sizes | 1..8: one of the chip's eight pairs of sprite sizes |
| 40 | Sprite tiles from | reads sprite graphics from another quarter of video memory |
| 41–44 | Mode 7: zoom, turn, lean, mirror | on a mode 7 picture (or one forced by *Mode*): 1..127 zooms in and 255..129 out; turn is 256 steps round; lean slants it; mirror 1 sideways, 2 upside down |
| 45 | Wave: up and down | a wave in the layers: each line shows a row up to this many above or below its own (with length and phase as above) |
| 46 | Mirror | odd values draw the picture right to left |

Every value of every byte is something a game could have set itself, so the renderer is
on ground it already handles.

## How it is built

- `corrupt/memory.h`: `Target::PICTURE` ("picture"), the eighth memory. It can't hold code
  and can't crash (`can_crash(Target)`), so the crash map never learns from it.
- `corrupt/picture_chip.{h,cpp}` (engine, no core): the settings table (name, what a value
  does), and the arithmetic as plain functions the tests call: how far a line slides, which
  row a line shows, where a sprite ends up, the mode 7 matrix. `fixed_map` lists the
  settings, so the Memory page's *What's where* names them, and `picture_regions()` gives
  the names a rule or recipe can aim at (`"range": "Whole picture: sideways"`).
- `corrupt/core_picture.cpp` (a third glue file): holds the bytes, and the hook that puts
  them on the core's line data and state while it draws.
- The core: one pointer, `S9xCorruptDrawHook`, called twice in `S9xUpdateScreen` (gfx.cpp).
  Null in every other front end. The sprite overflow flags (`$213E`) are worked out before
  the first call, from the game's own sprites.
- Save states made by the app carry the bytes in their trailer (#86's), so a rollback, a
  kept moment's keyframe and a run ahead put the lens back as it was. *Back to Normal*, a
  run's start and loading a game clear it.
- The app: the memory appears in the rule editor (with each setting as a place under
  *Area*) and in the Memory page. Six starters.

## Tests

1. Unit (`picture_chip_test.cpp`): each function's arithmetic; the settings table has no
   gaps and matches the documented offsets; region names resolve in a recipe.
2. Real core (`guard_integration_test.cpp`): with a test ROM that shows a layer and a
   sprite and reads `$213E`: each setting changes the picture; with all 47 bytes random
   every frame for 300 frames, every frame's save state is the same as without; after
   *clear* the picture is the clean one again; a state saved with a lens brings it back.
3. Real games (`corrupt-smoke --picture [seeds]`): Goof Troop, Pocky & Rocky, FE4, FF6.
   The pseudo-player plays the same buttons clean and with every byte re-rolled each
   frame; reports whether the states ever differ and how much of the picture changed.

## How it went

Built 2026-12-15. 47 settings; six starters (*Picture: shifted, slabs, seasick, wrong mode,
flip on a key, roulette*).

**It never changes the game, measured.** `corrupt-smoke <rom> <any recipe> 600 600
--picture 3`: 1,800 frames of pseudo-play, then 600 frames played clean and again with all
47 settings re-rolled every frame, three seeds. The game's state (every memory and the
CPU, hashed each frame) against the clean run:

| Game | Frames whose state differed | Frames whose picture differed |
|---|---|---|
| Goof Troop | 0 of 1,800 | 1,800 |
| Pocky & Rocky | 0 of 1,800 | 1,800 |
| Fire Emblem 4 | 0 of 1,800 | 1,800 |
| Final Fantasy VI | 0 of 1,800 | 1,361 (the rest is its black screen between scenes) |
| Lufia II | 0 of 1,800 | 1,800 |

The same in the real-core test on the test ROM (300 frames, a game that reads `$213E`).

**What changed while building**

- *The whole picture was first moved through the layers' scroll and the sprites' places.*
  The first pictures showed why that is wrong: sprites near an edge vanished instead of
  coming round, a game's windows and status bar stayed put, and a lean left black wedges
  (sheet 1 of the first Goof Troop pictures). Moving the finished lines fixed all three and
  is simpler; it also made **Mirror** possible, which no register can do. A test checks
  that a roll loses nothing: the same pixels, elsewhere.
- *Sprite table writes never showed.* `CoreMemory::write` on `oam` changed the raw table
  but not the core's decoded copy (`PPU.OBJ`), so an `oam` rule did nothing visible unless
  the game happened to rewrite the same sprite. Fixed (`decode_sprite_byte`); the *Sprite
  jitter* starter now does what its name says. Found because the sprite settings needed a
  test that sprites move.
- *The Memory page* opens the picture memory as Hex (47 numbers aren't a picture), and
  *What's where* names every setting.

**What it doesn't do**

- Nothing for sound: the sound chip isn't drawn, so the trick doesn't carry over.
- The picture is not the game: *Try 5 s Ahead*'s freeze check and the explorer's scores
  look at the picture, so a lens that keeps moving (the *seasick* wave) can hide a frozen
  game from them. Neither is used on picture rules today.
- Hires and interlaced pictures (512 wide) are rolled by twice the pixels, so the look is
  the same; mode 5 and 6 forced on a game that isn't hires look as rough as they sound.
