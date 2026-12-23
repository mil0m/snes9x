# The game's own data: state variables, tables and records (roadmap #27, #28, #33, #36, #37)

Mikael, 23 Dec: go with the data epic. The tools know a game's code (functions, jump tables,
script engines) but not its data, so a rule on RAM or on ROM data still hits bytes more or
less at random. This plan teaches the tracer two things about data, and builds rules on them.

- **State variables** (#28): the work RAM bytes that pick which routine a dispatcher runs
  (game mode, an enemy's behaviour, a menu's screen), and every value each has held.
- **Tables** (#27): where a ROM table starts, how long a record is, how many records.

On top: **state jump** (#33), **record ops** (#36) and **bounded RAM** (#37).

## Order, and where it can stop

1. **Find state variables** (engine, tracer, `corrupt-smoke --states`).
2. **The experiment** (`corrupt-smoke --state-jumps`): is a value the variable has held better
   than any other byte there? The bar is below, set before any numbers were seen.
3. If it passes: state jump as a rule, then bounded RAM, in the app. If not: both are dropped
   and written up here, and step 4 is next. #28's facts still go in the dossier.
4. **Tables**, then **record ops**, with the same kind of experiment first.

### The bar for step 3

Per game (Goof Troop, Pocky & Rocky, FE4, FF6), the same variables at the same moments, one
write each, unguarded, 30 s: *a held value*, *a random byte*, *the value plus one*, *nothing*.
What counts is **moving and acting**: the game still moves at the end and ran code the clean
run never did. State jump is built if, over all games together, a held value is moving and
acting in clearly more runs than a random byte (a sign test over the paired runs, p < 0.05),
and isn't behind it by more than noise on any one game. Survival alone isn't enough: a write
nobody notices survives too.

### The bar for bounded RAM (#37)

A RAM rule set to it may give a state variable only values it has held: the nearest one, or
nothing. Built if, over the four games with *Low WRAM roulette* and the guard on
(`corrupt-smoke --state-rules`: same moments, same seeds, with and without), it has fewer
rollbacks in clearly more pairs than it has more in (sign test, p < 0.05). Set before any
numbers; the worry is that a random byte hits a state variable too seldom for it to matter.

## How a state variable is found

The same idea as the script engines (#43), one memory over. At every indirect jump the tracer
already knows what picked the routine: X for `JMP/JSR (a,X)`, the ROM offset of the table entry
for a jump through a RAM pointer. It now also gets the last 32 work RAM reads before the jump.

1. **The core**: a ring of recent work RAM reads (where, how wide, the value read), filled in
   the existing marking path, which runs only while the tracer records.
2. **The log** keeps, per jump, how often each (place, value read, index) came together.
   Nothing is decided while recording, so logs from two people add up.
3. **A rule** is `index = stride x value + bias`, stride 1 to 4. Candidates are voted for over
   everything a place was read with, and a place has to fit nearly always: a byte that only
   happens to be read before the jump doesn't follow the index.
4. **Places that share a rule are one variable with many slots**: the behaviour bytes of
   sixteen enemies. A slot may be given any value one of its siblings has held.
5. **Copies don't count.** Many games copy the state to a scratch byte and dispatch on that.
   Writing the scratch byte does nothing: rules write at the start of a frame, and the game
   overwrites it before it is read. So the log also notes whether the game wrote the byte
   between the frame's start and the jump; a place it mostly did is a copy. (The first version
   compared the value with the one the frame began with, which let copies of a state that
   rarely changes through: in Goof Troop no value written there did anything.)

**Not seen:** dispatch by comparing (`CMP #3 : BEQ`), a pushed address and `RTS`, states kept in
save RAM. Compare chains are common, so games may have states this misses.

**Corruption must not teach it.** A value a rule wrote isn't one the game has held. Unlike the
ROM there is no clean copy of RAM to read instead, so the log only listens while no corruption
runs.

## State jump as a rule (#33)

- **The op**: `state_jump`, work RAM only. `count` variables a firing: a variable at random
  first, then one of its slots, among those the game read before a jump in the last two
  seconds. The new value is one the variable has held and picks another routine.
- **Learning only from the game's own play.** RAM has no clean copy, so once a rule, a poke, a
  changed ROM or a playback has had a hand in it the log stops, until a reset, a loaded state,
  or Back to Normal to before the run.
- **The same run aims the same**: what was read lately is forgotten at every jump in time.
- **Finding runs between frames**, so it looks at one jump a frame, and only at those with news.
- **No new guard rules.** A state jump is a RAM write like any other: the guard rolls it back.

## Tables (#27) and record ops (#36)

**What the tracer notes**: every indexed read from ROM (`LDA $9200,X` and its family, `,Y` and
long `,X`): the instruction, which index it had, and where in the ROM index 0 would be. Reads
through a pointer (`LDA ($10),Y`) are left out: there the pointer moves, which is how scripts
and compressed data are read.

**What a table is.** One instruction reads one *column*: the same field of whichever record the
index picks. Instructions near each other that had the same indexes read the same record, so
their columns make one table; two instructions reading the same column join their tables. This
says nothing about how the columns lie: fields side by side in a record and one array per field
both fit. The stride is the greatest common divisor of the distances between indexes. An
instruction that ran through more than 512 indexes is a copy loop, not a table.

**Record ops**, on records the game was seen reading:
- *swap*: two records trade places, every column;
- *shuffle a column*: one field, its values dealt out anew;
- *nudge a field*: one field of one record, a little up or down.

### The bar for record ops

`corrupt-smoke --records`: the same moments, tables the game reads within the next seconds,
one change each, unguarded, 30 s: *swap*, *shuffle*, *nudge*, *random bytes* in the same places
as the swap, *nothing*. What counts is **moving and visible**: the game still moves at the end,
and at some point at least 2% of the picture differs from the clean run for half a second.
Record ops are built if swap or shuffle does that in clearly more pairs than random bytes over
all four games (sign test, p < 0.05 after halving for two tries, so 0.025). Set before any
numbers; the worry is that random data bytes seldom crash either (scripts tied that way in #44
outside FF6).

**Added after the first run, before the second**: shuffle passed, but it changes a whole column
and the random arm only as many bytes as a swap, so it may have won by size. Second run, new
moments: shuffle against random bytes in *exactly the places the shuffle changed*, and *nudge*
now moves its field in every record. An op is built only if it also beats that (p < 0.025).

## How it went

### Steps 1 and 2: state variables, and the experiment (23 Dec)

**Found** in 12,000 frames of pseudo-play (`corrupt-smoke --states`), at no cost that could be
measured over the tracer and the jump log (under the noise between two runs):

| game | jump sites | variables | what they look like |
|---|---|---|---|
| Goof Troop | 55 | 24 | one byte, mostly even values (0, 2, 4 .. $10), the table's offset itself |
| Pocky & Rocky | 29 | 14 | two bytes; up to 21 slots in one variable, a slot per object |
| FE4 | 89 | 14 | two bytes, tables of 2 and 3 byte entries, up to 22 values |
| FF6 | 15 | 1 | a menu; the pseudo-player rarely gets past the intro's events |

(Counted before the copies rule below, which takes a few away: 19, 5 and 7 in 6,000 frames.)

**A copy hides well.** The first rule for telling a copy from the state (the value was already
there when the frame began) let through copies of states that rarely change. The experiment
showed it: in Goof Troop most slots did nothing whatever was written. Now the core marks what
the game writes, and a slot the game writes between the frame's start and the jump is out.

**The experiment** (`corrupt-smoke --state-jumps 10 5`, 30 s a run, five moments a game, each by
a player the finder was never tuned on; `CORRUPT_PLAYER=300 CORRUPT_CLIP_LEAD=8000`). FF6 had
nothing in play there and is from a longer lead (25,000 frames), 5 runs on one place, 15 s.

| moving and acting | held value | random byte | value plus one | only held / only random |
|---|---|---|---|---|
| Goof Troop | **31** of 50 | 4 | 5 | 28 / 1 |
| FE4 | **32** of 50 | 4 | 26 | 28 / 0 |
| Pocky & Rocky | **22** of 50 | 17 | 23 | 7 / 2 |
| FF6 | **5** of 5 | 1 | 5 | 4 / 0 |

- The bar is passed: 67 pairs against 3 (p far below 0.001), and behind on no game.
- A held value left the game moving in 153 of 155 runs, a random byte in 70. The clean arm
  moved in 155 of 155 and never ran new code, so the measure isn't noise.
- **The gain is the game's.** Where the values are table offsets (Goof Troop) only a held value
  is safe. Where they count 0, 1, 2 (FE4, Pocky) plus one usually lands on a real state too,
  and Pocky shrugs off most bytes. Plus one was the control that could have made #33 pointless;
  held values beat it clearly on one game of three and tie on the others.
- About four in ten held values changed nothing the measure sees: the game was about to set the
  state itself, or it goes back at once.

### Step 3: state jump as a rule (#33, 23 Dec)

Built as planned. **Through the engine with the guard on** (`--state-rules 6 4`: 24 runs of 30 s
a game, four new moments; one state jump every 5 s, beside *Low WRAM roulette*, three random
bytes every 1.5 s):

| | rollbacks | moving at the end | moving and new code | roulette: rollbacks | roulette: new code |
|---|---|---|---|---|---|
| Goof Troop | 1 | 24 of 24 | **24** | 15 | 13 |
| FE4 | 16 | 24 | **24** | 20 | 18 |
| Pocky & Rocky | 19 | 23 | **23** | 40 | 19 |
| FF6 | 0 | 24 | 0 (no variable found) | 46 | 15 |

Wherever variables are known, nearly every run does something the game never did there, with
far fewer writes (4 to 6 a run against 22 to 50) and fewer rollbacks. (The two rules write at different
rates, so this compares what a player gets, not byte for byte; the paired experiment above does.)
It isn't crash-free: 0.7 to 0.8 rollbacks a run on FE4 and Pocky.

**Finding was too slow at first**: 88 ms for FE4's log, five frames. Flat sorted rows instead of
maps, rules counted while voting, and one jump a frame: 4 ms for a whole log, 1.1 ms at most in
one frame.

**The UI tour caught a crash no test did.** A member named `slots`: Qt defines that as nothing,
so the struct was 48 bytes in files that include Qt first and 72 in the rest. The boundary check
now fails such a name. The tour's pictures also showed that a new rule's range leaves out low
work RAM, where most states are; choosing the op widens the usual range.

### Bounded RAM (#37): measured, not built (23 Dec)

The same runs with *Low WRAM roulette* as it is and with every write on a state variable held to
values it has held:

| | runs that hit a state at all | fewer rollbacks | more |
|---|---|---|---|
| Goof Troop | 0 of 24 | 0 | 0 |
| FE4 | 4 | 0 | 0 |
| Pocky & Rocky | 12 | 0 | 0 |
| FF6 | 0 | 0 | 0 |

Not one pair differs, so the bar isn't met. A game's states are a few dozen bytes: three random
bytes in 8 KB seldom land on one, and when they did it wasn't what crashed. What crashes there
is the stack and pointers, which have no list of values they have held. Whoever wants a RAM rule
that respects states uses the state jump. It only makes sense again if the tracer learns
*pointers* and index variables in general, not just the ones that pick routines.

### Step 4: tables found (#27), record ops not built (#36) (23 Dec)

**Found** in 6,000 frames (`corrupt-smoke --tables`), with no cost that could be measured:

| game | tables | with several columns | for example |
|---|---|---|---|
| Goof Troop | 47 | 19 | `$83:8BB1`, 5 records of 7 bytes, 4 fields known |
| Pocky & Rocky | 39 | 11 | `$82:F90F`, 6 records of 14 bytes, 5 fields known |
| FE4 | 73 | 29 | `$C0:83C7`, 89 records of 4 bytes |
| FF6 | 77 | 32 | `$C0:CD6C`, 12 records of 12 bytes, 6 fields known |

(Counted before stretches read by many short loops, thousands of one-byte "records", were left
out: packed data, not tables. Without them there are a few less.)

**First run** (`--records 10 5`, 200 runs an arm, 30 s each), moving and visible:

| of 200 runs | swap | shuffle | nudge one field | random, where the swap wrote |
|---|---|---|---|---|
| moving and visible | 34 | 60 | 28 | 35 |
| alone / random alone | 18 / 19 | 38 / 13 | | |

Swapping two records is no better than random bytes in the same places. Shuffle passed, but by
changing a whole column against a swap's few bytes.

**Second run**, new moments, with random bytes in exactly the places the shuffle changed, and
the nudge in every record:

| moving and visible | shuffle | nudge | random, same places | shuffle alone / random alone | nudge alone / random alone |
|---|---|---|---|---|---|
| Goof Troop | 17 of 50 | 18 | 19 | 2 / 4 | 2 / 3 |
| Pocky & Rocky | 18 | 13 | 13 | 6 / 1 | 5 / 5 |
| FE4 | 18 | 13 | 19 | 2 / 3 | 0 / 6 |
| FF6 | 20 | 19 | 22 | 4 / 6 | 6 / 9 |
| **all** | **73** of 200 | 63 | **73** | **14 / 14** | 13 / 23 |

A dead heat, so **record ops aren't built**. A random byte in a data table seldom stops a game
(175 of 200 still moved, 183 with shuffle), so there is little for a gentler change to save.
State values are different: there a wrong one is a jump into nowhere. It may still *look* better
to shuffle a table of colours or stats than to fill it with noise; the measure can't see that,
and it would take people's ratings (#83) to show it.

**What stays**: the finder (`corrupt/tables.{h,cpp}`, `RomTracer::note_tables`, off in the app)
and its two measuring modes. **A lead for later**: what mattered was *where*. About a third of the
changes to a table the game was reading just then were visible within 30 s and left it moving.
Whether that beats the code map's *aim at data* hasn't been measured; if it does, "tables in use
now" is worth having as an aim for any rule.
