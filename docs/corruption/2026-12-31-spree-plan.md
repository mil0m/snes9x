# The last day of the year: the spree of 31 December (#110 and on)

**Status (2026-12-31):** on the branch `spree-2026-12-31`, which starts from `spree-2026-12-30`
(#97 to #109, not merged) with `master` as of UX-42 merged in. Each piece has a card on the day
page (`docs/corruption/days/spree-2026-12-31.json`). A section here per piece: the choices first,
*How it went* after.

## #110 Kill switches and changes that follow a trigger

Rules can wait for something in the game's memory since #90 (*Only while*). The two things that
touch the game's code most precisely couldn't: a kill switch (#34) and a changed line (#60) knew a
button and a timer. Now either can follow a memory trigger: *while Mario is in the air*, gravity
is another number.

- **It turns, it doesn't hold.** The switch goes off when the trigger comes true and on when it stops
  being true. In between, a button press or a click stands until the trigger turns again, as with the
  timer. The first frame a trigger is seen sets it either way.
- **`while` or `while_not`**, one trigger, not together with a timer: two clocks for one switch
  can't be explained in a sentence.
- **After the crash guard puts a change back**, the change stays out until the trigger turns again,
  not at the next frame.
- **The same list of triggers** as in the rule window (`TriggerList`), with *New trigger...* in it.
- A trigger the game doesn't have is never true, for `while` and `while_not` alike: the code stays as it was.

### How it went

- Works on a real game with a trigger found by the app's own means: in Pocky & Rocky bit 1 of
  `$7E0009` is *left*, and with the one number at ROM `$0183D2` changed while it is on, the enemies'
  faces are gone while you walk left and there when you stop. Of 480 frames 43 differ
  from the clean run, all while walking; every frame after is the clean run's to the pixel.
- What lasts, lasts: in Goof Troop two numbers that damage the tiles as they're copied (`$000457`,
  `$000A12`) leave the scene broken after you stop walking. The switch puts back the code, not what
  the code did.
- `corrupt-smoke --clip` takes `CORRUPT_CLIP_TRIGGERS`, and with `CORRUPT_CLIP_BUTTONS=1` lists which
  bits of work RAM are the buttons. All eight walk and attack buttons were found at once in Pocky & Rocky,
  Zelda and Goof Troop.

## Trying lines without playing what can't matter

*What Does Each Line Do?* (#108) and *Surprise Me* (#109) play 150 frames for every value they try.
A line the game doesn't run in those frames can't do anything, and until a line is first used
its run is the clean run.

- The clean run marks each ROM byte that is run, read or copied (`CoreAccess::watch_rom_use`, the
  tracer's own marks on another table), and keeps a state every 10 frames.
- A try whose bytes are never marked is *Nothing*, unplayed. Any other starts at the last kept state
  before the first use.
- Not for games with a chip that reads the ROM past the marks (SuperFX, SA-1, S-DD1, SPC7110, C4):
  those play it all, as before.

### How it went

- `CORRUPT_LINES_CHECK=1` with `--lines` plays every try both ways. Six games: **no answer differed**;
  5 to 35% fewer frames. Less than hoped: most tried lines come from functions known to run, and run in
  the first frames.

## Full speed with the lid closed

Yesterday's *Surprise Me* took 18 to 67 seconds, and the work itself is two or three. The rest was
the Mac: **with the lid closed macOS lets ordinary sleeps run 5 to 7 times over** (16 ms became
about 120), so the app ran at about 14 frames a second. That is also how it ran for anyone playing
through the remote page with the lid down.

- Not `nice`, not App Nap, not the sound: each was tried and changed nothing.
- `std_chrono_throttle` now asks a small thread with a real-time deadline to wake it on macOS. That
  thread's sleeps are on time (14.0 ms asked, 14.0 ms slept, lid closed). It does nothing but wait and wake.

### How it went

- *Surprise Me* in the app, Goof Troop, lid closed: 2.5 to 3.5 s.
- The UI tour, which waits for the app all the way, now runs as three independent parts side by side
  (`TOUR_PARTS`): 5 minutes became 45 seconds, 78 pictures either way.

## #111 A write to memory, changed

*Change It* could change a number, a decision, a sum or a call. A quarter of a function's lines are
none of those: they write to memory (`STA`, `STX`, `STY`, `STZ`). They say what moves, counts and
is remembered, and what goes to the picture chip.

- **Not at all**: NOPs over it, so the memory keeps what it held. Also for `INC`, `DEC` and the shifts
  on memory, beside *the other way*.
- **Zero**, or **another register**: the same place, the same length, another opcode. Only the forms the
  65816 has (`STA $12,X` can be a zero or Y, `STA $7E1234` neither).
- A kind of its own, `store`, in the recipe. An app from before it refuses such a recipe, as with `repeat`.
- *What Does Each Line Do?* and *Surprise Me* try them too. Rules don't: they change bytes, not lines.

### How it went

- `corrupt-smoke --lines`, six games, at most 400 tries each. The list of things to try went from 1571 to 3284.

  | Change | Tries | Shows or sounds, goes on | Picture stops | Crashes |
  |---|---|---|---|---|
  | not written | 303 | 38% | 3% | 1.0% |
  | zero | 236 | 48% | 4% | 1.3% |
  | another register | 542 | 45% | 4% | 1.8% |
  | a number, less or more | 379 | 38% | 6% | 0.5% |
  | a decision | 155 | 51% | 11% | 0.6% |
  | a sum | 312 | 60% | 6% | 0.6% |

- `--risk`, 30 seconds each, Goof Troop, Pocky & Rocky and FE4: 44 of 703 stopped the game (6%). Into a temporary
  byte 12 of 112, anywhere else 32 of 591; where else made no difference. So the Risk column says Low, and
  Medium for a temporary byte.
- *Surprise Me* with them (`--mix`): 95 of 96 kept moving (93 before) and 66 were clearly different (66 before). More
  kinds of surprise, not more visible ones.

## #112 Who sets it?

*Find* (#89) tells where the lives are. *Change It* (#60) changes code. Between them was a gap only somebody who
reads assembly could cross: which code takes the life away?

- **Watch one place live**, one or two bytes, while you play. An unseen look ahead would be quicker but can't lose
  a life for you.
- **Every write counts**, also one that writes what is there already: a speed set to the same 4 each frame is
  exactly the line you want. So it goes by the core's mark of a write (`S9xWramWritten`), not by comparing. DMA into
  work RAM through `$2180` sets that mark now too, and counts as the doing of the line that started it.
- **The lines run just before**, as they ran, through calls and returns, at the writer's last real change. The write
  itself is seldom the interesting line: the number is a line or two up.
- **Change It from any of them.** A line in no function the app has seen called (the main program, an interrupt) gets
  the stretch of code around it.
- Rows keep the order they came in. Sorting by count would move them under the mouse.
- What the corruption itself writes to memory isn't code of the game and isn't listed. Frames nobody sees aren't either.

### How it went

- Are those all its writers? `corrupt-smoke --writers` takes work RAM bytes that move, leaves out every write found,
  and plays the same buttons again: the byte must stand still. Six games, 232 bytes: 40 have a writer that can't be left
  out (the stack, a block move, a copy). Of the other 192, **185 stood still**. The 7 that moved took a way through
  the code that hadn't run before.
- 80% of the 926 lines are in functions the app knows; the rest get the stretch around them.
- Pocky & Rocky's clock, found this way: `AND #$003F` (every 64th frame), `LDA $0F12`, `SBC #$0001`, `STA $0F12`.
  `AND #$0003` and `ADC` make it run upwards, 16 times as fast, and nothing else in the picture changes.

## #113 Slow rot

*Surprise Me* (#109) changes three lines and is done. The best evenings go bad slowly: the game is fine, then
something is off, and an hour later nobody knows how it got there. *Slow Rot* is Surprise Me that goes on.

- **One line at a time, tried on top of those already in**, since it's together that they must go on.
- **Gentler than a surprise**: what changes more than 40% of the picture is left for another time, rather than taken
  when there's nothing else. One such line hides all that come after it.
- **Ten at once; then the oldest is mended for each new one.** So it doesn't end, and doesn't pile up.
- Only time in the game counts, so a pause doesn't rot. Lines are ordinary changes in the recipe. *Stop Here* leaves
  them, *Take the Last One Back* and *Mend It All* undo them.
- Where nothing is found it says so and tries again at its pace; the functions are only tried again (the slow part)
  every fourth time.

Found on the way: **the instant revert (#51) took back one surprise line in six.** The game plays on with them, but
they send the CPU for a moment where no code is, and the guard puts the line back at that. The probe has the same watch now, and
Surprise Me and Slow Rot leave such lines out unless the instant revert is off. *Change It*'s list says it of a line.

### How it went

- `corrupt-smoke --rot`, a line every 5 seconds, no guard, four runs on each of six games. Still moving after ten:

  | Lines | Moving after 3 | After 6 | After 10 |
  |---|---|---|---|
  | found as Slow Rot does | 23 of 24 | 24 | 22 |
  | any line of the functions that show something | 14 | 8 | 6 |
  | any line of the 64 busiest functions | 22 | 18 | 15 |

  (A run counts at each step by itself: one that stands still can move again after the next line.)
- The first try took lines that cover the picture when there was nothing else, as Surprise Me does: on three of six games
  (one run each) more than 60% of it was different within six lines. With gentle ones only it is 3 to 31% after ten on four games, 56% on FF6 and 79% on Pocky & Rocky,
  where the camera ends up elsewhere.
- About 1 s to find a line. Where little runs, often none: 27 of 40 times on FE4's map.
- Landings: 289 of the 1634 lines that show something and go on. Watching for them changes no other answer.

## #114 What does the memory do?

A rule on all of work RAM almost never does anything: most of its 131,072 bytes are unused, or written before they
are read. #96 watches how bytes move; that says little about what happens when one is changed. So ask the game,
as #106 does for functions.

- **One byte gets another value just before the game reads it, once,** and the next 2.5 s are played unseen against
  nothing changed. Only bytes that are read in that time: 3000 to 6600 in the games measured.
- **Sixteen at a time**, those first read at about the same time; only where something happened are they halved, down
  to one. Nine in ten do nothing.
- **A colour on the Memory page**, *Effect*: what shows, what is heard, what stops or crashes the game. It
  fills in while you play on. A byte you select can be tried by itself, with the two pictures.
- **A rule can pick only bytes that did something and let the game go on** (`"showing": true`), like Function
  roulette's *that show*. Nothing known yet: it is found out first.
- Not kept in the library: what a byte does belongs to a place in the game.

First measurement (300 bytes a game, six games, one byte poked every quarter of a second for 5 s, 72 runs an arm): any byte 0
runs clearly different; bytes the game reads 10; the smooth and jumpy ones (#96) 20; those that did something 38, with 58 still moving.

### How it went

- **In the app** a stretch of 8 KB (about 1600 bytes that are read) takes 66 to 81 s while you play, all of work RAM a few
  minutes. 194 to 255 of those bytes were worth picking.
- **The whole search** on six games: 2836 to 6632 bytes read in 2.5 s, 1200 to 1900 tries, 60 to 94 s with nothing else going on.
  FE4 took 4531 tries and 259 s.
- **Against one byte at a time**, 1500 bytes: 16 missed, none wrongly added; FE4 98 of 100 the same. A byte is missed when
  another in its sixteen hides it, such as one that crashes the game first and is found instead.
- **What it's worth**: poked every quarter of a second for 5 s, 60 runs on five games. Clearly different: 39 for bytes that did
  something, 17 for the smooth and jumpy ones, 10 for any the game reads, 0 for any byte. FE4: 3 of 12 against 3. There a map waits for you,
  and little of what it reads gets drawn.
- **Built and taken out**: when the left half of a sixteen does nothing, taking for granted that the right half did it. Two
  bytes can do something only together, so it gave 11 and 12 wrong answers on two games, and saved no tries.
- **It crashed the emulator.** On Zelda one byte turned on mode 7, mosaic and double width at once, and the core drew each
  block's rows twice as far down as it should, past the end of the picture buffer (`DrawTileMosaic` in `tileimpl.h`: a
  double width pixel doubles its column, and the row was part of the column). Any corruption could do that, before this too. Fixed, with
  a test that compares the picture with the ordinary width one.

## #115 Can a corrupted game break the emulator?

#114 found a byte of Zelda's memory that crashed Snes9x itself. The crash guard can't help there: the app is gone, with everything not
saved. So look for the rest on purpose.

- `./build-mac.sh torture <rom> [seeds]`: from eight places in a game, everything a corrupted game could reach is hit at random:
  the picture and DMA registers, HDMA tables that write them in the middle of a picture, video memory, sprites, work RAM, the running code, the
  CPU's registers, the sound ports. 90 frames each, the state saved and loaded halfway, in a build that stops at the first
  access outside an array (AddressSanitizer and bounds checks).

### How it went

- **One more**, after 91 seeds: a mosaic set just below the top of the screen made mode 7 begin above it. It only worked out a place outside the
  array and never read it, so it did no harm; it returns there now, and draws what it did before.
- **Then 18,000 seeds** on six games without anything. With both fixes taken out it finds the two of them in 91 and 166 seeds.
- What it can't see: a write that lands in the wrong place but inside the core's own memory.

## #116 Another function in its place

A kill switch leaves a function out, #97 runs it twice. The third thing to do with a whole function: **another one of the game's runs instead**.
It's code the game wrote, doing its own work with whatever this one was handed. *Change It* can already send one call elsewhere (#35); this is
at the entry, so every caller gets it, jump tables included.

- **How.** The first bytes give way to `JMP other` (called near: 3 bytes, the same bank) or `JML other` (called long: 4 bytes, any
  bank). The other one returns to whoever called.
- **Which ones.** Called the same way. The register widths its first instructions want must fit. Not one that calls this function
  itself: that would go round for ever.
- **Pictures, not a list of addresses.** Nobody can tell from a name what a stand-in will do, so the app tries 40 of them ahead, unseen
  (#106's probe), beside the function being off, and shows the ones that do something of their own.
- **It is a change (#60)** of a new kind, `stand_in`: the guard, the blame, buttons and the recipe work as for the others.

### How it went

`corrupt-smoke --become 8` on six games, for the 82 functions that show when off, 2.5 s each:

| Stand-in | Tried | Went on and showed | Something off doesn't do |
|---|---|---|---|
| Not running here now | 552 | 432 | **177 (32%)** |
| In another bank | 184 | 144 | 47 (26%) |
| Running here now | 497 | 425 | 105 (21%) |
| Wants other register widths | 106 | 49 | 10 (9%) |
| Calls the function itself | 48 | 6 | 4 (8%) |

- The last two are left out. Of every five tried, three aren't running now, one is, one is from another bank.
- **As the app does it** (40 for each): 78 of the 82 functions get some, about 10 each. The first of them held for 20 s without the guard:
  70 of 78 still moved, against 75 with the function off.
- **What comes of it** is the best of the two days: Goof Troop clears the stage and shows the password, Zelda has two Links, FF6 goes into a
  battle from the opening's dialogue.
- 40 take 4 s in the app.
- *What Does Each Line Do?* and this window share one search: whoever asks last has it, and the other says so.

## #117 What could happen here?

*Surprise Me* chooses for you. *Stand In…* and *What Does Each Line Do?* let you choose, but you must pick a function first, and nobody knows which. So
start from the other end: **show what the game could do from this moment, and let the player pick by picture**.

- **What is tried**: a function that runs now, then a line of it changed (#108) or another one in its place (#116), half each. Half the tries go to
  functions that gave something new before.
- **What is shown**: only a picture unlike all the others. The screen is cut into blocks of 4 x 4 pixels, and a block counts when it differs
  from the clean game. If more than half of two pictures' blocks differ in the same way, they are the same picture. What breaks the game, or
  lands where no code is, isn't shown.
- **One on top of another**: a pick goes into the game and the recipe, and the next look is with it in.

### How it went

`corrupt-smoke --what-if` from one moment in each of six games, 200 tries, three times:

| Tries that go back to a function that gave something | New pictures after 50 | After 100 | In all |
|---|---|---|---|
| None | 219 | 368 | 622 |
| 30% | 225 | 399 | 710 |
| **50%** | 221 | 417 | **713** |
| 70% | 238 | 407 | 725 |

- That is about 40 pictures for each 200 tries, by the rule of then (#118 made it stricter). Lines and stand-ins give about as many. A function turned off was tried
  too and added little, so it's left out.
- **On top of each other** (`--what-if-on-top`, 36 runs, one picked by chance every four seconds, no guard): after six picks **32 of 36** games
  still move, against 17 of 36 with changes from the same picker that nobody tried first. Clean: 36.
- In the app 18 pictures take 6 to 10 s, while you play.
- A place with little going on gives little: Lufia's menu gave none twice.

## #118 Data for *What If…*

The gallery only changed code. A game is as much its data: how far a jump goes, which picture comes next in a walk, what a text says.
Nobody can point at those bytes in a ROM, but the tracer knows which ones the CPU reads, and the first unseen run says which it reads *in the next seconds*.

**Counted wrong first.** By #117's rule data gave 424 pictures where code gave 257. Looking at them showed why: in FE4 and Lufia nearly all were one tiny
sprite, a bit different each time. A page of those is dull, so small differences in the same spot are one picture now (`same_spot`: at most 40 blocks
each, about a character, and within 3 blocks of each other). `corrupt-smoke --what-data 140` with that rule, one moment on each of six games:

| 840 tries of | Pictures | Unlike all those of code | Stop or crash |
|---|---|---|---|
| Code, as before | 120 | | 139 |
| Data, any value | 108 | 81 | 54 |
| Data, a little more or less | 93 | 66 | 32 |
| Data, what a byte close by holds | 105 | 81 | 41 |
| Data, zero | 102 | 75 | 47 |

- **Not more, but others, and it breaks a third as often.** In the gallery (`--what-if 100`, three runs) the number stays the same whatever the share: 290
  pictures with none, 299 with a third, 280 with half, 285 with two thirds. A third of the tries, then, for the variety: about a third of the page is data.
- That is about 17 pictures for each 100 tries, so a page of 18 takes about 100 tries, 5 to 13 s in the app.
- The value is by chance, or what a byte read close by holds.
- Bytes a DMA copies are left out: those are pictures and sound, and there are thousands of them.
- **On top of each other**, 24 runs of six picks: 20 still move, 10 with untried ones.
- In a recipe it is a change of the kind `data`, so buttons, timers, triggers and the guard work as for the others.

## #119 The wrong one handed over (measured, not built)

A function is told what to work on in the registers: X says which enemy. So a few instructions before its own (a stub, as in #97) could hand it the
neighbour's. Eight ways were measured on 107 running functions of six games: X or Y two further or two back, A one more or one less, Y in X's
place and the other way round.

- **95 of 100 did nothing at all** (45 of 856 showed), and 19 gave a picture unlike the ones before: 2%, where the gallery's lines, stand-ins and
  data give about 17%.
- Most functions fetch their numbers from memory themselves. The lines that do so are already changed by #108.
- One in four functions has no room for a stub in its bank or begins with a branch.

Taken out again.

## #120 The GIF is the moment

People show each other glitches as GIFs (#100). The one who gets it can only look. A kept moment is about 120 KB, a GIF often a megabyte, and the GIF format has
a place for anything (an application extension, which viewers skip). So the moment goes along in every GIF, and a GIF dropped on the Moments page
gives the exact playback, with the pad to take over.

- Another game's moment is refused with the game's name, and one you already have is found again instead of doubled.
- The file is a stranger's: walked block by block, never past its end, at most 64 MB, then read by the moment's own checked reader.
- It holds a save state and the name of who kept it, as the moment's file does. The tooltip says so. Never the ROM.

## #121 The Explorer grows its finds

The Explorer (#45) throws dice each time and forgets what it found. What If… (#117) showed that changes on top of each other go further than one, so
the Explorer gets the same two ideas:

- **Change**: one to three changes as What If… tries them (a line, a stand-in, data the moment reads).
- **Grow**: one of the best twelve so far plus one more change, or one fewer. Eight changes at most in one recipe.
- **One of each look**: with growing, the list filled up with a find and its near copies. Of finds whose pictures look alike through the second half,
  only the best stays now.
- A function a change itself calls or silences doesn't count as *acting different*: the change did that, the game didn't.

Measured on six scenes, the list 48 long, both with one of each look:

| Tries a scene | Finds with | without | Sum of the finds' numbers with | without |
|---|---|---|---|---|
| 250 (24 long) | 122 | 115 | 704 | 628 |
| 800 | 252 | 244 | 1377 | 1248 |

- **About a tenth better**, in five of the six games at 800 tries, and just behind on Goof Troop. The best single find is about as good without.
- I expected growing to pay more the longer it runs. It didn't: 12% at 250 tries, 10% at 800.
- The better reason is what they look like. On FF6 one skipped jump turns the walk along the cliffs into a battle with Kefka. On Zelda, changes sent Link to a
  hidden passage, into a room of beds and into the message from the dungeon.
- A tuft of finds still ends in garbage: twice the scene's edges is allowed by the score, which was tuned on people's ratings (#83).

## #122 Pictures of kept moments

The Moments page listed names and dates. After a good evening there are ten called *Low WRAM roulette, 31 Dec*, and the only way to know which is
which was to play them, which ends your own game. Now each shows how it ended and the picked one six pictures across its run.

- `snes9x-explore --strip` plays the moment unseen, in a process of its own: about 1 s for 10 s of game, one at a time, at low priority.
- The pictures stay on this computer, not in the shared library: they can always be made again, and a library in git shouldn't grow by them.
- A moment that ends on a black screen shows the last picture with something in it.

## #123 More Like This

The score can't know what somebody likes. So a button on each candidate: explore from this one on. Every try is the find with one more change, or one of
the added ones fewer, and what comes of those.

- **Measured against the find itself**, not the untouched moment: the control and the 37 runs of normal play have the find's recipe in. Otherwise
  everything would count as very different, and near copies would fill the list.
- **From its writes, not its recipe.** The first version played the recipe again. On Zelda that gave the ordinary house instead of the find: its rule rolls dice
  over the code known at that time, and another run knows other code. The find's moment has every write at its frame, so each try replays those and
  adds its own changes.
- FF6, one skipped jump that turns the opening walk into a battle with Kefka: 120 tries in a minute gave 18 other battles with Kefka, all of which play back exactly.
- Zelda, the menu that opens by itself: 8, in three quarters of a minute.

**A What If… for sound** was looked at too and isn't worth it: of 1,200 changes to code, 4 were heard and not seen.

## #124 Kept things do it again

Found while building #123: a find played from its recipe gave another game. A rule on the ROM rolls dice over what is known when it fires: the
known code, the busiest functions, the jump tables. The app learns more of the game each minute, so the same dice fall elsewhere.

Measured with the 252 finds of #121: each one's own run, its recipe, and its recipe made exact, after the game had been played six more times from the same start.

| Kind | Finds | Recipe as kept until now | Exact |
|---|---|---|---|
| code | 66 | 11 | 65 |
| data | 39 | 10 | 39 |
| grow | 73 | 44 | 72 |
| kill | 5 | 3 | 5 |
| swap, ram, change | 69 | 69 | 69 |
| All | 252 | **137** | **250** |

- **The moment has the answer already**: every byte written, and in which frame. Each becomes a change that *goes in after* so long, a new property of a change.
- **When matters.** The first try put the same bytes in from the start, as What Did That? did: 16 of the 66 code finds. That button got the timed ones now too.
- About eight changes a recipe, 73 at most. The rules stay in the recipe, those on the ROM turned off.
- It works on any kept moment, so the Moments page has the button too.

## #125 The one that got away

You press Back to Normal and then see that what you had was worth keeping. *Keep This Moment* couldn't reach it: the
history starts again at every jump.

- **What a jump cuts off is set aside**: Back to Normal, a new run, a loaded state, a rewind, a reset, or a kept moment played. Only when corruption wrote
  something in it and it's 2 s or longer, so a quick second press or some plain play doesn't push it out. One at a time.
- **The panel offers it** for three minutes of play: *Keep What You Left (20 s)*. *Keep This Moment* within 2 s of the jump means the same.
- **It's checked as any other** when the game was still there to copy (Back to Normal, a run's start). After a load or a rewind the game is gone already,
  and the message says that it couldn't be checked.
- It has the recipe that ran for most of it, also when you've opened another since.

### How it went

In the tour on Goof Troop: 20 s left behind, kept after Back to Normal, and they play back exactly. A rollback by the crash guard or
by a crash watch isn't offered: what it threw away ends in a crash.

## #126 The game's own knobs

Most ways to corrupt a game break something. But among its numbers are its speeds, its gravity and where things are drawn, and turning one of those *bends*
the game. Which are they? Nothing in the code says so, but trying does:

- **A knob turned down and up a little moves things opposite ways, and turned further, further the same way.** An index, an address or a flag does nothing of
  the kind: any other value is something else altogether.
- What moves is read off the sprite table, frame by frame. A speed adds up over the frames; a place is off by the same distance at once.
- It's tried on **the last eight seconds you played**, with your buttons, because a number only shows when it's used. The recorder of kept moments has them.
- Each found one gets a slider: the other way round, none at all, the game's own, up to four times as much. It's an ordinary change in the recipe.
- A table's equal numbers turn as one, whichever sign: Goof Troop walks right by `$0180` and left by `$FE80`.

### How it went

Better than I thought: the measure is nearly yes or no. On scenes with someone walking around and pressing buttons, three processes, about a minute a game:

| Game | Numbers tried | Move something | Knobs | Of them speeds |
|---|---|---|---|---|
| Goof Troop | 1246 | 455 | 53 | 4: walking, each way, and a fish |
| Zelda | 961 | 257 | 60 | 1: how fast Link walks |
| Pocky & Rocky | 1286 | 332 | 36 | 10: walking, sliding, shots, and a drift where there was none |
| FF6, a dialogue | 1077 | 105 | 5 | 0 |
| Lufia, a menu opening | 3024 | 856 | 5 | 0 |
| FE4, a map standing still | 3237 | 156 | 0 | 0 |

- The first version said a speed is what's further off *at the end*, and threw Link's speed away: he walks into a wall. It asks now whether things get further
  apart than they begin.
- Data read once is a picture being unpacked: 57,000 bytes on FE4. What's read in most half seconds goes first, and the app stops after three minutes.
- Sixteen-bit numbers in tables are told by turning the high byte too: it goes the same way, much further.
- **With a camera that follows, walking faster doesn't move the player but the background**, so the scroll of the four backgrounds counts too. None of these
  scenes has such a camera (the numbers above stay as they were); a made-up game that has one is in the tests.
- Only what moves is found. A timer or a count of lives isn't.

## #127 Knobs are kept, named and shared

A knob is something known about a game, like a function's name. So each player has a file with theirs in the game's folder, `knobs.<you>.json`, with the pictures
beside, and everyone sees everyone's. You can call one *walking speed*; the others see it as *walking speed (you)*. **Find More** adds to the list
instead of starting over. A knob whose number isn't in the loaded ROM (another version's) is left out.

## #128 Bends rather than breaks

The claim behind the knobs is that a game goes on with them turned. Measured: eight at once, each turned at random between *the other way round* and four times as much,
then a minute of someone pressing buttons, 20 times a game. Beside them eight other numbers that also move something, turned as far, and the same with any value.

| Goes on for a minute, of 20 | Goof Troop | Zelda | Pocky & Rocky | Together |
|---|---|---|---|---|
| Untouched | 20 | 20 | 20 | 60 of 60 |
| **Eight knobs** | 20 | 18 | 20 | **58 of 60** |
| Eight other numbers, turned as far | 5 | 11 | 5 | 21 of 60 |
| Eight other numbers, any value | 7 | 9 | 6 | 22 of 60 |

- Part of it is that a knob has been tried: four of its values went on for eight seconds when it was found. The other numbers had one try.
- Drawn like that, most sets changed little to look at (27 of 60 differ on over 2% of the picture): places turn up more often than speeds, and many are on screen for a moment.
- So **Surprise Me** in the Knobs window always takes a speed, up to half of those there are, and fills up to eight with places. That way **59 of 60 go on and 46 look
  different**. A speed is never turned to about nothing: standing still is no surprise. Pressed again, those go back and others are turned; what you turned yourself stays.
- Measure: `SNES9X_KNOBS_LAST=<a search's output>` with `--knobs`, `SNES9X_KNOBS_MANY`, `SNES9X_KNOBS_SURPRISE=1` for the button's own way.

## #129 Taken in hand

*Characters* (#104) knows where the game keeps each of them. That's enough to pick one up:

- **The page shows the game's screen as it runs, with a box around everyone found.** Drag one: its places are written each frame, right before it, with where it was taken plus how far
  the hand went. Nothing the game does moves it meanwhile. Let go in a movement and it flies on, from wherever the game has it, a little slower each frame.
- Every place of a direction kept the same way goes along, not only the best one: some games have two.
- Where a box goes is worked out from the position itself, since a game hands out its sprites anew each frame. Some games keep places on the screen, some in the world; so it's tried
  with the way each background scrolled and without, and whichever has sprites there counts.
- The writes are recorded like Paint's, so a kept moment has them. No rule is made: *Holds Still* is there for that.
- The game plays while the mouse is over the picture, though the Workshop is in front.

### How it went

Held half a second a little way off, in eight scenes a game: of 247 sprites, 212 stood exactly where the hand was (Goof Troop 38 of 45, FF6 52 of 54, Zelda 104 of 104, FE4 8 of 9). Lufia's
35 were one pixel off for the most part. Most stay where they're put down; in FF6 and Lufia somebody walking goes on from there or snaps back to the path. Nothing crashed. Pocky & Rocky
had nobody to be found in the scenes tried: nothing in them was a sprite the search could move.

- A place of one byte ends at 255, so nobody can be carried out of the part of the room it counts in.
- It isn't only people. FE4's towns are sprites too: the whole map of them came along.

## #130 What else could it be?

A game keeps who somebody is, what they do and how they're drawn right beside where they are. So:

- **Every byte the game reads within 64 before and 128 after a character's position is tried as another**, unseen, one at a time (`EffectProbe`, as *What If…* does with lines). Bytes
  nearer to somebody else's position are theirs and left out, and so are the positions.
- First what the *others* on the screen have at the same distance from their own position (a soldier with the other soldier's number), then a step up and down, then any value; half of
  the last on bytes that already did something.
- A picture is kept when it looks unlike every other so far, and less than 30% of the screen changed.
- One that's picked is written once, or held by an ordinary rule (freeze, with the value, each frame).

### How it went

Fifteen characters in Goof Troop, FF6 and Lufia, every byte around them: 1 to 38 pictures unlike each other in 1 to 14 s, more than ten for ten of the fifteen. A soldier in FF6
turns into a chocobo, Lufia's girl into a blond boy outside the house, the man in the hat into half of Goofy, a fish, a stack of barrels, or bits of everybody at once. Others stand in
another pose, walk off or are gone. Eight things in FF6's first scene that count as characters did nothing in 8,500 tries.

Do they last? Each of 231 pictures from scenes that go on by themselves was played for twenty seconds with buttons pressed. **Written once, 216 went on; kept by a rule, 209.** After five
seconds 197 and 192 still looked different from the untouched game. Most of those that didn't were FF6's two soldiers (kept: 55 of 75 went on), in a
scene that waits for them to walk. (Two more of Lufia's scenes stand still by themselves, so nothing could be told there.)

## #131 What could it do?

#130 changes the numbers of one character. The other half is the code: *What If…* (#117) for **the one you picked**. The same search, the same window, with another idea of what is
worth a picture: at least 40% of what differs is where that one stands (or within 20 pixels), no more than 12% of the screen differs, and two small differences in one spot are two
pictures when they look different (in *What If…* they're one).

### How it went

Fifteen characters in Goof Troop, Lufia and FF6, 120 tries each: **143 pictures of what happens to that one**; of the pictures *What If…* finds in as many tries, 58 do. In the app 18
come in 11 to 30 s. Goofy walks on the sea or becomes a stack of pieces, Lufia's people lose
or swap their upper halves or turn pale, FF6's soldiers are gone from their armour.

**The code that handles this one, first: measured and not built.** For twenty unseen frames every instruction that read or wrote one of the character's bytes was noted, and the functions
they are in were tried first. That found the functions (1 to 38 of them), and no more pictures: 132 to 143 in the same tries. Sticking to them altogether was worse in Goof Troop (56 to
84, by a wider net). Most of what changes somebody is in data and in code that never touches those bytes: what draws, what copies tiles, what says how far a step goes.

## #132 A kept moment, mixed into this one

Random bytes in work RAM are values the game never had there. Another moment of the same game has values it did have, only for another room, another map, somebody else. So: **pieces of a
kept moment's work RAM, 16 bytes to 16 KB, put into the running game in the same place**, unseen, and a picture of each that gives something new.

- A piece counts only when it differs in a byte the game reads in the next third of a second. Half the tries stay inside or around pieces that already gave something, four times smaller or larger.
- `$1E00-$1FFF`, where games keep the stack, stays the game's own.
- What's picked is written once. There's no rule for it: the game goes on from there, and F8 keeps what comes of it.

### How it went

`corrupt-smoke --from-then`: four moments thirty seconds apart in each of six games, 2,226 pieces, against the same bytes in another order and against random ones:

| | Pictures | Broke the game | Played 20 s more: went on | Still different then |
|---|---|---|---|---|
| **As they were then** | 290 | **70** | **214 of 216** | 124 |
| The same, shuffled | 361 | 603 | 199 of 205 | 147 |
| Random where they differ | 514 | 282 | 237 of 255 | 168 |

Fewer pictures, then, and a quarter of the crashes. What the numbers don't say is what they look like: random bytes give noise and odd colours, these give mixtures. Lufia's shop with the
town's walls through it, Fire Emblem's lords in front of the wrong country, one lord with another one's face, FF6's river with the sky of the scene before. Two moments of one room have
little to give each other: Goof Troop gave 35, Pocky & Rocky 4.

## #133 Words changing places

A game's text is letters counted from a byte of its own: `a` is `$61` in one, `$1A` in another. Old hands find it by typing a word they see and searching for the same steps between letters.
Nobody has to: counted from the right place a ROM reads as English, from any other it doesn't. So the app **finds the text by itself**, and an op **changes its words**: another of the
game's words of the same length, its own letters mixed up, or words somebody types. No pointer, no text command and no code is touched.

### How it went

Twelve ROMs, every byte tried as `a`, counting the different words that read as English:

| | The right one | The next best |
|---|---|---|
| Fire Emblem 4 (English) | 5,103 | 158 |
| Fire Emblem 5 (English) | 5,057 | 180 |
| FF6 T-Edition | 4,351 | 398 |
| Lufia II | 1,479 | 283 |
| Zelda | 409 | 59 |
| Goof Troop (capitals only) | 355 | 50 |
| Japanese games, and Pocky & Rocky | none | 35 to 182 |

So: at least 250, and three times the next. Finding them takes 0.1 to 1.2 seconds, beside the game as it loads.

The first films showed what counting didn't: Zelda's status bar came apart (a table with "ALAL" beside "XALAL") and Fire Emblem's text ran out of its box (the byte before "It" was a command
and, by chance, a letter). Hence only whole texts, with many different words, a word begins at its capital, and one seen once that is a common word but for its first letter is that word.

`corrupt-smoke --words 60 90`: every word changed, then 90 seconds played, five seeds in each of five games:

| | Went on, moving |
|---|---|
| Other words of the game | **25 of 25** |
| Letters mixed up | 25 of 25 |
| Any letters | 25 of 25 |
| Any bytes in the same places | 14 of 25 |

Going on isn't what the words are for, then: any letters do that. They're for reading.

A new rule for functions, scripts, jump tables or words now starts with the whole ROM: it used to start with 120 KB of it, which had few of them.

## #134 Export Patch

*Export ROM…* writes the whole corrupted game: not a file to send a friend. **Export Patch…** writes only what differs, as BPS: the patch format emulators read, with a checksum of both ROMs, so
it says so on the wrong one. Only what's in the ROM: rules on RAM, sound or the picture need the recipe. The test has Snes9x's own patcher put the ROM together from the clean one and the patch.

## #135 The show

The explorer finds more than anybody looks at: a list of rows like `flip branches x1, every 60 frames`, each played with a click, rated with another. So there are no ratings to tune the explorer on yet (#83). So the finds play
themselves, one after another, in the game, and the one watching says *Good Find* or *Not a Find* as they go by.

- The best first, but not one kind or one moment after the other; what somebody hasn't rated before what they have; what they called no find never again.
- Three or fewer left: the explorer looks for more, in the kept moment explored least, five minutes at a time. With nothing kept at all, the seconds just played are the first moment. So it starts from nothing.
- A button on the pad takes over, with the corruption the find had made. *Go On* carries on.
- All of it was there: a find's run is a kept moment, and those play back exactly. New are only the order (`corrupt/show.*`) and the window.

On the way: the Explored page left a hole between the list and the pictures of the picked one, up to half a page high. Closed.

## #136 Which sound plays for which

A game doesn't play its sounds itself: it writes a small number to one of four ports, and a program on the sound
chip's own processor does the rest. Hand the chip another number and the jump plays the door's sound.

**Design.** Nothing says which port carries what, and it differs: Pocky & Rocky counts on one port and orders on
another, Fire Emblem orders on the fourth, Zelda has music, two kinds of effects and one more. So the app learns by
listening, only in frames that are really played: a number written in a frame with at most 12 writes is an order;
the ones around a transfer of music or instruments aren't, nor a port that counts, nor 0, nor anything from $F0 up
(stop and fade in all six games). A swap keeps to its port. When the chip says a swapped number back, the game gets
its own, or some games would wait for ever. The swaps are part of the save state's trailer, so a kept moment, a
rollback and a What If have them without knowing; a state without any is as before, and older apps read it.

**How it went.** Two minutes of play each, eight mixes a game, the same buttons as the clean run, against any number
at all in the same places:

| game | numbers | mixed: goes on, same last picture | sounds unlike / silent | any number: same picture | unlike / silent |
|---|---|---|---|---|---|
| Goof Troop | 10 | 8 of 8 | 29% / 0% | 8 of 8 | 26% / 0% |
| Pocky & Rocky | 18 | 8 of 8 | 66% / 31% | 8 of 8 | 52% / 15% |
| Zelda | 14 | 8 of 8 | 74% / 0% | 8 of 8 | 77% / 20% |
| Fire Emblem 4 | 16 | 8 of 8 | 47% / 31% | 8 of 8 | 35% / 6% |
| FF6 | 5 | 8 of 8 | 0% / 0% | 8 of 8 | 0% / 0% |
| Lufia II | 2 | 8 of 8 | 0% / 0% | 6 of 8 | 23% / 21% |

- Not one mix of 48 stopped a game or changed what it shows. That can't be said of anything we do to memory.
- The silence is music: a tune's number goes to an effect, and the tune is gone until the next. In Pocky and Fire
  Emblem tunes and effects share a port, so nothing tells them apart; another mix, or that one line back to itself.
- Learned numbers aren't better than any number at sounding different. They are better at being *the game's own
  sounds*, and only a random one changed a picture.
- In FF6 the five it learned in the seconds measured never sounded different, and Lufia II had only two.

## #137 Everything drawn as something else

Words and sounds changed places without breaking anything (#133, #136). The third of a game's own things is its
pictures: it sends them from the ROM, or from work RAM where it unpacked them, to video memory in small transfers,
one for each piece of a character, each time the character takes another pose.

**Design.** Add the same distance to where every transfer reads from. Pieces that lay beside each other still do, so
a character comes out whole, as whoever is stored that much further on: in FF6 5792 bytes is the next person in the
same pose. Two numbers, steps of 32 bytes and of 8 KB, for the sprites and two for the layers' tiles, as four more
settings of the picture chip (#88): so rules, strength, recipes, kept moments and the Memory page have them at once.
The maps of which tile goes where are left alone, or a place would fall apart. A person doesn't know the distance, and
trying to find it from what the games send didn't work (what stood out was the step between two pieces of one
character), so the app shows pictures to pick from, as What If does.

**How it went.** Sixty tries a game, twenty seconds each with the same buttons as clean:

| game | goes on | work RAM the same to the byte | looks different | most of the picture, on average |
|---|---|---|---|---|
| Goof Troop | 60 | 60 | 60 | 0.7% |
| Pocky & Rocky | 60 | 60 | 48 | 1.1% |
| FF6 | 60 | 60 | 60 | 24.1% |
| Fire Emblem 4 | 60 | 60 | 59 | 6.2% |
| Zelda | 60 | 60 | 48 | 0.4% |
| Lufia II | 60 | 60 | 60 | 29.8% |

The share is small where only a few sprites are on the screen: those are all different. In Fire Emblem the names of people
and places are pictures too, so *Gandolf* of *Jungby* became *Papillon* of *Grutia*.

What doesn't change: pictures a game sent when the place loaded, until it sends them again.

The window first threw nearly everything away: 9 pictures of 400 tries on Goof Troop, in 32 seconds, and those the worst.
What If counts two small changes in one spot as the same thing, and here every change is where somebody stands. Without
that rule: 18 pictures of 18 to 22 tries, in 2.6 seconds. Work RAM is 128 KB, so sixteen steps of *far* is all the way
round for a game that unpacks its pictures there.

## #138 A processor that gets things wrong

Everything so far changes bytes: in the ROM, in memory, on the way to a chip. This leaves every byte alone and breaks what
runs them.

**Design.** The core asks one hook, null as long as nothing is wrong, how far off this sum is: at `ADC`/`SBC`, `CMP`/`CPX`/
`CPY`, `INC`/`DEC` in memory, and the console's own multiplier and divider. The answer comes from the instruction's address and a number,
*Wrong places*, so it is always the same places and nothing has to be kept but the settings. Those are a third chip beside
the picture's and the sound's, so rules, strength, recipes, kept moments and the Memory page have them. Registers counting up or
down (`INX`, `DEY`) are left alone: those are loops.

**How it went.** Twelve arrangements a kind and share, twenty seconds each, unguarded, over six games (72 runs):

| wrong by one | places | run on | still move | and look different |
|---|---|---|---|---|
| sums | 1% | 71 | 69 | 41 |
| sums | 5% | 68 | 58 | 55 |
| sums | 20% | 68 | 45 | 45 |
| comparisons | 5% | 71 | 67 | 18 |
| comparisons | 20% | 69 | 42 | 31 |
| counting | 5% | 70 | 55 | 26 |
| products | 20% | 72 | 71 | 23 |
| all four | 5% | 70 | 49 | 47 |

Sums are what people see. Products only show in FF6, Fire Emblem and Lufia II: the others hardly use the calculator there.

The pictures said more than the counts: some are lovely (Zelda's room slides out from under Link, Goof Troop's beach at night), and on Goof Troop
a third were static. So there is a window to pick from, as #137 has. Static is told by its contrast: at
most 24% of neighbouring pixels differ a lot in scenes of the six games, 60% and more in static. It is left out: on Goof Troop 183 tries for 18
pictures in 26 seconds, on Zelda 47 in 6.

Left alone for two minutes with the guard, new places every ten seconds, 5% of sums and comparisons wore Goof Troop and FF6 out: the
picture stood still most of the time, with no crash to catch. So the starter has sums only, in 1% of the places: in 16 of 18 runs the picture moves
about as much as without. In all 72 of these runs the guard never gave up.

## #139 The Explorer wears the processor out

**Design.** Two more kinds of tries, from what the windows of #137 and #138 pick: drawn from other pictures, and a worn processor, each as
rules that set the chip once at the start. Measured against the Explorer without them.

**How it went.** Six kept moments, 330 tries each, the same dice:

| | tries | kept |
|---|---|---|
| worn processor | 196 | 25 |
| ROM data | 224 | 17 |
| code | 235 | 18 |
| RAM | 236 | 11 |
| changes | 196 | 11 |
| other pictures | 196 | 4 |

So the worn processor stays, and other pictures don't: they show, but only as another picture of the same play, and *Draw Them as Others…* finds
those in seconds. The best scores are about the same with and without; what is gained is another kind of find. The strips showed something
else: a few finds of every kind ended in static, moving a little, so alive. Those aren't kept any more (`ends_wrecked`). Run again as built, without the
other pictures and with #142's rule: 19 finds in 240 tries for the worn processor, 27 in 276 for code, 14 in 246 for ROM data, 9 in 282 for RAM.
So it's one of the better kinds, not always the best.

## #140 One sum at a time

**Design.** #138 breaks a share of all places. How many of them does it take? Measured first: every place that adds, compares or counts in
three seconds, alone, wrong by one and by eight.

**How it went.**

| | places | sums by one that show | by eight | stand still / stop, of all tries |
|---|---|---|---|---|
| Goof Troop | 86 | 17 of 46 | 20 of 46 | 8 / 0 of 172 |
| Pocky & Rocky | 201 | 38 of 149 | 49 of 149 | 5 / 1 of 402 |
| FF6 | 197 | 69 of 130 | 86 of 130 | 5 / 2 of 394 |
| Fire Emblem 4 | 212 | 85 of 149 | 89 of 149 | 18 / 0 of 424 |
| Zelda | 115 | 34 of 92 | 34 of 92 | 4 / 0 of 230 |
| Lufia II | 56 | 24 of 33 | 25 of 33 | 8 / 1 of 112 |

There are few: 56 to 212 a game, so all of them can be tried in seconds, and 45% of the sums show something when they're one off. Of the mixes that show
(1% of the sums, 20 a game) 77 of 91 look like one of their places alone. Most change a tenth of the picture or less: one thing gone wrong. Of
1,734 tries 4 stopped a game.

So: eight single places in the processor's settings, each an amount and the address after the instruction, which work beside the shares.
*One Sum at a Time…* notes the places the next four seconds run through (`note_cpu_places`) and tries each. Picks go on top of each other. After a
crash the last one is taken out.

`$07:E3E8` in Zelda, 8 too high: Link walks through the wall of his house, into rooms that aren't beside it. `$04:8548` in Pocky & Rocky,
1 too high: umbrella ghosts turn up at the gate.

## #141 How far off

**Design.** One or eight off is what is tried. How far can it be turned? Every place of #140 again, by 4, 16 and 64, both ways.

**How it went.** 867 places in six games, each amount:

| off by | -64 | -16 | -4 | 4 | 16 | 64 |
|---|---|---|---|---|---|---|
| show something | 432 | 433 | 400 | 384 | 411 | 417 |
| stand still | 34 | 34 | 31 | 20 | 26 | 28 |
| stop | 2 | 5 | 3 | 7 | 2 | 5 |

So it hardly matters to the game how far off a sum is, and it does to the eye. The window has a slider for the last one picked, -64 to 64, live. In FF6
`$C0:5D69` slides everybody on the screen sideways and `$C0:5D77` up and down, and at 0 they stand where they should.

## #142 What static is

**Design.** #138 and #139 leave static out by its contrast. *What If…* has some too, so use it there? The pictures it would throw away, looked at first.

**How it went.** Of 12 it picked out, in six games, 9 in Goof Troop and 1 in Pocky & Rocky weren't static at all: they were the beach
and the shrine built from the wrong tiles, some of the best there are. (The other two were black screens, which should go.) What tells them apart
is that tiles come again: in real static at most 13% of the pixels are the same one, two or four tiles to the left, with the wrong tiles 51% and more.
So static is contrast that doesn't repeat. A first line at 30% let three screens of mixed noise into the *Worn CPU* window, so it is at 45%; one that is half
black still gets by now and then. In *What If…* on Goof Troop that leaves 133 pictures of 142, where the old rule left 119; the other games hardly have any. It holds for *Worn CPU*, *One Sum at a Time*, mixing moments and the Explorer too, which had been throwing those away all evening.

## Review of #139 to #141

Nine things, all fixed:

- **Closing the window in the first seconds could end the app**: the frame was noting where it does sums while the window's thread took the
  list away. It waits for the frame now. Another ROM in those seconds left the noting on.
- **A sum picked before the run started could take another one's place in the recipe**, since the recipe's own weren't in memory yet.
- **What the processor is after a crash came from the checkpoint**: a sum taken back a minute ago was wrong again, and a processor picked a moment ago
  was gone. It comes from how it was as the game crashed.
- **After a crash the sums still in couldn't be turned or taken back.** They can.
- **Every crash took a sum out**, a rule's too. Now the rule is blamed first, and the sum when it crashes again.
- **The one taken out wasn't always the one picked last**, when that was a place picked before.
- **The slider turned a place that Undo on the Memory page had taken away**, and one drag was sixty steps there. It's one.

The UI tour does it in the real app: two sums, two crashes in a row, the second one out, the first still to be turned.

## Review of #138

Eight things, all in the code that takes a crash back, all fixed:

- **With corruption off, *Use This One* gave a worn processor and no guard**: it only looks while corruption is on. Picking starts the run.
- **The same "other places" after every crash**: counted from the checkpoint's, not from those that had just crashed. And without a rule to
  blame it went back to the oldest checkpoint, half a minute, and blamed rules that had written nothing. The guard is told now that something
  else is wrong (`set_else_wrong`).
- **Standing still was never taken back**, which is how a worn game mostly fails: with nothing to blame it counted as a calm screen.
- **Giving up left it worn, and unguarded.** All of it is right again then.
- **A state forgot *Wrong places*** while nothing was wrong at that instant.
- **The message was overwritten** in the same frame. It's part of the guard's own now.
- **Sounds stopped changing places for good** in a game that says something new every frame, or whose upload ended on a count.
- **Its crash map** would have locked all nine settings after two crashes.

## Review of #136 and #137

A second pair of eyes found eleven things in the two, all checked in the code and fixed:

- **One sound chosen after Mix Up emptied what F8 keeps, every frame**: the recipe's list and the live one had another order, so they
  never compared equal. There is one order now, also for a list written by hand.
- **Music moved over more than one frame had its first bytes swapped in each**, which could leave a game waiting for ever; and those
  frames took real sounds off the list. A transfer goes on into the next frame now, a number that goes up by one three times is one in a
  frame the game was busy in, and a save state knows where one had got to.
- **Half of the sprites' tiles** (256 to 511) were taken for the layers', and tiles at the start of video memory for the map of a layer
  the mode doesn't have. A transfer that runs from tiles into a map is left alone whole.
- **Undo Last after a jump in time** put an old look on the normal game or into another recipe. There's nothing to undo then.
- **With corruption off**, choosing one sound dropped the recipe's others, and another recipe kept the last one's sounds playing.
- **The map learned what came instead** as pictures the game copies. It learns the game's own source now.
- **Swaps taken off while the chip's answer was still open** left the game without the number it waits for.
- **Games with chips of their own**: banks switched after the look was picked are looked up again, the SPC7110's transfers are left alone,
  and a transfer cut short goes on from where it was.

Measured again after (#136's mixes, two minutes, six arrangements and six of any number, on six games): all 72 play on, and 65 keep moving. The one
that doesn't is Lufia II told *any* number, 5 of 6, as before; the mix the button makes goes 6 of 6 everywhere. Fire Emblem's list went from 16
numbers to 65: the rest had been taken off it by the music. It waits for some of them to end, so with those swapped its scenes run at another pace
and the last picture is another one.

## Review of #131 to #135

A second pair of eyes read the five by itself and found eight things, each checked in the code and fixed:

- **The show took the game back** when a find ended by anything but the pad: Corrupt, a loaded state, Back to
  Normal. It goes on now only after a find that played to its end; anything else makes the game yours until Go On.
- **"Change words" left its count behind.** Picking another op after it kept 100,000 and the whole ROM, which would
  have wrecked the game. The count and range go back unless somebody typed their own.
- **Typed words in a game with no known space** could be shorter than the place, with nothing to fill up with. Only
  words of just that length go in there.
- **A click in the game and back left the show paused.** It asks for play all the time now, as What If does.
- **"Then press Next" did nothing** for somebody who had kept no moment. Next keeps the first one now, once.
- **Undo Last after a mix or a swapped character** could write old memory into another point in time: after a kept
  moment played, and after a rollback by the guard, Paint or Try. There's nothing to undo then.
- **Finds that don't load** made the show race through the list. They're left out, and it stops when none do.
- **A mix's picture** was made with a few bytes more than picking it writes. The same ones now.

## Review of #128 to #130

An independent read of the three found nine things, all fixed:

- **The live picture on the Characters page showed the looks' unseen frames** while anything was being tried. The screen is now put back after every unseen frame, for everybody.
- While the characters were looked for again, the boxes were worked out from the new places with the old list. Both change together now, and nobody can be picked up meanwhile.
- Arrow keys pressed faster than frames, or while paused, only counted once. They add up, and the game plays for a moment.
- *Undo Last* (#130) found its rule by name, wrote into a kept moment playing, and put old numbers back after a loaded state. It knows the rule itself now, and forgets when time jumps.
- A run started by a picked picture, a knob or a surprise could give the moment left behind (#125) the new recipe. The old one is noted first.
- A frame played again by the instant revert lost an arrow key's step; loading a state or rewinding didn't let go of who was held; #130 tried on the ROM with a flickering function
  as it was that frame; and it flipped bits where it should have written the number, so a number that moved meanwhile gave another picture than its caption.

## Review of #125 to #127

Twelve findings by a second pair of eyes, all fixed:

- **Another library opened with a game loaded** got the last one's knobs written over its own at the next find or name, and knobs found without a library were lost. It's read at once
  now, and what was found comes along. Names of functions had the same hole.
- **A timed change was gone for good** after any rollback past its time, also when a RAM rule was to blame. It's due again now, three times at most, and not when the guard blames it.
- **Paused, a knob's slider jumped back**, because the change was still waiting for the next frame. **With corruption off**, putting one back took it out of the recipe and left it in the
  game. **After Back to Normal** it was still in the recipe with no way to take it out from here.
- **Turning a number that has a change of yours** threw away its timer, its trigger and your note.
- **A moment left behind by Reroll or New Recipe** was kept with the next one's seed, or without a recipe.
- **A knob found again as a speed** stayed among the places until the app was restarted.
- **A recipe with two function rules**, one that puts them back and one that doesn't: the second's were lost in *Keep as Recipe*.
- **Knobs files**: one far too long is cut at 2,000, yours that's damaged in part is kept beside before the next save, and your knobs of another version of the game stay in the file.

## Review of #118 to #124

Ten findings, nine of them about what can go wrong with #124's recipes and with files from others. All real, all fixed:

- **A change with a time went in again after every rollback**, so a line that crashes the game would do it 40 times over. The guard says how
  far the run had got, and what's due before that isn't due again.
- **The recipe's own changes and switches** kept their old times and settings: one that had long gone in came 20 s late, one the crash
  guard took out came back. They start as the run had them.
- **Function flicker** became a recipe where the last functions stayed off for good. That rule stays on now and picks others; the notes say so.
- **Paint in a function with a timed line** was cleaned away by the function guard.
- **RAM rules in a moment from the middle of a run** start over, so they hit other places. The button and the notes promised otherwise; they say it now.
- **Two finds of one exploration** opened as files: the second was taken for the first. What's in them is compared now.
- **A small file could claim 4 GB.** At most 128 MB.
- **A run with very many places** was worked out in full before it was refused.
- **A picture that got ready while you renamed a moment** put the old name back.

After it, the 252 finds do it again as before: 250.

## Review of #115 to #117

A second pair of eyes again; five findings, all fixed:

- **A pick clicked while a frame ran** could begin the next look before the change was in: the pictures were then tried without it. It waits for the frame now.
- **Another library chosen during a look** could end the app: the picker asked for a function the new maps don't know.
- **Put Back in Stand In…** with corruption off took the change out of the recipe and left it in the game.
- **Show More** after another recipe or game went on with the old pictures.
- **A look with corruption off** left out the recipe's own changes, which a pick then starts. They are in now.

## Review of the day's code

A second pair of eyes on #110 to #114. Seven real ones, all fixed:

- **The landing watch of #113 did nothing in the app.** The tracer rests while the app tries things (#104), and the watch is fed by the tracer. So
  Surprise Me and Slow Rot went on picking lines that the instant revert takes back. `corrupt-smoke` never rests the tracer, which is why the
  numbers looked right. In the tour: 0 landings seen in 28,000 frames before, 2,672 of 30,299 after, and no slower.
- **Another value for a kept change that follows a trigger** never went in while the trigger was on, and then the old one stayed for good.
- **A rule with *only bytes that do something*** did nothing for up to five minutes when another part of memory had been searched.
- **A rot line found while paused** and taken back before you went on landed anyway.
- **Slow Rot's lines in one recipe** were counted in the next after Surprise Me, and *Take the Last One Back* said it had done something when the line was
  yours by then.
- **Slow Rot stood still** while *What Does It Do?* was looking.
- **A switch and a change at one function's entry**, each following a trigger, disturbed each other.
