# A day of new corruption: the spree of 30 December (#97 and on)

**Status (2026-12-30):** on the branch `spree-2026-12-30`. Each piece has a card on the day page
(`docs/corruption/days/spree-2026-12-30.json`, built by `tools/site/day_page.py`); Mikael says
per card whether it goes to `master`. A section here per piece: the choices first, *How it went*
after.

## #97 Run a function twice

The kill switch (#34) turns a function off. The opposite is just as valid: **the whole function
runs again** each time the game calls it. Gravity is added twice, a timer counts double, an enemy
takes two steps. The game does the wrong thing with its own working parts, so it should survive
about as well as a switch does.

- **How.** The function's first instructions (3 bytes or more) give way to a `JMP` to a *stub*: a
  few new instructions in bytes the game doesn't use. The stub saves A, X, Y and the flags, runs
  the function, puts the registers back as the caller had them, and runs it again. The second
  run's result is what the caller gets. The instructions that gave way run from the stub.

  ```
  entry:  JMP stub
  stub:   PHP; REP #$30; PHA; PHX; PHY           save
          (for each extra run)
          REP #$30; LDA 3,S; TAX; LDA 1,S; TAY   the registers as the caller had them
          SEP #$20; LDA 7,S; PHA; REP #$20; LDA 6,S; PLP
          JSR body                               PHK first when it returns with RTL
          (then)
          REP #$30; PLY; PLX; PLA; PLP
  body:   the instructions that gave way; JMP entry+n
  ```
- **At the entry, not at a call.** One place catches every caller, jump tables included.
- **Where the stub goes.** The same half bank as the function (`JMP` and `JSR` stay in their
  bank), in the longest run of `$FF` or `$00` the code map has never seen used, locked bytes and
  other stubs left out.
- **When it can't.** Said in words: called both near and long; a branch among its first
  instructions, or back into them; it reads or drops its caller's stack; no free bytes. Those are
  what a static look can tell.
- **It is a change (#60)** of a new kind, `repeat`, with its stub beside it, so the hotkey, the
  timer, *Keep in Recipe*, the guard, the blame and *Try 5 s Ahead* are the ones that exist. The
  stub is written before the entry and stays when the change is put back: the CPU may be in it.
- **In the app:** the first line of *Change It…*, *the whole function*: runs twice, 3 or 4 times.

**The bar, set before the numbers** (`corrupt-smoke --repeat`): on Goof Troop, Pocky & Rocky, FE4
and FF6, single functions of the 64 busiest run twice for 20 s from the same moment, unguarded,
against the same function switched off and a clean run. It's worth having if it keeps the game
moving at least about as often as the switch, and the picture ends up different from clean in a
good share of the runs. How many functions can't be repeated, and why, is reported too.

### How it went (2026-12-30)

`corrupt-smoke --repeat 24` on the four games, 77 functions, one at a time, 20 s each:

| | Still moving | Picture visibly different | Both |
|---|---|---|---|
| Run twice | 72 of 77 | 14 | 9 |
| Switched off | 64 of 77 | 28 | 16 |

- **The first half of the bar is met, the second only partly.** It is gentler than a switch, and
  shows half as often. Many functions set things rather than add to them, and setting twice is the same.
- **It finds other things.** In 8 runs only *twice* moved and showed, in 15 only *off*. What it
  shows is speed: Goof Troop's walk, FE4's scrolling story and FF6's opening camera go faster.
- **Can't be repeated:** 70 of the 256 busiest. 44 of them because their bank has no unused bytes
  (32 on Goof Troop alone), 17 begin with a branch, 9 for the other reasons.
- **Fixed on the way:** the crash guard could put back half of a change's bytes. A blamed change
  now goes back whole.
- The scenes are the pseudo-player's, not picked ones.

## #98 What did that?

Idea 5 of the walk through the app (2026-12-11). A kept moment replays exactly, so it can be
played with half of its changes, and half of those, until few are left.

- **The question it asks:** does the moment still *end looking the same*? The last two seconds,
  a picture every 12 frames, against the real ones. *The same* is within a quarter of the effect
  (how far the end is from the moment played with none of its changes). Exact pictures would be
  too strict: one stray enemy step would fail them.
- **A change** is one byte, or neighbours first written at the same frame.
- **First, the bytes the game never used go.** A ROM byte nobody ran or read in the playback can't
  have done it. The tracer has gaps, so that is played once to check.
- **Then halves** (delta debugging): one half alone, the other alone, then all but a quarter, and
  so on. At most 150 playbacks.
- **In a process of its own**, the explorer's program: the game you play goes on.
- **Not crash blame.** #56 (blame proven by replaying) gained nothing and was removed. This
  answers a player's question about something they liked, and the guard doesn't use it.

**The bar:** on live code and data recipes, most moments come down to a handful of changes that
replay to the same end, within half a minute.

### How it went (2026-12-30)

`corrupt-smoke --why 4`, 10 s moments, four games:

| Recipe | Something to explain | Down to 3 or fewer |
|---|---|---|
| Code rain (30 or so changes) | 15 of 16 | 14 |
| Data drip (650 or so) | 9 of 16 | 9 |
| WRAM chaos (360 or so) | 2 of 16 | 2 |
| Tile storm (4,600 or so) | all | none: hundreds left |

- **Better than expected.** Chaos was the worry: that taking anything away would make the game go
  another way. Mostly it doesn't. 12 of 24 code and data answers were a single change that replays
  to the very same pictures.
- **1 to 8 seconds** for code and data, because so few of the changed bytes are ever used (3 of 650).
- **Graphics noise has no culprit**, and the answer says so.
- What it can't see: sound, anything that happened and passed before the last two seconds, and
  corruption already in memory when the moment begins.

## #99 On a note

Rules fire on a clock, by chance, on a button or while a memory trigger is true. None of these is
what the player hears. The sound chip knows exactly when a note starts (key-on), for each of its
eight voices, and which instrument it plays.

- **When: On a note**, every so many, of any voice or one, any instrument or one.
- **From the game's own chip**, not the second one that plays our sound settings (#93): the rule
  follows the game's music whatever we do to it.
- **Counted per rule in the engine**, in the state that a rollback restores, so every fourth note
  stays every fourth.
- **Any rule can use it**, code and data too. It isn't a visualiser with its own effects.
- Not now: strength that follows a voice's loudness. A map from it is the natural next step.

**The bar:** the same run fires in the same frames every time, and notes are neither so rare nor so
many that the trigger is useless on real games.

### How it went (2026-12-30)

`corrupt-smoke --notes`, 30 s of pseudo-play each, a rule on every note:

| Game | Notes a second | Firings a second | Busiest voice |
|---|---|---|---|
| Goof Troop | 28.7 | 10.7 | 4 (6.4 a second) |
| Pocky & Rocky | 15.2 | 8.2 | 8 (4.6) |
| FE4 | 9.4 | 6.1 | 1 (4.1) |
| FF6 | 6.2 | 1.9 | 1 (1.0) |

- **A second run was the same** in all four: the notes, the frames it fired in, every picture.
- **Every note is often a lot.** Goof Troop starts one in every sixth frame, so one voice or one
  instrument reads better as a beat.
- **Whether it looks in time** is for ears and eyes: the clips on the day page have sound.
- **Found on the way:** the sound test ROM (#93) restarts its notes 26 times a frame, not every
  128 ms, because of a jump one byte off. Its tests are set to how that sounds, so it stays, and
  the note tests use a copy with the jump put right.

## #100 Save as GIF

A kept moment can only be shared with someone who has the app and the same ROM. The good ones
deserve everyone.

- **GIF, not video:** it plays everywhere, needs no codec library, and SNES pictures suit it (flat
  colours, few of them, much standing still). No sound is the price.
- **Our own writer**, tested by reading its files back pixel by pixel.
- **Beside the same play without the changes**, since a corruption often only makes sense next to
  what should have happened. A moment already holds what that needs.
- **Every other frame**: GIF time comes in hundredths of a second, and viewers slow down anything
  under two.
- Twice its size, so it is sharp; smaller only when it would pass 9.5 MB.

### How it went (2026-12-30)

- 44 moments of 10 s from three games: median 0.3 MB alone and 0.5 beside, largest 9.4 MB (FE4's
  scrolling story, where every pixel moves). At most 2 s to make.
- The first way to handle more than 255 colours (keep the commonest) turned rare ones into
  something else entirely; the test caught it, and it is median cut now.

## #101 A function handed the wrong thing (measured, not built)

Games pass *which one* in X or Y: which enemy, which slot. A stub like #97's could add a little to
that register at each call and take it off again after, so a routine does its own work on the
wrong thing. Wrong but valid, on paper.

Measured before building any window for it: 94 registers that busy functions of the scene use as
their caller left them (or may), on four games, 10 s each, with 1, 2, 4, 16, 32 and 64 added, against
the same function turned off.

| | Pairs | Some amount still moved and showed | Turned off did |
|---|---|---|---|
| Goof Troop | 24 | 1 | 0 |
| Pocky & Rocky | 22 | 7 | 8 |
| FE4 | 24 | 2 | 4 |
| FF6 | 24 | 0 | 5 |

- **10 of 94 with six tries each, against 17 with one.** Any one amount showed something about one
  time in 30.
- It is safe (nearly all kept moving) because it mostly does nothing: what a function gets in X is
  often the same slot every time, and the slots beside it are empty.
- Not built. The code is out again; `git log` has none of it.

## #102 Follow a value

A strength can follow a trigger (#91), but a rule can't write a number the game keeps. The most
direct wrong thing to do with data is to put it where it doesn't belong: your position in the
picture's lean, your steps in somebody else's legs.

- **One op, `follow`**, with three ways: *scaled* between two values, *the same*, *only its
  movement*. It learns the range itself, since nobody knows a value's highest beforehand.
- **Its place is any memory that changes**, the picture and sound settings too. Not the ROM.
- **Picking the op sets every frame and the same bytes**: with a new byte each time nothing follows.

### Measured first: random wires (not built)

Four random bytes of work RAM, each following another byte of the same kind, against writing other
things to the same bytes. 96 runs over Goof Troop, Pocky & Rocky, FE4 and FF6, 600 frames each,
counted when the game still moved and it showed:

| Written | Runs |
|---|---|
| The other byte's value | 17 |
| The other byte's changes | 7 |
| The byte held still | 13 |
| Random values | 19 |
| Random small steps | 16 |

A wire between two random bytes is no better than random values, so there is no roulette of wires.
What makes it worth having is knowing what the two ends are.

### How it went (2026-12-30)

- On Goof Troop, holding right and left showed the player's position at once (`0x111`, and `0x114`
  for down), and the same offsets in the next record are another character (`0x211`, `0x214`).
- Two rules make him the player's mirror image, for the 8 s filmed. Nothing in the picture or the
  sound chip was needed for that: it is the game's own data.
- Pocky & Rocky, FE4 and FF6 gave no position to the same quick search: they were paused or in a
  story scene. #103 came of that.

## #103 Where am I?

#102 needs an address, and finding a position with Went Up and Went Down is slow and full of
copies. But the app can press the buttons itself, as the still-screen check does.

- **From one instant, five times:** nothing, right, left, down, up, 24 frames each, unseen. A
  position goes on and on one way with one button and back with the other. A facing flag changes
  once, a step counter goes the same way with both, and a clock runs with nothing pressed.
- **Then nudge each place** and see which others come along: the position pulls its copies, a
  copy is written over.
- **An answer in the search that exists** (#89), not a page of its own: it narrows, can be undone,
  and Set Now, Name It and Make a Trigger work on it.

### How it went (2026-12-30)

`corrupt-smoke --steer`, moments of pseudo-play on Goof Troop and Zelda, whose places are known:

- **When it said "most likely it"** (it stayed, and others followed), it was the known place 27
  times of 28. The miss was against a wall. Some of those moments come from the same stretch of play.
- **About 45 ms**, less than three frames.
- Text boxes, menus and pauses gave nothing, or places without followers, which it says are only maybe.
- It found the positions in Pocky & Rocky (sixteenths of a pixel, two bytes) and Lufia II too; those
  aren't checked against a known address, but following them does what it should.
- FF6 and FE4 never got out of their stories in the moments tried, so they aren't measured.

## #104 Characters

In #102's clips, the best was not the picture leaning. It was somebody else in the game copying
the player. That needs their address too, and the game knows it: move the right byte and its
sprites move by just as much.

- **Try every byte the game reads in a frame** (1,200 to 4,300), from one instant, unseen: nudge
  it by 5 pixels, play 4 frames, compare the sprite table. Four frames, because a copy made for
  drawing is written over by then.
- **Sixteen at a time, halved** when something happened, since most bytes move no sprite.
- **Then the other way**, by another amount. Both right means sure. One way only is a wall.
- **Plain rules come out of it**, so nothing new can go wrong later, and they can be edited.

### How it went (2026-12-30)

`corrupt-smoke --cast`, three moments a game:

| Game | Found | Time |
|---|---|---|
| Goof Troop | the player, the man in the hat, the jumping fish and its splash | 0.5 to 1.6 s |
| Zelda | Link and one other thing in his house | 1.4 to 1.8 s |
| FF6 | all three riders of the opening | 0.8 to 1 s |
| Lufia II | the villagers | 1.9 to 2.2 s |
| Pocky & Rocky | the player, in sixteenths of a pixel | 0.4 to 0.8 s |
| FE4 | nobody: talking portraits only | 0.7 to 0.8 s |

- **Batches of neighbours missed people.** One of a character's own bytes switched it off, and
  the batch showed nothing. Dealing the bytes out like cards fixed it.
- **A wall hid places**, which a unit test caught before a game did. Whoever lacks one of the two
  gets a second look, the other way first.
- **The app was several times slower than the measurement**, because the tracer watches every
  instruction there. It rests while frames are played unseen now, which also helps the
  still-screen check.
- In the app on Goof Troop's beach: three found, the player known, and Mirrors You added its two rules.

## #105 Skipped beats

Off (#34) and twice (#97) both change a function for good. In between there is a lot of room: a
function that works **most of the time**. The game gets it back a frame later, so it should
survive more often, and what goes wrong is a slip and not a hole.

- **A share of the frames, by coin toss**, not every other one: many games do their work in every
  second frame, and a regular pattern would hit always or never.
- **No new machinery.** A rule that turns one function off with *Back on after* one frame does
  this already, and below one function a rule's strength is the chance it fires. Nobody would
  think of it, so it gets a slider.
- **Being a rule is the point:** strength maps, triggers and notes can move it.

### How it went (2026-12-30)

One function at a time, 15 s, unguarded, 119 functions on six games (`--repeat 20`):

| | Still moving | Picture visibly different | Both |
|---|---|---|---|
| Switched off | 106 | 28 | 15 |
| Runs twice | 116 | 17 | 14 |
| Every other frame | 118 | 17 | 16 |
| One frame in four | 118 | 21 | 20 |
| Coin toss | 118 | 19 | 18 |

- 11 functions moved and showed when dimmed and not when off.
- **Random busy ones each frame** (`--kill 8`, 30 s, unguarded, 48 runs): 2 a frame kept 35
  moving, 6 a frame 31. Two or six switched off one by one kept 42 and 36, random bytes 31 and 14.
  Four games hardly mind (61 of 64); Lufia II died in all 16 runs and Zelda in 11, because some
  function there can't be missed even once.
- **The crash guard sorts that out.** Six guarded runs of two minutes, Lufia II and Zelda among
  them: none gave up. Lufia II took 2 and 7 rollbacks, in the first two seconds, Zelda 1.
- **It shows more often than off**: in 46 of 48 runs at 2 a frame the end looked different.
- Found in the app: a protected function shut its own skip rule out. It is let in now.

## #106 What do they do?

#105 ended with "you have to find the good ones by trying", and so did #34, #60, #95 and #97. The
app has a copy of the whole machine, so it can do the trying. The machine is the same to the bit
each time: play the next seconds as they are, and again with one function off, and **every
difference is that function**. No noise to measure against.

- **150 frames each, with buttons pressed** (walk each way, jump, act), the same ones every time.
- **The picture every tenth frame**, the notes, and whether it stopped or crashed.
- **In slices between frames**, while the game plays on, as in #104.
- **Pictures, not numbers**, are the answer: both side by side, cut out around what differs.

### How it went (2026-12-30)

`--effects 64`, one moment a game, about 3 s for all 64 (at 50 ms each):

| Game | Picture differs | Only the sound | Stands still | Crashes | The same |
|---|---|---|---|---|---|
| Pocky & Rocky | 24 | 0 | 1 | 1 | 38 |
| Goof Troop | 30 | 1 | 2 | 0 | 31 |
| Zelda | 10 | 0 | 6 | 0 | 48 |
| FF6 | 6 | 0 | 12 | 0 | 46 |
| Lufia II | 7 | 2 | 5 | 0 | 50 |
| FE4 (scrolling text) | 2 | 0 | 6 | 0 | 56 |

- **About a third do something** where the game is played, and the list says which. Among them: the
  player gone, in pieces or in one colour, the waves standing still, text smeared, and in FF6 the
  story breaking off into a battle.
- Slices of 7 frames and all at once give the same 53 answers for 200 functions, and the game and the ROM are
  as they were after every slice.
- Slower in the app, where it only gets 9 ms of each frame: ten seconds or so at full speed
  (reckoned, not timed: the offscreen tour runs at a quarter of the speed).
- An answer belongs to its moment. The FF6 battle didn't come back with other buttons.

## #107 Only the ones that show

The roulettes pick among the 64 busiest functions, and #106 says that half to nine in ten of those do
nothing, and a few can't be missed at all. So: let a rule pick only from the ones that showed or
sounded different and let the game go on. The app finds them out by itself when such a rule starts.

### How it went (2026-12-30)

`--kill 8 3`, 30 s, unguarded, 8 seeds on six games, 48 runs each. *Clearly different*: over 2% of the
picture on average.

| 3 functions... | Clearly different | And still moving |
|---|---|---|
| off for good, of the busiest (#34) | 21 | 17 |
| off for good, only the ones that show | 32 | 25 |
| a random byte of code instead | 35 | 10 |
| skipped each frame, of the busiest (#105) | 48 | 32 |
| skipped each frame, all but the ones that stop it | 48 | 40 |
| **skipped each frame, only the ones that show** | **48** | **45** |

- **The best numbers of any code corruption here**, without the guard. The three that stopped were Zelda's.
- With the guard, two minutes a game: 11 crashes caught and one run given up when picking from the
  busiest, **none** when picking from the ones that show.
- Being different is partly the game falling out of step with the clean run, not only a broken picture.
- FF6's opening ran into a battle with somebody who has no business there yet, menus and all.
- Off for good on Pocky & Rocky got worse, 2 of 8 still moving against 6: a function it can miss
  for 2.5 s isn't always one it can miss for 30.

## #108 What does each line do?

*What Do They Do?* (#106) tells what a whole function is for. *Change It* (#60) lists the lines inside it that can
become something else, with how risky each is, but not what any of them *does*: which number is the walking speed and
which decision keeps you out of the wall took trying them one by one.

**Measured first** (`corrupt-smoke --lines`): every change the editor offers in the functions that show, one at a time,
150 frames ahead from one moment, the same buttons pressed. The machine is the same to the bit, so whatever differs is
that change.

| game | changes tried | the same | show | only sound | stand still | crash |
| --- | --- | --- | --- | --- | --- | --- |
| Goof Troop | 400 | 153 | 220 | 4 | 23 | 0 |
| Zelda | 222 | 155 | 60 | 0 | 4 | 3 |
| Pocky & Rocky | 400 | 163 | 221 | 0 | 14 | 2 |
| FF6 | 65 | 42 | 21 | 0 | 2 | 0 |
| Lufia | 223 | 76 | 111 | 8 | 27 | 1 |
| Fire Emblem 4 | 20 | 5 | 5 | 0 | 10 | 0 |

650 of 1,330 show or sound different and go on, 80 stop the picture and 6 crash within 2.5 s, at some 50 ms each.

**Design**

- A button in *Change It*, *What Does Each Line Do?*. It tries every line of this function, a bit between every two
  frames, with the same probe as #106: a patch of some bytes instead of the return at an entry.
- What is tried for a line: a number at a quarter and at three times its size, a decision the other way, the other half
  of a pair, a call skipped. Not a call to another function (there are hundreds) nor the whole function twice (*Try 5 s
  Ahead* does that).
- A column, *Tried*, with the choice that did the most and let the game go on. A click on it sorts by that. The tooltip
  has every choice tried.
- Selecting a line shows the two pictures and sets the editor to the choice that did it, so *Apply* does what the
  picture shows. A line kept in the recipe keeps its own choice.
- Lines that are changed now aren't tried: the answer would be about the change, not the game.
- Closing the window stops it.

### How it went (2026-12-30)

- Built as designed. The probe of #106 takes any bytes now, so both use the same one; `corrupt/line_tries` says what to
  try for a line and which answer tells the most.
- By kind of change, in the six games: the other half of a pair shows or sounds different most often (266 of 438), then
  a decision the other way (128 of 254; it also stops the picture most often, 22 times), a skipped call (36 of 77), a
  smaller number (106 of 260) and a larger one (114 of 301).
- Filmed from what it found: in Pocky & Rocky one `LSR` made `ASL` draws everybody somewhere else, with their
  shadows left where they really are. In FF6 one number is where the message window's blue comes from.
- What it finds is for 2.5 seconds of one place. Of 15 lines filmed for 8 to 10 seconds, 2 (one in Goof Troop, one in Zelda)
  had the picture stand still at the end, and 7 showed nothing at all in the film's scene, which starts elsewhere and
  has other buttons pressed.

## #109 Surprise Me

#106 finds the functions that show, #108 the lines in them. What's left is work a machine can do: pick some and
change them. One button that corrupts *code*, that you can see, and that the game survives.

**Measured first** (`corrupt-smoke --mix`): three lines changed at once, no crash guard, 20 seconds of somebody playing,
16 tries on each of six games. *Clearly* is more than 2% of the picture apart from the same play without it, on average.

| three lines | still moving | clearly different |
| --- | --- | --- |
| of those that show and go on, checked together 10 s ahead with other buttons, picked again if not | 92 of 96 | 73 |
| the same, not checked together | 94 | 64 |
| of all the lines in the functions that show | 69 | 25 |
| of all the lines in the 64 busiest functions | 90 | 31 |

**Design**

- `LineMix`: tries lines one at a time (2.5 s each) until 12 do something, then sets of three together for 10 s, and takes
  the first set that shows and goes on. Lines that cover more than 60% of the picture only when there's nothing else.
- *Surprise Me* on the Functions page. When nobody knows yet which functions show, it finds that out first. The three go into
  the recipe as ordinary changes (*Change It* shows them, each can be taken out), and corruption starts if it's off.
- Again: the last three go back to the game's own code, unless you edited them, and others take their place.

### How it went (2026-12-30)

- As the app does it, choosing from lines nobody has tried: **93 of 96 still moving, 66 clearly different and the other 27 a
  little**. The first try took the lines in the order they came and showed less (95 moving, 59 clearly): now
  the ones that change the most of the picture go first.
- The 27 are 16 of Zelda's and 10 of Goof Troop's, where it is mostly the player's own sprite: a small share of the picture,
  and hard to miss.
- Choosing plays 4,300 to 7,900 frames ahead: 2 to 3 seconds of computing, so some five in the app beside the game (reckoned),
  and ten or so more the first time in a game.

## Review of the day's code

Two readers went over everything from #97 to #107: one the engine and the session, one the windows and the files. 16
findings, all fixed, each with a test where a fake can show it:

- **Skipping (#105) beside another change on the same function.** In a frame where the function was skipped, its first
  byte is a return, so "runs twice" (#97) looked as if it was gone: the guard put back half its jump, and a hotkey or
  timer in that frame did nothing. What rules turned off for a moment now comes back before anything else in a frame,
  and `Engine::change_in` looks under the return.
- **Turning corruption off in a frame with skips** left those functions off for good. They come back now.
- **Every fourth note (#99) stays every fourth** after a rollback, an instant revert and from a saved moment: the notes
  not counted yet go with the checkpoint.
- **Characters (#104)** looks with the ROM as it was when it began, whatever rules change meanwhile, and cuts the
  pictures out of a frame of its own (paused, the screen could hold *What do they do?*'s last one).
- **The ones that show (#107)** waits for the look to end: a rule that keeps its first pick kept the first one found.
- **The rule editor** changed a follow rule by opening it: a sixteenth became 0.06, and a missing end was filled in.
- **What did that? (#98)** repeated an old error over every other message, and lost its answer on a rename.
- **Change It**: a function running three times could lose its line, and keeping a number on its first instruction
  silently took the place of "runs twice".
- *What Do They Do?* counted earlier looks too, the Skip slider didn't follow its rule's Strength, and Find a value could
  say "Trying the buttons" for good.

A third reader went over #108, #109 and those fixes: 8 findings and an older one, all fixed. Unit tests cover
the put-backs (also the older one) and Change It, the UI tour the blank recipe and Back to Normal. The rest of the
session's part is checked by reading only: it has no fake.

- **Surprise Me in a new recipe with corruption off** (as it is right after a game loads) searched, found its lines and
  threw them away, saying the game hadn't started. The tour does this now, from a blank recipe.
- **Back to Normal, turning corruption off, a kept moment or another recipe** ends its search. It went on, and then
  turned corruption back on by itself.
- **It leaves your changes alone**: also one that's off just now (a hotkey, a timer), one kept while it looked, and a
  surprise you gave a hotkey, a timer or a note.
- **Its last lines go for good** also when their function is being skipped at that moment.
- **Only functions that run now** give it lines, and it finds out again when none of them does something: what showed on
  the title screen does nothing in the game.
- **Skipping beside a try (#106, #108, #109)**: the tries began from the ROM with the skipped function's return in it, so
  every line in that function did "the same". `Engine::undo_put_backs` takes it off the copy they begin from.
- **Change It** kept what you were typing only until *What Does Each Line Do?* ended. It stays now.
- The tour also gives one of a surprise's lines a button and presses again: the line stays, the other two go. But that
  line left the game so odd that nothing else showed, and the search took over 150 s. It gives up on a list after 24
  lines that do nothing now. Six timed presses in the app, Goof Troop, functions already looked at: 18 to 67 s. (That was the closed
  lid slowing the whole app: 2.5 to 3.5 s since `2026-12-31-spree-plan.md`.)
- Older: a test 5 seconds ahead filters every write after its frame, also the one that turns a function back on, so a
  short *Back on after* was judged as off for good.
