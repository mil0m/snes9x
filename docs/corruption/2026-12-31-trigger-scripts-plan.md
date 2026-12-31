# Triggers that do more, and a small script (2026-12-31)

Erik's Super Mario World rules needed four things that triggers couldn't say
(`2026-10-31-horizons.md`, *Erik's Super Mario World rules*). He asked for three of them, and for a
simple scripting window: variables that triggers change, `if`, and triggers of your own. His example:
something that happens every third jump.

Left out, as he said: two triggers in one condition as a control of its own, and putting back RAM.

## UX-38: a rule that fires when a trigger turns true

A new *When*: **When a trigger turns true** (or false). Fires once, in the frame it turns.

- File: `"when": { "turns_true": "Jumping" }`, or `turns_false`.
- The engine remembers what each trigger was the frame before. A trigger that is already true as the
  run starts hasn't turned, the same as a held button in a strength map.
- *Only while* doesn't go with it: that would be two triggers in one condition.

## UX-39: a trigger on several values

A fourth test beside *is*, *above* and *below*: **is one of**, a list of values and ranges, typed as a RAM
map writes them: `$0B, $0C` or `$0F-$13`. `$`, `0x` and `#$` are hex, a plain number is decimal.

- File: `"any_of": [ 11, 12, [ 15, 19 ] ]`.
- An older app leaves out a trigger it can't read, and doesn't write the file back.

## UX-40: reset the whole recipe from an input

*Reset to Normal and Continue Corrupting* (UX-33) can be pressed by a key, the game pad or a trigger
(or its *not held*): a list of inputs in the recipe, edited from a button beside the big one.

- File: `"reset_on": [ { "trigger": "Loading or map" } ]`, the inputs as strength maps write them.
- The same reset as the button: every rule's changes, paint, switches, the picture and the sound; the RAMs are left.
- The engine notices the press at a frame's start; the reset is done before the next frame, where the button's is.

## UX-41: the script

### Why not Lua

Snes9x's own source has no scripting (the Lua builds were separate forks), and this fork left Lua
out from the start. It would also be the wrong tool here:

- **It can't be rewound.** The crash guard goes back a few seconds, and the test ahead plays a second in
  secret and returns. Everything that remembers something has to be copied for that, every
  time. A few whole numbers can be; everything a Lua program may be holding can't.
- **Recipes are shared.** A script from someone else must not be able to touch files, or never finish.

So: a small language with whole-number variables, `if`, and no loops. It always finishes, and its whole state
is a handful of numbers.

### The language

    var jumps = 0
    trigger Three jumps

    on Jumping
        jumps += 1
        if jumps > 2
            jumps = 0
            fire Three jumps
        end
    end

- `var name = number`. Whole numbers.
- `trigger Name`: one of your own. It shows up wherever the game's triggers do: *Only while*, *When*, strength
  maps, *Reset when*.
- Blocks: `on X` (it turns true), `on not X` (turns false), `every frame`, `every 60 frames`.
- In a block: `x = ...`, `x += ...`, `x -= ...`, `x++`, `x--`, `if` / `else if` / `else` / `end`, `fire X`
  (true for one frame), `turn X on`, `turn X off`.
- Expressions: `+ - * / %`, `== != < > <= >=`, `and or not`, brackets, `$0B` for hex. A trigger's name is 1
  while it's true, else 0. A name with spaces is written in quotes there: `if "Facing right" and jumps > 1`.
- `#` starts a comment.

### Choices

- **In the recipe**, not the game's folder: sharing, kept moments and the explorer carry it without anything new.
- **Once a frame**, after the game's triggers are read and before the strength maps and rules, which see
  its triggers in the same frame. A block listening to one of the script's *own* triggers runs a frame later,
  so the order of the blocks never matters and nothing can go round in circles.
- **Its state rides in the engine's snapshot and timeline**, so rollbacks and tests ahead have it as it was.
- Variables start over when a run starts, and when the script is changed.
- **The window:** a page in the Workshop. What you type is used as soon as it makes sense; until
  then the last working version goes on, and the page says which line is wrong and why. Beside it, what each variable and
  trigger is right now.

## How it went

All four built the same day, in this order, each with its tests first.

- **What the engine remembers of the frame before** became one struct, `FrameMemory`: the triggers, the reset's
  inputs and the script's state. Snapshots, timelines and forks carry it whole, so a rollback, a test ahead and
  the look at what comes next needed nothing of their own.
- **The language** is parsed straight into a flat list of steps, and a frame is at most one pass over it. A
  script at the 64 KB limit, one sum of 32,000 terms, ran a second of play well inside the test's one-second bound. Twenty
  thousand random mixes of its words either ran or said what was wrong.
- **On the real core:** a test ROM's bit that turns true every 16 frames fired the rule on every third turn, no
  more and no less.
- **On Super Mario World** (Erik's saved moment, *Jumping* as `$0B, $0C`): seven jumps in nine seconds; the
  script counted all seven, and the rule fired on the third and the sixth. 76 ROM bytes changed, no crash.
- **Changed from the plan:** *Right Now* also says how often each of the script's triggers turned true. One that is
  true for a single frame would otherwise never be seen on a page that looks ten times a second.
- **Not done:** the *Make a Trigger…* window on Find has no *is one of* (edit the trigger on its page); the
  script can't move a strength directly, only through a trigger in the Strength Map; `corrupt-smoke` doesn't
  act on `reset_on`. Nobody has played with it by hand yet.
