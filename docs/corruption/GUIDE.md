# Corrupting games: the guide

Snes9x can corrupt the game you're playing: change bits of its memory, or of the game
itself, while it runs, for glitches you'd never see otherwise. This guide is also in the
app: the **?** button at the top of the Corruption panel, or **Corruption > Guide…**.

**Contents:** Start here · The panel and the Workshop · Getting back to normal · Keeping a good
one · The words · The F7 key and the buttons · Recipes and rules · When the game crashes · Sharing with a friend · The memory viewer · Finding where a number is kept · Rules that wait for the game: triggers ·
Corrupting the ROM · Survivors and pins · Editing memory like a picture · Tips · When nothing
seems to happen

## Start here

1. Open a game (**File > Open**). Show the panel: **Corruption > Show Panel**.
2. In the **Recipe** list, pick a starter, say **Starter: Gentle WRAM noise**. Starters come
   with the app.
3. Press **Corrupt** (**F7**) and play. Things start going slightly wrong.
4. **Re-roll** (next to **Seed**) for different dice: the same recipe, different glitches.
5. **Back to Normal** puts everything back as it was when you pressed Corrupt.
   **Normal, Stay Here** (under it) stops and cleans the ROM but keeps you where you are.
   **Reset to Normal and Continue Corrupting** (under those) cleans up the same way, and the rules go on from there.

That's all you need. The rest of this guide is for when you want more.

## The panel and the Workshop

The **panel** (**Corruption > Show Panel**) holds what you use while you play. Under the
game's name, **Pause** stops the game where it is and **Play** goes on: the same pause as
**Emulation > Pause** and **Run**, with its key in brackets (*Pause (P)*; set it under
Settings > Shortcuts, Pause/Continue). Then a **state bar** says what is going on (*Pick a recipe to start*, *Corrupting · 0:13
· 6 changes*, *Stopped · its changes stay until Back to Normal*). Then the recipe list,
**Save** (enabled when there is something to save) and the **⌄** menu beside it (**New Recipe**,
**Save As…**, **Share…**, **Import…**), a message line with short news that
fades after a few seconds (hover it for the full story), **Corrupt (F7)** / **Stop (F7)** and **Back to Normal**, **Chaos** and **Seed**
with **Re-roll**, the **Buttons** of the recipe, and the **Rules** (on or off, strength, and a bin at the end of each to remove it;
**+ Rule** beside the heading adds one, and the arrow next to it opens the Recipe page).
Below them, one line about the crash guard (with **It Crashed** and **It Soft Locked** buttons) and one about the
ROM; each opens its Workshop page. Double-click a rule to edit it. Until a recipe is loaded, a *Start here* card shows
what to do first, and **Surprise Me** under it picks one of the starters by chance and starts it at once.
Later it's in the **⌄** menu beside Save, and never picks the same one twice in a row. **Back to Normal** undoes it.

**Strength maps: buttons that move a rule's strength.** Each rule's **Map** button (beside its
strength) opens its **Strength Map**: a list of inputs that set, raise or lower that rule's
strength while you corrupt. **+ Input** adds one; click its **Input** to pick what it is:
**Map to a Key or Button…** listens for the next key (or a joystick's button) as Settings >
Shortcuts does (Esc leaves it as it was), and **Map to the Game Pad…** picks a button of the
game's own pad, on P1 to P5 or any pad, whatever key or controller is mapped to it. Then what
it does:

- **Set while held**: the strength is the value while it is down; let go and it's back.
- **Set**, **Add**, **Subtract**: once each press.
- **Add while held**, **Subtract while held**: every frame it is down (60 a second: 0.5 adds
  30 a second).

Tick **Not held** on an entry and its input counts while it is *up* instead: **Add while
held** with jump ticked *Not held* adds whenever you aren't holding jump, and a one-press
change (Set, Add, Subtract) happens when you let go. So *jump, Add while held* plus *jump, Not
held, Subtract while held* grows the corruption while you hold jump and shrinks it the rest of
the time. A key counts as up while the game window doesn't have the keys. Ticked, the
Change choices say it in those words: *Add every frame not held*, *Set on release*.

**Base strength on reset**, at the top of the window, is where the rule's strength starts each
time you start corrupting (or re-roll), so what the map did last run doesn't carry over.
Stopping leaves the strength where it got to. A new map has it ticked, at the rule's strength
then; untick it and each run starts where the last one left off.

**Revert** and **Revert while held** go the other way: they put the rule's own changes back,
newest first, so holding one walks the game back towards normal (hold Right to corrupt, Left
to undo). The value is how many go back a frame while held, or a press; beside the choice,
**by firing** puts back everything one firing changed at once (a shifted area comes back
whole), **by byte** one byte at a time. The rule doesn't corrupt while it reverts, and its
strength stays (map Subtract to the same input for both). Held long enough, a revert gets all
the way back: the rule remembers every byte it changed and what was there before, however
long it ran. Two limits: a byte the game or another rule has changed since is left as it is,
so a revert can stop short of normal; and only changes made since the map got its Revert
entry are remembered. Revert is for the rom, picture, vram, cgram and oam; on the RAMs it's
greyed, because an old value put back into the game's live memory can crash it.

The value is 0 to 100, with a decimal for the per-frame changes; the rule's strength is
always a whole percent, and its slider in the panel moves as it changes. A rule with a map has
a small game pad icon in the Rules list; hover its name to see which inputs. Maps are saved
with the recipe. A game pad input replays with a kept moment; a key doesn't (the moment holds
the game's pads, not your keyboard). Moving the slider by hand always wins: the map goes on
from there.

Everything else is in the **Workshop**: press the **Workshop** button at the top of the
panel, or choose **Corruption > Open Workshop**. It is one window with a list of pages on the
left. The Workshop opens on the page it was on last, at the size it had. The links in the panel
(the arrow beside **+ Rule**, the crash guard line, the ROM line) open their own page.

**There is always a recipe.** A game starts with an empty one called **Untitled**, like a new
document. Everything you make lands in the recipe you have: rules, functions you turn off or
guard, changes, paint, pins. The top of the Workshop's page list names it and says whether
it's saved (*Empty · not saved*, *Not saved*, *Changed since saved*, *Saved*), and so does the
window's title. **Save** gives an Untitled recipe its name. Each page says which of its
parts are saved in the recipe and which belong to the game: function names and what the app
learns about the code are the game's, for every recipe; the Safety switches are the app's.

The list of pages is also a summary: beside each name, a few words say what's going on
there, whichever page you're on: *3 rules*, *2 off* (functions), *40 painted*, *14 changed*
(ROM bytes), *1 crash* or *guard off* (in the warning colour), *2 here* (other people in the
library) or *remote on*. No words means nothing to report.

- **Recipe**: name and notes, New Recipe, Save, Save As…, Share…, Import…, the rules in full, and
  what else the recipe keeps (switches, changes, protected functions, pins, paint).
- **Functions**: turn the game's functions off, name them, change how they work. The busiest come first each time you open the page.
- **Memory**: the memory viewer, with paint.
- **ROM**: what changed, what the app has learned, Export ROM…, Export Patch…, Restore Clean ROM, Survivors
  and pins (the survivors update by themselves).
- **Safety**: the crash guard's switches and policy, and the game save backups.
- **Sharing**: the library folder, who is here, and remote control (the address and key
  show once you tick *Allow remote control from a browser*).
- **Find**: where the game keeps a number or a flag. **Triggers**: names for what its memory says,
  for rules and strengths to follow. **Script**: count and combine those, with triggers of its own.

## Starting without a reset

Most recipes start right where you are. One that changes the ROM *as it starts* (painted ROM bytes, kept lines, or a
ROM rule set to *Once, when the run starts*) resets the game, so that it boots from the changed ROM. For such a recipe
the panel has a tick box, **Start by resetting the game**. Untick it, and **Corrupt** and **Re-roll** play on from where you are.
**Back to Normal** then goes back to where you pressed Corrupt.

What a game reads only while it boots, or as a level loads, shows no change until it reads it again. The choice is saved
with the recipe. A recipe with a saved moment starts from that moment when you pick it, without a reset either way.

## Getting back to normal

There are four ways to undo something. Only one of them undoes everything.

| Button | What it does |
|---|---|
| **Stop** (Corrupt, while it runs) | Stops corrupting. What it already changed **stays**: the game keeps running, glitched. |
| **Back to Normal** | Stops, puts the game's ROM back to clean, and takes the game back to the moment you pressed Corrupt. Everything it did is gone (and so is your play since then). |
| **Normal, Stay Here** | Stops and puts the ROM back to clean, but the game plays on from where you are: your progress stays. What the rules did to RAM (a health value, a position) stays too, until the game writes over it. The panel says *ROM clean, playing on from here*. Also on the remote page. |
| **Reset to Normal and Continue Corrupting** | Cleans up as *Normal, Stay Here* does, but the corruption keeps running: the rules start again from a clean ROM, picture and sound. The game isn't reset, the clock and the strengths go on. Painted ROM bytes, kept lines and switched-off functions go back too, until the next **Corrupt**. |
| The round arrows in a rule's row | The same for one rule: what it changed goes back, and it goes on from there. The other rules' changes stay. Not for rules on RAM, where putting an old value back can crash the game. |
| **Restore Clean ROM** | Puts only the ROM back. What corruption did to RAM stays. |
| **Restore This Save…** (Game Save Backups) | Has nothing to do with corruption: it restores your **in-game save** (the cartridge's battery save) from a copy and restarts the game. |

## Keeping a good one

| You want to keep… | Do this |
|---|---|
| Something wonderful that just happened | **Keep This Moment (F8)**: the last 10-20 s, to play back exactly. See *Kept moments*. |
| A glitch you just saw | **Save**, right away, while it's still on. The recipe is saved with this run's dice (the seed) and the moment the run started, so loading it plays the same run again, as long as you press the same buttons. While the run starts from a new moment, the panel says so: *Save keeps it, so the run can be replayed.* |
| The recipe, to play again | **Save**. With *Remember where each run starts*, it comes back to the same spot with the same dice. |
| One exact ROM change you liked | Workshop, **ROM** page: **Survivors and pins**, **Pin Selected**, then **Save**. See *Survivors and pins*. |
| Bytes you set by hand | They're kept in the recipe already (*paint*); **Save**. |
| The corrupted game, to play anywhere | **Export ROM…**: a .sfc file of the ROM as it is right now (pins, paint and whatever the rules changed), for other emulators or a flash cart. |
| ...for a friend with the same game | **Export Patch…**: a .bps file of only what is changed in the ROM, so no game is sent. They give it the name of their ROM, put it beside it and open the ROM in Snes9x or another emulator that reads patches. |

## Kept moments

When something wonderful happens, press **Keep This Moment (F8)**, in the panel or on the
keyboard. It keeps the last 10-20 seconds: the game from a little before, and every button
you pressed and every byte corruption wrote since. Playing it back shows exactly what you
saw, on your machine or a friend's. It works with or without corruption on.

Went back to normal, loaded a save or rewound, and only then saw that it was worth keeping? **Keep What You Left** shows in the
panel for three minutes of play, and keeps the seconds from before you went back.

The game pauses for about half a second while the moment is checked: it plays once, unseen,
and is compared with the game now. The message line then says *Kept the last 14.2 s: it plays
back exactly*. If it ever says *it doesn't play back the same*, the moment is kept anyway; tell
whoever works on the app.

When the crash guard rolls back, a moment keeps what came before the point it went back to.
Playing the moment shows the game going on from there, without the crash. A moment can be
shorter than 10 s when you go back to normal, rewind or load a save: the game jumps
elsewhere, and a moment can't reach back past that. The message says where it starts.

The Workshop's **Moments** page lists this game's kept moments, yours and everyone's in the
library. Newest are first. Each has a small picture of how it ended, and the picked one shows
six across its run. They're made in the background, about a second each.

- **Play** turns corruption off and plays one from its start. The panel counts *Playing a
  kept moment · 6.1 of 14.2 s*.
- Press any button on the pad to take over right there.
- When it ends, the game is yours from the golden moment on, corrupted ROM and all. Back to
  Normal cleans up as usual, and Corrupt starts a new run.
- **Stop Playing** in the panel stops a playback where it is.
- **Keep as Recipe** makes a recipe that does it again, while you play: it starts where the moment
  starts, and changes the same places in the ROM at the same times. They're listed on the Recipe
  page (*goes in after 3.2 s*), where you can take some out. A rule that rolls dice over the ROM is
  in it too, but turned off: it would hit other places now that the app knows more of the game.
- The pencil renames the picked moment; the bin at the end of each line deletes that one (it asks).
- The folder button shows the files: send one to share it. Its file is about 100 KB.

### On the beat

A rule can wait for the game's own music. Under **When**, pick **On a note**: the rule fires as the
sound chip starts a note, so the corruption moves with what you hear.

- **Every note** fires on each one; *Every 4 notes* on each fourth.
- **Any voice** listens to all eight. One voice is often one part of the tune, like the bass.
- **Any instrument** can be one number instead, such as the drum. The Workshop's **Sound** page shows
  which instrument each voice is playing now.

Sound effects are notes too: a jump or a hit fires the rule unless you pick a voice or an instrument
they don't use. The recipe *Picture: dance* in **New** is a start. On a rule with random code or
data, every eighth note is plenty.

### Send it to someone

**Save as GIF** on the Moments page makes a moving picture of the kept moment, for people with
neither the game nor this app. *The Moment* is just that; *Beside It Without the Changes* puts the
same seconds and buttons without the corruption to its left. No sound. A long moment where the
whole screen moves comes out smaller, so that it stays under 10 MB. 

**The moment itself is inside the GIF**, unseen. A friend who has the app and the same game drops the GIF on the Moments page, or presses
**Open One Sent to You…**: it's in their list then, plays back exactly, and they can take over the pad. The name you use in the library goes
along. Some chat apps make a new file of every picture, and then the moment is gone: send it as a file there.

### What did that?

Something wonderful happened, and a hundred bytes had changed by then. Which one was it? Keep
the moment, select it in the Workshop's **Moments** page and press **What Did That?** The moment is
played again in the background with half of its changes, then half of those, for as long as its
end still looks the same. After some seconds it says, for example:

> **One change did it, of 30.** $80:835C: DEC $51,X became INC $51,X (8.0 s in)

**Play Just That** plays the moment with only that. **Keep as Recipe** under it saves a recipe of it,
when it's in the ROM, with each change going in at the second it first came. When
many small changes add up, as in graphics that rot, there is no one to blame, and it says that.
It judges by the picture at the end, so it can't tell you what changed a sound, and what was
already corrupted in the game's memory when the moment begins isn't questioned.

### Mix a moment into another

Keep a moment in one room (F8), go to another, and on the **Moments** page pick the first and press **Mix Into Now…** The app sets pieces of the game's
memory to what they held then, unseen, and shows a picture of each thing that comes of it: walls from the other room, somebody who isn't here, another map
under the same people. **Do It Once** puts that piece in, **Undo Last** takes it out again. It seldom breaks the game, because every value is one the game
really had. Two moments of the same room have little to give each other.

## Exploring a moment

Found a moment you like? On the Moments page, pick it and press **Explore**, then choose how
long: 10 minutes, an hour, or overnight. The explorer plays that moment again and again in
the background, unseen and much faster than real time (about 4,000 tries an hour). Each try
uses a different corruption, and your own button presses, so the only difference is the
corruption. You can keep playing meanwhile; it runs at low priority.

**Which moments to explore.** The explorer plays your button presses back, so pick a moment
where they matter: 20 seconds or more of real play in an action scene (walking, fighting,
jumping, an enemy coming at you). A menu, a dialogue, a cut-scene or a paused game work
too, but there nothing you do changes anything, so it finds only what breaks the picture.
To explore many moments at once overnight: `tools/explore_moments.sh <library> <rom>
[minutes each]` (three at a time).

First it plays the moment about 40 times **without** corruption, most with one button press
moved a few frames, dropped or added. That's **normal play**: a game is chaotic, and a press a
frame later can send it down quite another path. Whatever normal play does on its own isn't a
find. This takes about half a minute; the running line says so. It keeps checking along the
way: one try in 20 is normal play again, first judged like a corruption, then added to what
normal play reaches. The running line and the summary say how many of those would have been
kept (*1 of 180 runs without corruption would have been kept*): about how often a find in
this scene is just normal play. When normal play turns out to reach further, finds that no
longer go beyond it leave the list.

Then each try is scored against the moment played without corruption:
- **Visible**: does the picture change? Past a tenth of the screen, more doesn't count.
- **Looks like a game**: about as many edges and colours as the scene. Tile garbage, a black
  screen or a solid colour score low.
- **Moving**: still moving at the end, as much as the scene does. A frozen picture scores 0,
  and so does a crash.
- **New code**: a bonus when it ran parts of the game's code that never ran before.

Two kinds of try learn as it goes. A **change** alters one to three things in the game's own code
or data, as **What If…** does. A **grow** takes one of the best finds so far and adds one more
change, or takes one away. So the longer it runs, the further the finds go.

A try is kept when it goes **beyond normal play**, in one of two ways:
- **Looks different**: it scores more than any normal-play run did (and at least 0.3).
- **Acts different**: something visibly changed, and the game's code ran in a way normal play
  never does: functions normal play never calls, functions it always calls going quiet, or
  more code never run before than normal play ran.

Of finds that look the same, only the best one stays.

Candidates are ranked by their **find** number: the score over normal play's best, plus 1
for each way it acts different. 1 or more is kept. A quiet scene may give just a few.

The Workshop's **Explored** page shows what it found, best first, with six pictures across
each one's run and why it was kept (*Acts different: 3 functions normal play never calls*).
The summary says how far normal play went:
- **Play** plays a candidate's run exactly as the explorer saw it. Press any button to take
  over.
- **Keep as Recipe** saves its recipe in the recipe list. It starts from the moment's start,
  so Corrupt plays it live from the same place, and it changes the same places at the same times.
- **More Like This** explores from that candidate on: every try is that one with something more
  changed. Pick what you like, again and again, and you steer where it goes. Three minutes give
  a page of them. They show up as an exploration of their own, *More like grow 407*.
- The arrow button opens the **gallery**: one page with every candidate's pictures and recipe,
  to look through or send.
- **Stop Exploring** stops early and keeps what it found so far.
- **Is it a find?** After playing a candidate, press **Good Find** or **Not a Find**. A good
  find breaks the game or makes it act wrong in an interesting way; just another path
  through normal play (the character somewhere else, other enemies), garbage or something
  dull is not a find. Press it again to take your rating back. The **Rated** column shows
  yours; hover it to see everyone's. Ratings stay with the exploration, one file per person,
  so a friend sharing the library adds theirs. They're the ground truth for how well the
  explorer judges: `explore-ratings <library folder>` (built with the tests) says which of its
  measures pick what people liked.

Under the candidates, **What it did** shows three charts (the gallery has them too). Hover
over a bar or a dot for its numbers.
- **What each kind did**: for each kind of change (code, kill, swap...), how often it stopped
  the game, ran without showing anything, or visibly changed something. It tells you what
  works on this game.
- **How the scores spread**: the scores of the tries that visibly changed something, with
  normal play's best as the line. Tries that act different can be kept from below it.
- **When the good finds turned up**: each find by its find number, by when it was tried, and
  the best so far. Dots that keep rising to the right mean a longer exploration would likely find more; a
  flat line means this moment is played out.

Explorations live in the library (`explored/` in the game's folder), so a friend sharing it
sees yours.

**The show.** You needn't go through the list yourself. **Watch the Show…** on the Explored page
plays the finds in the game one after another, the best first and never one kind twice in a row
when there's another. Say **Good Find** (G) or **Not a Find** (N) as you watch: the first stays
on, the second goes to the next at once and never comes back to you. When three or fewer are
left, the explorer looks for more in one of your kept moments, for as long as the window is
open. Nothing kept yet? Play for ten seconds and open it: those seconds are the first moment.
Press a button on the pad and the game is yours, with what that find had done to it; **Go On**
carries on.

## The words

| Word | Means |
|---|---|
| **Recipe** | A saved set of rules: what to corrupt, how and when. Each game has its own. **Starters** are recipes that come with the app. |
| **Rule** | One line of a recipe: "every 2 seconds, put a random value in 1 byte of work RAM". |
| **Run** | Corruption switched on, from the moment you press Corrupt until you stop. |
| **Seed** | The dice. The same recipe with the same seed, from the same start, does exactly the same thing. **Re-roll** picks a new seed; click the number next to it and type to set one. Within a run every firing already rolls differently; it's the next run that repeats it all. Tick **Always new** and no two runs go the same way. It's saved with the recipe. |
| **Strength** | How hard a rule hits: fewer bytes each time, smaller changes, and below one byte, less often. Each rule has one; **Strength, all rules** turns them all up or down together. They multiply: a rule at 50% with all rules at 50% hits at 25%. Hover a rule's slider to see what that means for it ("changes 2 of its 8 bytes each time it fires"). |
| **Memory** | Which part of the console a rule changes (see below). |
| **Start moment** | A save state taken when a run starts. **Back to Normal** goes back to it, and **Save** stores it with the recipe (with *Remember where each run starts* on), so loading the recipe replays from the same spot. |
| **Crash guard** | Notices when the game crashes, goes back a few seconds and changes what caused it. |
| **Code map** | What the app has learned about the ROM while you played: which bytes are code, which are data, which are graphics. |
| **Survivor** | A ROM change the game kept using for a long time without crashing. |
| **Pin** | A ROM change kept in a recipe on purpose. |
| **Paint** | Bytes you set by hand in the Workshop's Memory page. |

**The memories:**

| Memory | What's in it | Corrupting it… |
|---|---|---|
| **wram** (work RAM) | Everything the game is keeping track of: positions, health, timers, enemies | The usual place. Effects come and go as the game rewrites things. |
| **vram** (graphics) | Tiles, backgrounds, tile maps | Garbled graphics, often until the next screen. |
| **cgram** (palette) | The 256 colours on screen | Colour changes; many games repaint them every frame (see Tips). |
| **oam** (sprites) | Where each sprite is and which tile it shows | Sprites jump and swap; often repainted every frame too. |
| **aram** (sound) | The sound chip's program, music and samples | Strange music, or silence. |
| **sram** (save) | The battery save | Changes your save file (it's backed up automatically). |
| **rom** (the game) | The game itself: its code, data and graphics | The classic corruption. See *Corrupting the ROM*. |

## The F7 key and the buttons

There are two corruption keys. **Corrupt / Stop (F7)** starts and stops a run, and **Keep This
Moment (F8)** keeps the last 10-20 s (see *Kept moments*). Change them under **Options >
Shortcuts…** (the lines starting *Corruption:*). Everything else (Back to Normal, Re-roll,
More / Less Chaos, Mark Crash, Save Recipe) is a button.

A recipe can also have **buttons**: its slots 1-9. The panel's **Buttons** section shows one
button for each slot in use, named after what it does (*gravity off*, *jump +3*, a rule's
name; if a slot holds several things, *Burst + 2 more*). It only shows when the recipe has
some. What a press does:

- A rule whose *When* is *When I press a button* fires once on each press.
- A kept switch or change (see *Turning the game's functions off*) is a toggle. It stays lit
  while it is on.

The remote page shows the same named buttons. To put something on a button, pick **Button 1**
to **Button 9** in the Functions page or in **Change It…**, or in the rule editor's *When*.
(Recipe files still call them `hotkey`.)

## Recipes and rules

**The Recipe list** has your recipes for this game first, then the starters. Choosing one
loads it. **New Recipe** starts an empty, Untitled one. If the recipe you have has unsaved changes, it asks first: **Save**, **Don't Save**, or **Cancel** (nothing happens). An Untitled recipe with nothing in it isn't asked about. **Save** keeps it in your library (an Untitled recipe or a starter
asks for a name first: a starter becomes your own copy; another recipe's name asks before replacing it). The **⌄** beside Save has New Recipe, Save As,
Share and Import (so do the Workshop's **Recipe** page and the **Corruption** menu), and the library folder is on the
**Sharing** page.

**Remember where each run starts**: saving a recipe also saves its start moment, and
loading it goes back there, so the same seed plays out the same way. Untick it to load and
save recipes without touching where the game is.

**Rules** are listed in the panel: tick **On** to switch one off for a while, drag
**Strength** to tone it down (hover the slider: it says what the rule does at that
setting, times **Strength, all rules**), double-click to edit. The Workshop's **Recipe** page lists them
in full, and shows how often the crash guard blamed each under **Crashes**. **Add Rule…**
is there too (in the panel it's **+ Rule**); the small pencil and copy buttons beside it edit and duplicate the selected
rule. Every rule has a bin at the end of its line, in the panel too, that removes it (it
asks first), and so has every line under **Also in This Recipe**. Edits apply on the next frame, to
that rule only.

**The rule editor**, top to bottom:

- **Where**: the easy way is not to type it: draw the place on the Memory page and add the
  rule there (see *Areas* below). Here it is the **Memory**, then an **Area** drawn or named
  in the Memory page (this recipe's, or one kept for the game; only those in that memory are
  listed, so pick the memory first), or a range **From**/**to**
  (offsets like `0x1A00`, or as RAM maps write them: paste `$7E160E-$7E1619` into either field and both are
  filled in). A rule on an area is wherever the area is: move the area and the
  rule follows. Choosing a memory fills in all of it, first byte to last; an address past
  its end becomes its last byte when you leave the field. **Shape: a rectangle** comes from
  drawing one in the Memory page's pixel view.
- **What**: what happens to each picked byte, in three groups. **Bytes**: *Random value*,
  *Add / subtract* (−2..2 is a gentle nudge), *Flip bits*, *Swap bytes*, *Copy a block*,
  *Freeze* (stuck timers, infinite health), *Shuffle a window*. **Areas, like a picture**:
  *Shift*, *Flip*, *Levels*, *Filter*, *Stamp*, *Fill* (see *Editing memory like a picture*;
  best on graphics), and *Time echo* (see below). **Code: the ROM only**: *Swap opcodes*, *Flip branches*, *NOP out*,
  *Swap pointers in jump tables*, *Turn functions off* (see *Corrupting the ROM*). The code
  ones are listed only when **Where** is rom; switch away from the ROM with one picked and it
  becomes *Random value*, with a line saying why. A memory the game doesn't have (save RAM
  on a cartridge without a battery) isn't listed under **Memory** either. Hover an entry in the list to see what it
  does and which memory it works on.
- **Aim**: pick bytes by what they are. For the ROM, see *Corrupting the ROM*. For work RAM,
  by what the game does with them; see *Picking bytes by what the game does with them* below.
- **When**: every N frames (60 is about a second), a chance per frame, on a note of the music, once at a frame,
  when I press a button, or once when the run starts (for the ROM: the classic way, see below).
  **Only between frames** limits it to part of the run.
- **How Much**: **Bytes each time**, **Which bytes** (different ones each time, or the same
  ones every time), **Strength**, **Enabled**, and **Avoid dangerous bytes** (skip the
  bytes the crash guard has learned crash this game).

The line at the bottom says the rule in words; OK stays off until it's valid, and the
red line says why.

### Time echo: back to a moment ago

*Time echo* sets its area back to what it held a moment ago; **How long ago** says how long, from
one frame to 10 seconds. **When** makes the difference:
- **Every frame:** the area is always that late. The **Sprites late** starter shows every
  sprite half a second behind, while the game itself plays on as if nothing happened.
- **Now and then** (every 2 seconds, or on a button): the area jumps back, and the game goes on
  from there.

It works on work RAM, save RAM, video RAM, sprites, colours and sound RAM. Not on the ROM or the
picture and sound settings, which only corruption changes: use *Revert* or *Back on after* there.
Nothing happens until the run is as old as the echo is long. In work RAM, keep the area small: a
whole memory from another moment is more than most games survive.

### Follow a value

*Follow a value of the game* ties a place to a number the game keeps, frame by frame. Your
position leans the picture, your height bends the music, or another character walks when you do.

1. Find the number (Workshop, **Find**) and press **Follow It…**, or type its address in a rule.
   For your own position one press finds it: **Moves Left and Right**.
2. Under **Where**, pick what should follow: a **picture** or **sound** setting, or any place in
   the game's own memory but the ROM.
3. Under **What**, pick *Follow a value of the game*, then the number under **Follow**, and how:
   - **Scaled:** at the number's lowest you get one value, at its highest the other. Put the
     larger one first and it goes the other way. It learns the lowest and highest as you play.
   - **The same value:** a copy of the number. Two characters at one height.
   - **Only its movement:** the place moves as the number moves, from where it is. **Times** 2
     is twice as far, -1 is backwards.

Picking it sets the rule to every frame and the same bytes every time, which is what following
needs. A character's place is often two bytes, or a byte for the pixel with a finer one before it.

### Characters: who is on the screen

The Workshop's **Characters** page finds everybody on the screen. Press **Who Is Here?** and it
moves the game's numbers a little, one after the other, unseen, and sees whose sprites come
along. A few seconds later there is a list with their pictures, and which one is you.

**Pick somebody up.** The picture is the game as it runs, with a box around everyone found. Drag one of them somewhere else: into the sea, onto a roof, through a
wall. Let go in a movement and they fly on. The arrow keys move the one picked. It works on you too, and what you did is in a moment you keep (F8).

Or pick one and press what it should do:

- **Steps With You** goes where you go, step for step, from where it stands.
- **Mirrors You** does the same with left and right swapped.
- **Sticks to You** stands where you stand.
- **Holds Still** never leaves the spot. **Trembles** can't stand still. Both work on you too.

**What Could It Do?…** The app changes one line of the game's code or one byte of its data at a time, unseen, and shows only what happens to the one you picked:
walking on water, coming apart, all pink, gone. **Make It Happen** puts the change in the game and your recipe. Characters often share code, so the others
may do it too.

**Draw Them as Others…** A game sends the pictures of its characters to the screen as they move.
Here they come from further on: the next pose, the next character, a bush, or bytes that never
were a picture. You get pictures of what that looks like in the game right now; *Draw It Like
This* puts one in, and the recipe keeps it. The game goes on as ever, only drawn as something
else. The four numbers behind it are on the Memory page under picture, *What things are drawn
from*, and any rule can move them; the starter *Picture: somebody else* does.

**What Else Could It Be?…** Beside a character's position a game keeps who it is, what it does and how it's drawn. The app tries other numbers there, unseen, and
shows a picture of each thing that came of it: a soldier as a chocobo, a man in pieces, somebody else altogether. **Do It Once** writes the number and lets the
game go on from there. **Keep It So** adds a rule that holds it. **Undo Last** takes it back.

Each press adds ordinary rules to the recipe (one for across, one for down), so you can change,
switch off or share them like any other.

- **Look where you can walk.** That is how it knows which one is you.
- **A place belongs to whoever the game puts there.** In the next room it may be somebody else:
  that is half the fun, or look again.
- Portraits, menus and things drawn as background aren't characters. In a game that scrolls, you
  may be missing yourself, because moving you moves the picture instead.

### Picking bytes by what the game does with them

For work RAM, **Aim** in the rule editor has five boxes. Tick some and the rule picks only bytes
of those kinds; tick none and it's any byte, as before.
- **Still:** the game hasn't changed it in the last 5 to 10 seconds.
- **Flag:** it switches between two values.
- **Counter:** it changes by the same step nearly every time, like a timer.
- **Smooth:** it moves in small steps, like a position or a speed.
- **Jumpy:** it changes in any other way.

The number after each is how many there are in the rule's place right now. The app learns this by
watching the game play for 5 seconds, and the rule looks again every 5 seconds, since the next
room uses other bytes. So the same recipe and seed can pick other bytes when what you played just
before was different.

**It does more, and crashes more.** Most of work RAM stands still at any moment, so a rule on any
byte mostly hits bytes the game isn't using. In tests on four games, *Smooth*, *Flag* and *Jumpy*
changed the picture in about twice as many frames as any byte, and the crash guard had to go back
8 to 10 times as often. *Counter* changed the picture the most and seldom crashed a game, but
could leave it stuck.

**Only bytes that do something**, under those boxes, goes by what happened instead: the rule picks only bytes that did something
when they were changed and let the game go on. The app finds them first, while you play, so the rule does nothing for the first
seconds. In tests on five games, with one byte changed four times a second, the game was clearly different in 39 runs
of 60. With the smooth and jumpy ones it was 17, and with any byte none. The answers are for the place you're in. While the rule is
on the app asks again every five minutes; if you've moved on, press **What Does It Do?** on the Memory page.

## When the game crashes

With **Catch crashes and go back a few seconds** ticked, the app keeps a save point every
second. When the game stops, freezes, goes black, stops drawing new frames for 5 seconds
or reboots itself, it goes back to before the corruption that caused it, changes what
caused it, and plays on. You lose a second or two. A still screen nobody is touching (a
menu, a text box) is never a crash: frozen and black screens only count while you press
buttons. Black means that nothing at all is drawn; a dark scene with something in it isn't.
A still picture gets one more chance: the app quietly tries every button for you, a couple of
seconds ahead, and leaves the game alone if one of them makes something happen.

The *stops drawing new frames* check watches the console's frame clock (its frame
interrupt), so it waits until the game has used that clock. Some games never do: Star Wing
and other SuperFX games pace themselves another way, and the check stays quiet for them
instead of calling every corrupted run a crash. The other checks still watch those games,
and **It Crashed** works as always.

**Then** decides what happens to the rule that caused it: re-roll its dice (the default),
skip its last changes, halve its strength, turn it off, or re-roll twice then halve then
turn off. **As the recipe says** shows what the loaded recipe asks for (it's set in the
recipe file, `crash_policy`); picking another overrides it for now. Changed ROM bytes the game ran into are put back either way.

If the same crash keeps coming back, each time it goes 5 seconds further back. After five
crashes in a row that fixed nothing, it gives up: corruption goes off and the ROM goes
back to clean.

The crash guard's switches and **Then** live on the Workshop's **Safety** page. The panel
keeps one line about it, with the **It Crashed** and **It Soft Locked** buttons under it.

**It Crashed: Go Back** (also on the Safety page) is for a crash it missed: it goes back
about two seconds and blames what changed.

**It Soft Locked** is beside it, in both places, for a game that hasn't crashed but stopped
answering: the picture still moves or the music plays, and no button does anything. It does
what *It Crashed* does. The message says "Soft lock" so you can tell the two apart afterwards.

It also learns, per game, which bytes crash it (**the crash map**): rules with *Avoid
dangerous bytes* skip those, and the Memory page shows them in red. What it learned is
kept in your library, and adds up with your friend's.

## Sharing with a friend

**Share…** (Workshop, **Recipe** page, or **Corruption > Share Recipe…**) writes one
`.s9xrecipe` file: the recipe, its pins, its start moment and the triggers it uses. Send it any way you like. Your
friend opens the same game and chooses **Import…** (or **Corruption > Import a Shared
Recipe…**); it lands in their recipes and loads. (The recipe's own areas travel with
it, names and all; areas kept for the game travel as plain places.) If their copy of the game is a different version, the recipe still loads but may
hit different things, the start moment is skipped (it starts where they are), and pins
made for the other version are left out.

**Triggers come along.** The ones a shared recipe uses are added to your game, and the message
after the import names them. Yours are never changed: if you already have an *Airborne* that means
something else, theirs comes in as *Airborne 2* and their recipe uses that one. You can see and
delete them on the **Triggers** page. A trigger from another version of the game may read the wrong
place, so look there if nothing happens.

You can also share a whole library folder, for example as a git repository: each game has
a folder with its recipes, named areas, code map and crash map, and the maps of everyone
who plays add up. **Choose…** on the Workshop's **Sharing** page picks the folder. **Open
This Game's Folder** shows it, and **Look for New Recipes** picks up files your friend's sync
just brought in. **Who's Here** lists everyone who has learned files for this game and when
they last changed something (you are marked *(you)*); it warns if your sync tool left
conflict copies.

## The memory viewer

The Workshop's **Memory** page shows what's inside the game while it runs.

- **Memory** picks which one. **Show as**: **Pixels** (one dot per byte, so a whole memory
  fits on screen; brighter is a bigger value, from black for 0 to white for 255; it opens this way), **Hex** (the numbers) or
  **Tiles** (the bytes drawn as the game's graphics, in its own colours). It opens the way
  you last left it.
- **Colour by** paints on top of the bytes, half see-through at most, so their values still
  show. The line under the view explains the colours;
  only the ones that mean something for the memory are offered.
  - **Activity**: what the game changes, brighter the more often.
  - **Hits**: what the recipe wrote (**Clear Hits** starts over).
  - **Danger** and **Crashes**: where corruption crashed the game.
  - **Reads** and **Writes** (wram): how often the game itself uses each byte. A byte it reads
    all the time but rarely writes is where corruption sticks.
  - **Effect** (wram): what happened when each byte was changed. See *What does each byte do?* below.
  - **Code**, **Data**, **DMA** (graphics copied to the screen) and **Changes** (rom): see
    *Corrupting the ROM* below.
- **What's where** lists the parts of the memory (the sprite table, each background's
  tiles…); click one to select it. Italic ones are read from the game right now and can
  move.
- **Hover** a byte for what it is: its value, and for the ROM the instruction it's part of.
- **Select** by dragging: in Pixels a drag draws a rectangle (**Alt-drag** a run of bytes,
  row after row). **Select All** (Cmd+A) takes the whole memory, which a ROM is too long to
  drag across. **Go to** picks the place you type or paste. What you select becomes an **area**: see below.
- **Addresses from a RAM map.** RAM maps write work RAM as the game sees it: `$7E0000` to `$7FFFFF`. This page counts
  from the start of the memory, so `$7E160E` is *wram* `0x0160E`, and `$7F0000` is `0x10000`. You don't have to convert:
  paste `$7E160E` into **Go to**, or a range: `$7E160E-$7E1619`, `$7E160E+12` or `$7E160E 12 bytes`. It works while
  another memory is shown too, and the line under the bytes shows both forms. Addresses in the ROM have to be offsets.
- **Find Copies in WRAM** (wram, oam, cgram) shows where the game keeps its own copies of
  the sprite table and palette (see Tips).

### What does each byte do?

Nearly all of work RAM does nothing when you change it. **What Does It Do?** on the Memory page (wram) finds the bytes that
do. It changes them ahead of you, unseen, a few at a time, and looks at what becomes of the game in the next 2.5 seconds. You
play on meanwhile. The bytes get a colour one after another:
- **Green**: it shows in the picture.
- **Blue**: you can't see it, but it's heard.
- **Red**: the game stops or crashes.

All of work RAM takes some minutes. Select a part first and only that is tried. The button stops it, and what was found stays.

Select 1 to 16 bytes and press **Show Me…** for two pictures: the game as it would have been, and with those bytes changed.

The answers are for the place in the game where you asked. In another room other bytes matter, so ask again there.

### Areas: pick the place on the picture

An **area** is a place in a memory with a name: a rectangle you drew, a run of bytes, or the
whole memory. Rules and paint are things you do *to* an area, like layers in a picture
editor. The **Areas** list beside the picture shows the areas of the memory you're looking
at, each with the rules on it and the paint in it.

1. **Draw it.** Drag on the picture (or press **Select All**, or click a line of *What's
   where*). The selection appears first in the list, in italics, and **its name is open
   for typing** right away.
2. **Name it.** Type a name ("title tiles") and press Return: it is now an area of this
   recipe, outlined on the picture with its name. Return without typing keeps the made-up
   name (*Area 1*). If you just select something else instead, nothing is kept, so you can
   look around freely. A name you typed is kept even if you click away.
3. **Do something to it.** **+ Rule** offers everything a rule can do (the same list as
   **What** in the rule editor; the code ones only for the ROM). Pick one and a short
   editor opens with only that op's settings, **When** and **How Much**: the place is
   settled. **More…** opens the whole rule editor, starting on the area. Adding a rule to a
   selection keeps it as an area too.

In the list, a rule's line has a box (on and off) and its **Strength**; double-click it
for all its settings. Click an area, or its name on the picture, to pick it; the picked one
is outlined in the highlight colour. Double-click an area's name (or the pencil) to rename
it: its rules follow. Double-click its size to resize it: type `12`, `$C` or `64 KB`, or `16 x 8` for a rectangle, and
press Return. The first byte stays, its rules follow and its paint stays where it is. An area kept for the game asks first
when recipes use it. Each line ends in its own bin: it removes that rule (it asks), the
paint in that area (it asks), or that area's name (its rules keep their place; nothing is
lost). A selection that isn't kept has none: the next selection replaces it.

**Order matters where places overlap.** Rules work top to bottom, so a later rule works on
what an earlier one left. Drag a rule up or down among its area's rules, or drag an area above
or below another: its rules move with it. The game's areas and *Other paint* stay put.

A rectangle is a rectangle only at the row width it was drawn in; picking it sets the
picture to that width. In Hex and Tiles, and at other widths, it shows as the bytes it is.
A recipe file can also hold an area of any shape (a blob, an outline); the app can't draw one
yet, and lists it by its size in bytes.

**Where areas live.** An area belongs to the recipe it was made in, and is saved and shared
with it. **Keep for This Game** (the bookmark) moves the picked area into the game's
library instead, where every recipe, and everyone who shares the library, can use it; those
are marked with a bookmark in the list. A recipe from before areas shows its rules under
the place they're at, named for the first rule: name that place and it becomes an area
with those rules on it.

Triggers have nothing to do with this: an area only says *where*. Each rule keeps its own
**When** (every N frames, a chance, once, a button, when the run starts).
- In **Pixels**, **Row** sets how many bytes make one row of dots: step it until the
  picture snaps into columns, and a row of dots is a row of the game's data. In **Tiles**,
  pick the format (*bpp*, bits per pixel: how many colours a tile can have, 2 bpp = 4
colours, 4 bpp = 16, 8 bpp = 256), palette and tiles per row, or just click a tile area in
*What's where*.
- The paint value and brush only show while **Paint Mode** is on.

## Finding where a number is kept

Lives, energy, money, a position: the game keeps each somewhere in its work RAM (wram),
and a rule aimed at exactly that place does exactly one thing. The Workshop's **Find** page
finds the place by asking what the number did.

1. Pick what to look for: **A small number** (0 to 255, one byte: lives, energy), **A big
   number** (up to 65,535, two bytes: money, a score) or **A flag** (one bit, see below).
   Try a small number first.
2. Press **Start**. The app remembers every byte of work RAM as it is now.
3. Play. After something happens (or doesn't), say what the number did **since your last
   answer**: **Stayed the Same**, **Changed**, **Went Up**, **Went Down**. If you can read
   the number, type it and press **Is This Number** instead (this works without Start too).
4. Each answer throws out the places that don't fit. The line under the buttons says how
   many are left, and the list shows them with what they hold *now*, live as you play.
5. Repeat until a few are left. Lose a life: **Went Down**. Walk around without losing
   one: **Stayed the Same**. Both kinds of answer help, and Stayed the Same is the one to
   press often: most of memory changes all the time, the lives don't.

When one place is left, or one in the list plainly follows the number on screen:

- **Set Now** writes a value to it once (lives to 9). If the number on screen follows, it is
  the place. Nothing is kept in the recipe; it is only a check.
- **Name It…** keeps it as a named area of the game (*Lives*), for every recipe and everyone
  in the library. A rule's **Area** list has it from then on.
- **Show in Memory** opens the Memory page with the place selected, to put a rule on it
  (**+ Rule**, *Freeze* holds it: lives that never run out) or to paint it.

A wrong answer throws the right place out, and you only notice when nothing is left:
**Undo Last Answer** takes it back. Things worth knowing:

- A game often keeps a number another way than it shows it: 3 lives stored as 2, an energy
  bar of 8 hearts stored as 64, a score in two places. If **Is This Number** leaves
  nothing, undo it and use Went Up and Went Down, which don't care how it is stored.
- Several places can be left that all follow the number (the real one and copies made for
  drawing it). **Set Now** tells them apart: writing to a copy changes nothing for long.
- A number that never changes while you search can't be found: make it change.

### Where you are: let the app look

A position needs no searching. Stand somewhere you can walk and press **Moves Left and Right**
(or **Moves Up and Down**). The app holds the buttons itself for a moment, ahead of the game and
unseen, puts everything back, and lists the places that went one way and back, the likeliest
first. It also nudges each one to see what comes along: the real position pulls its copies with it.

- *Nothing* usually means you couldn't move: a menu, a text box, the pause screen.
- In a game that scrolls, the camera is one of the places too. Set Now tells them apart.
- **Follow It…** makes a rule of the selected place: something that moves as you move
  (*Follow a value*, above).

### A flag: one bit

A game keeps its yes-or-no facts as single bits, eight to a byte: in the air, facing left,
has the key, the door is open. Pick **A flag: on or off (one bit)** and the search is for
one bit. Every bit of work RAM is a place (over a million), and the answers read **Stayed
the Same**, **Changed**, **Turned On**, **Turned Off**, with **Is On** and **Is Off** for
when you know which it is right now.

- Jump, and while in the air press **Is On** (or **Turned On**). Land, **Turned Off**.
  Stand still a while, **Stayed the Same**. A million bits take more answers than a number
  does, and Stayed the Same throws out the most.
- If you don't know which way round the game keeps it (on for "in the air", or on for "on
  the ground"), use **Changed** and **Stayed the Same**: they work either way.
- A place reads like `0x00072 bit 3`: byte `0x00072`, and in it the bit worth 8.
- **Set Now** writes 1 or 0 to that bit only. **Name It…** keeps the byte *with only that
  bit*: a rule on that area changes the one flag and leaves the byte's other seven alone.

## Trying a rule before you add it

**Try**, at the bottom of the rule window, does the rule once in the running game, whatever its
When says, without closing the window. Change something and press it again: each try puts back what the last one changed
first, and closing the window puts back the last, so you add the rule to a clean game. (What the
game itself has changed since stays the game's.) It works with corruption on or off.

If a try crashes the game within ten seconds, the game goes back to just before it and the window says
so. A game that pauses when you leave its window plays on while you try; one you paused yourself waits
for **Play**. A time echo and most ways to follow a value can't be tried: they need some frames.

## Rules that wait for the game: triggers

A **trigger** is a name for something the game's memory says: *Airborne* (this bit is on),
*Nearly dead* (this number is below 2). A rule can wait for one, and then it only fires
while the trigger is true: corruption that follows the play.

1. Find the place on the **Find** page (a flag or a number).
2. With it selected, **Make a Trigger…**: give it a name and say when it is true. A flag:
   *the bit is on* or *the bit is off*. A number: *is*, *is above*, *is below* or
   *is one of* (below). It starts from what the place holds right now.
3. In a rule (**+ Rule**, or edit one), under **When**, pick the trigger in **Only while**:
   *Airborne*, or *Not Airborne* for the other frames.

The trigger is kept for the game, like a named area: every recipe can use it, and so can
everyone in the library.

- **The rule keeps its own timing.** *Only while* is a gate on top of When. *Every 1
  frames* with *Only while: Airborne* fires every frame Mario is in the air; *Every 30
  frames* about twice a second while he is; *When I press a button* only answers while he is.
- *Once, when the run starts* can't wait for a trigger: it fires before the game has run.
- **Once a jump, not every frame in the air:** pick *Once, each time a trigger turns true or false*
  under **When**, then the trigger: *Jumping turns true*. The rule fires in that one frame. A trigger
  that is already true as you start doesn't count; it has to turn.
- The trigger is read as each frame starts, so a rule answers one frame after the game
  changed the flag.
- A rule can change the very byte its trigger reads (and that can be the fun of it). If a
  rule then never stops, or never starts, that is why.
- A recipe from someone else that names a trigger your game doesn't have: the rule never
  fires, and the rule editor says *this game has no such trigger*. Make one of that name.

### The Triggers page

The Workshop's **Triggers** page lists the game's triggers: what each reads, when it is true, and
**Now**: a mark that is lit while it's true, with what the place holds. Jump, and *Airborne*
should light up until you land. If it doesn't, it reads the wrong place, or the wrong way round.

- **+ Trigger** makes one from an address you already know, such as one from a RAM map on the web.
  Type it as the map writes it (`$7E0072` or `7E:0072`) or as this app does (`0x00072`), say
  whether it is a flag, a small or a big number, and when it is true. The line at the bottom says
  what the place holds right now, so you can check it before you keep it.
- If a RAM map says a byte is 0 for *no* and several other values for *yes*, use **A small
  number** with *the number is above* 0, not one of its bits.
- **Several values:** *the number is one of* takes a list, typed as the RAM map writes it: `$0B, $0C`,
  or a range, `$0F-$13`. A `$` means hex; a plain number is decimal.
- **Place** can also be one of the game's named areas (one or two bytes). The trigger then follows
  the area if someone moves it.
- **Edit…** (or a double-click) changes any of it. With a new name, the recipes that use the
  trigger follow.
- The **bin** deletes it, and first says which recipes use it. They aren't changed: what waits for
  the trigger there does nothing until the game has one of that name again.
- When the loaded recipe waits for a trigger the game doesn't have, the panel says so under the
  rules: *No trigger called Airborne in this game*. Click it to come here, and make one with
  exactly that name.
- A trigger that never goes out, with a rule that writes to the same place: that rule may be
  holding it.

### A trigger that moves a rule's strength

A trigger can also be an input of a rule's **Strength Map**, like a key: while it is true it
counts as held. So the picture can get more corrupted for every frame Mario is in the air and
heal while he is on the ground:

1. Open the rule's **Map**, **+ Input**, click **Unassigned**, **Map to a Trigger ▸**,
   *Airborne*. Change: **Add every frame true**, 1: up 1 a frame in the air (60 a second).
2. **+ Input** again, the same trigger, tick **Not held**. Change: **Subtract every frame
   false**, 1: down on the ground. That only stops the rule adding more.
3. To heal the picture, **+ Input** once more, the same trigger, **Not held**, **Revert every
   frame false**, 2: what the rule changed is put back, twice as fast as it came.

**In Super Mario World** *Airborne* is `$7E0072`, *a small number*, *is above* 0: the game keeps
several values there for a jump and a fall, and no single bit is on in all of them. A rule on
*vram* that flips a bit in 128 bytes every frame, with that map and strength 0, breaks the picture
up in each jump and mends it after. To try it, **Import…** `mario-in-the-air.s9xrecipe` from
`docs/corruption/examples/super-mario-world/` in the source code: it brings the trigger.

For a trigger the Change choices say *true* and *false* instead of held and released: the
one-press ones happen when it turns true (*Add when it turns true*, at take-off), or with
**Not held** when it turns false (on landing). The input reads *Trigger: Airborne*. A run
that starts with the trigger already true doesn't count that as a press. Unlike a key, a
trigger comes from the game's memory, so a kept moment replays it exactly.

**Map to a Trigger** lists the game's triggers (hover one to see what it reads); it is greyed
until the game has one. A map from someone else's recipe that names a trigger your game
doesn't have says *(this game has no such trigger)* and does nothing.

### A trigger that resets everything

**Map**, beside **Reset to Normal and Continue Corrupting** in the panel, lets a trigger, a key or the
game pad press that button for you: a clean game each time a level loads, say. **+ Input**, then pick what.
A trigger presses it once, as it turns true (or false, with **Not held**). Paint goes back too, until the
next **Corrupt**. The game's RAM isn't put back: old values there can crash it. The list belongs to the recipe.

### Scripts: count, compare, combine

For what a rule can't say alone: every third jump, two things at once, on until the next hit. The
Workshop's **Script** page holds a small script for the recipe. It listens to the game's triggers, keeps
numbers, and makes triggers of its own:

```
var jumps = 0
trigger Three jumps

on Jumping
    jumps += 1
    if jumps > 2
        jumps = 0
        fire Three jumps
    end
end
```

*Three jumps* can then be picked wherever triggers are: a rule's **When** and **Only while**, a
**Strength Map**, and what resets everything.

| Write | It means |
|---|---|
| `var jumps = 0` | A whole number to keep. It starts over with each run, and when you change the script. |
| `trigger Three jumps` | A trigger of the script's own. |
| `on Jumping` … `end` | Runs in the frame *Jumping* turns true. `on not Jumping`: turns false. |
| `every frame` … `end` | Runs in every frame. `every 60 frames`: about once a second. |
| `jumps = 5`, `jumps += 1`, `jumps++` | Changes a number. Also `-=`, `*=`, `/=`, `%=` and `--`. |
| `if jumps > 2` … `else if` … `else` … `end` | `==` `!=` `<` `<=` `>` `>=`, with `and`, `or`, `not` and brackets. |
| `fire Three jumps` | True for this one frame. |
| `turn Three jumps on` | True until `turn Three jumps off`. |
| `# note` | A note to yourself. |

- **A trigger in an `if`** is just its name: `if Jumping`. With a space in the name it needs quotes there:
  `if "Facing right" and jumps > 1`.
- **Two things at once:** `every frame`, then `if Jumping and not "Facing right"`, `turn Jump left on`,
  `else`, `turn Jump left off`, `end`, `end`.
- It is used as soon as you stop typing. With a mistake in it, the line is marked, the line below says what's
  wrong, and the last version that worked goes on.
- **Right Now** shows each variable, and whether each of its triggers is true and how often it turned true.
- **Examples** adds one that works; **Insert Trigger** saves typing a name.
- The script runs once a frame, before the rules, so what it fires counts in that same frame. A block
  that listens to one of the script's *own* triggers runs a frame later.
- It can't change the game's memory by itself: that is what rules are for. There are no loops, so a script
  from anyone always finishes.
- The recipe keeps it: it is saved, shared and replayed with it. The Recipe page lists it as *a script*, and
  its bin takes it out.

### Only some bits of a byte

Under **Where**, **Bits** says which bits of each byte a rule may change: *All eight* (as
rules always did) or *Only bit N*. Whatever the rule writes (a fill, a freeze, random
values), the other bits stay as the game has them. A named flag from the Find page brings
its bit along when you pick it under **Area**. So *Fill with 0* on *Airborne flag*, every
frame, means "never in the air", and nothing else kept in that byte is touched.

## Corrupting the ROM

The ROM is the game itself. Two ways to corrupt it:

- **Classic**: a rule whose *When* is *Once, when the run starts* changes the ROM, and the
  console restarts so the game boots from it. Each seed is a different corrupted game.
  Starter: **Classic ROM sprinkle**.
- **Live**: any other *When* changes the ROM while you play. Starter: **Live ROM drip**.

A run always starts from the clean ROM. The ROM's header and the few bytes that tell the
console where the game starts are never changed.

**The code map.** While you play, the app notes what the game does with every ROM byte:
runs it as code, reads it as data, or copies it to the screen as graphics. The panel's
ROM line says how much it knows, and the Workshop's **ROM** page has the details. It only knows what it has seen, so **play a while
first**; it's saved in your library and adds up with your friend's. In the Memory page,
**Code** shows it (teal), **Data** (pink), **DMA** (graphics, yellow-green). **Live**
(yellow) shows what the game runs and reads *right now*: bright this frame, fading over
three seconds. Watch which code and tables a scene uses, or whether a corrupted spot
is in play.

**Aiming at code.** In the rule editor, with the memory set to rom, **Aim** picks bytes by
what they are: **Opcodes** (which instruction it is), **Operands** (the number or address it
uses: changing those never breaks the code's flow), code, data, graphics, or anything the
game used. **Instructions** narrows it to some kinds (arithmetic, branches, jumps…) or
leaves some out; *width* and *stack* almost always crash at once, so "all but" starts with
those ticked. An aimed rule only picks bytes the code map knows.

**Code ops** (in *What*):

- **Swap opcodes**: an instruction becomes another of the same size, like add into
  subtract, increase into decrease, store into clear.
- **Flip branches**: every "if" goes the other way. Doors that never open, enemies that never
  die. The gentlest of the three.
- **NOP out**: the instruction does nothing at all: a sound, a check, a calculation that
  just doesn't happen.

Starters: **Branch flips**, **Operand nudge**, **Opcode swap**.

**Pointer swaps.** Games pick what to do next from **jump tables**: lists of routine
addresses (one per enemy type, menu screen or cutscene step) that the code jumps through.
While you play, the app notes every such jump and finds the tables behind them; the ROM
page says how many (*52 jump tables found, 41 with entries to swap*), and the viewer's
**Jumps** overlay shows them (blue): entries the game used strong, likely ones lighter,
the jumping instruction in between. Hovering an entry says whose table it is and where it
goes.

**Swap pointers in jump tables** (in *What*) gives a picked entry the address of another
routine the same code jumped to. Every jump still lands at the start of a real routine,
so the game keeps going and does the wrong thing with its own parts: an enemy runs
another enemy's behaviour, a menu opens the wrong screen. **Entries each time** is how
many. **Also use entries nobody has jumped through yet** adds more variety (a bit less
safe); **Both ways** makes two entries trade routines.

Starters: **Pointer swap** (3 at the start, classic), **Pointer roulette** (button 1: one
more each press, live).

**Scripts.** RPGs run their events, dialogue, characters' moves and battle AI as little
scripts: lists of commands the game reads one by one, each a number with a few more numbers
after it (*show dialogue 12*, *walk left 3 steps*). While you play, the app notices when the
game reads a command and jumps to the code that runs it, and learns the game's **script
engines**: which commands it has, how long each is, and where its scripts are. The ROM page
says what it found (*2 script engines found: 63 commands, 28 with a known length*); the
Memory page's **Scripts** colours show the commands it saw run (strong where a script change
may touch them, their numbers lighter) and hovering one says which command it is. Action
games usually have none. Play a while where scripts run: an event, a conversation, a battle.

Two things in *What* (ROM) work on them:

- **Swap script commands**: a command becomes another command of the same engine and the same
  length, so the script keeps its shape: an event shows another dialogue, a character does
  another move, the story takes a turn it shouldn't. **Engine** picks one when the game has
  several (events, movements, battle AI); which is which shows when you try.
- **Nudge script arguments**: the command stays, one of its numbers changes a little (−2..2
  is a nudge): another dialogue, map, character or position.

Both only touch commands the game was seen running whose length is sure, and never the ones
that jump (a branch, a call, a loop), so they're much less likely to stop the game than
random bytes in the same places. A change only shows when the game reaches that command
again: a script that loops, an event you go back to, a battle, or a kept moment played again.
Or the classic way, *Once, when the run starts*: the game boots with its scripts changed.
Starter: **Script swap** (one every 5 seconds).

**Words.** The app finds the game's own text by itself: what people say, the names of items, the
menus. The ROM page says how many words there are, and names a few. **Change words of the
game's text** (*What*, for the ROM) gives each picked word

- **another of the game's words** of the same length: "My name is Alive";
- **its own letters, mixed up**, the first and last where they were: "Mliday, the ctalse is";
- **one of the words you type**: every frog, every cheese, every friend's name. Type some of
  three, four, five and six letters, so every word finds one that fits.

Nothing but the letters changes, so the game plays on as before. What is on the screen already
stays until it's written again: talk to somebody. **Words each time** at 100,000 is every word of
the game, and *Strength* is then how many of them. It works in games in English whose text isn't
packed; the rule says so when it can't read any.
Starters: **Wrong words** and **Frog cheese** (edit its rule and type your own).

**States.** A game keeps small notes in its work RAM about what it is doing: which screen or
mode it's in, what each enemy is up to, whether a door is opening. It reads the note and jumps
to the routine that goes with it. While you play, the app sees which bytes the game picks its
routines by, and remembers every value each one has held. It calls them **state variables**.
The ROM page says how many it found; on the Memory page, *wram* coloured by **States** shows
where they are, and hovering one says which jump goes by it and the values seen.

**Jump to another state** (*What*, for work RAM) gives one of them another value it has held
before, so the game does another of its own things at the wrong time: an enemy starts dying
while it walks, a menu opens in the middle of a fight, the level thinks it's over. The value is
always one the game knows, so it seldom stops the game, where a random byte in the same place
often does. It only picks variables the game went by in the last two seconds. **Variable** keeps
it to one of the game's jumps; try them to find out which is which.

The app learns states only from **the game's own play**: not once anything has been corrupted,
until the game is reset, you load a saved state, or Back to Normal takes you to before the run.
So on a new game, play a few minutes first, through as many screens and enemies as you can. Not
every game picks its routines this way, and the ROM page has no such line if none were found.
Starter: **State jump** (one every 5 seconds).

**When the ROM crashes the game**, the crash guard looks at which changed bytes the game
actually ran or read just before, and puts back only those, keeping the rest. That's what
lets a classic run with hundreds of changes keep playing. The **Changes** overlay shows
changed bytes in orange, bright once the game has used them; hovering one says so.

**Bad jumps are caught at once.** Most crashes from changed code start the same way: right
after running a changed byte, the game jumps into the middle of an instruction, into empty
ROM, or into nowhere. The app notices that the moment it happens, puts back the byte that
caused it and plays that frame again, so you see at most one frame repeat instead of a
crash and a rollback of a second or more. The message line says *Caught a bad jump: reverted 1 ROM byte* (hover for *Caught at $C0:1234, jumped
into the middle of an instruction*), and the ROM page counts them (*12 bad jumps put
back at once*). It only works where the code map knows the code, so it gets better the more
you've played. Crashes that build up slowly (a wrong number that breaks things later) are
still the crash guard's. To watch a crash happen instead, untick **Undo a ROM change
the moment it derails the game** on the Safety page (or set `"instant_revert": false`
in the recipe). Starter: **Code drip** (two bytes of code changed every two seconds).

**Live ROM changes are tried before they land.** When a live ROM rule fires, the app holds
the change back and plays a second ahead with it, unseen and silent, a little at a time
while your game goes on. If the game would have crashed, the rule rolls again and the new
pick is tried instead; after three tries that firing is skipped. What passes lands about a
third of a second after the rule fired (a second or so when several picks had to be tried). The message line
says when something was re-rolled or skipped (*Tested ahead: drip would crash, so it picked
again*), and the ROM page counts them (*30 changes tested first (3 re-rolled, 0 skipped)*).

It can't promise everything. A change in code the game won't reach for a while goes through
untried, and the game has moved on a little when a change lands. The instant revert and the
crash guard still watch it.

It's **Test ROM changes before they reach the game** on the Safety page. A rule can also
choose for itself, with **Test before it lands** in the rule editor:

- **As the recipe says** (the default): tested, unless the recipe turns testing off.
- **Always**: tested even then. Good for rules that often crash the game, like swapped opcodes.
- **Never**: the change lands the moment the rule fires. Good for a rule on a hotkey, or one
  that should follow what you do.

It's grey for rules on other memory: going back after a crash already undoes changes there.
Unticking the switch on the Safety page turns off every test, whatever the rules say.

**Look ahead**, under that switch, says how far ahead each change is tested. A change lands after
about a third of that time: 1 second ahead (the default) lands after a third of a second, 0.5
almost at once, 3 after a second. Longer tests can catch crashes that take longer to show, but in
our measurements three seconds caught hardly more than half a second. *Off* (0) turns testing off for
this recipe, except for rules that say Always. It's saved in the recipe, so a shared recipe
plays the same for everyone.

In the recipe file it's `"test_first"`, in seconds (`0` is off); on a rule, `"test_first": true` is Always and `false` is Never.

Each switch on the Safety page has a line under it saying what it watches for, what it does
then, what it costs and what *off* means, followed by what it has done for this recipe so far
(*So far: 12 tested, 2 picked again*) or why it has nothing to do right now (*This recipe
has no ROM rules*). *After a crash* says what the chosen action does in one sentence.

## Survivors and pins

**Survivors and pins** (on the Workshop's **ROM** page) lists changes the game used in
at least 100 frames with no crash afterwards, newest first: where, what changed, and the
instruction before and after (`BNE → BEQ`). Select the ones you like and **Pin Selected**,
with a note if you want. A pin is part of the recipe: it's applied every time a run
starts, the crash guard never undoes it, and it's skipped on a different version of the
game. **Save** to keep pins. A recipe with only pins is a hand-made ROM hack.

## Turning the game's functions off

Games are made of functions: one moves the player, one runs gravity, one checks collisions,
one thinks for each enemy, one scrolls the screen. The Workshop's **Functions** page
lists the ones the game has called, busiest right now first, with how many of the last 5
seconds they ran in. Tick **Off** and the game skips that function from the next frame on:
its first byte becomes a return, so it's called and comes straight back. Untick to put it
back.

The app can't know which one is gravity: try the busy ones near the top and watch what
stops. When you find a good one, give it a **Name** (*gravity*): double-click its **Name**
cell in the table (or select it and press Return), type, and press Return; Esc cancels, and
an empty name removes yours. The **Name** field under the table does the same. What you did
with a function (its button, a timer, changes) shows in the **In play** column. Names are
saved in the library (*names.<you>.json*), so everyone who shares it sees yours, and you
see theirs with who named it: *jump (erik)*. Then pick a button (**Button 1** to **9**) and **Keep in Recipe**:
that button turns it off and on again while you play (in the panel's **Buttons**, or on
the remote page). **Starts off** has it off from the start of every run. **Save** to
keep it.

**Going through them quickly.** Select a function in the table and hold **H**: it's off while
you hold, and back the moment you let go. Keep holding and press the arrow down to go on to the
next one. **Hold to Turn Off (H)** under the table does the same with the mouse. Nothing goes in
the recipe, and a function you had already switched off stays off. The game has to run while you
do it: if it pauses when you click in the Workshop, untick *Pause emulation when window is not
focused* in the settings (General).

**Finding one again.** Type in **Find by address or name**, and pick what to **Show**
beside it: *Running now* (ran in the last 5 seconds), *Off*, *In play* (a switch, a button,
changes or protected), *Guarded*, *Named* or *Not named yet*. Both apply at once, and
*12 of 545* says how many are left when some are hidden. The table doesn't reorder or hide
rows while you look at it: what you change shows in place, and the list sorts and filters
again when you pick another filter or come back to the page.

A paused game (the game pauses when you click in the Workshop, unless you turned *Pause when
unfocused* off) keeps your tick until it runs its next frame: the box stays ticked and its
tooltip says *Turns off when the game runs its next frame*.

**Keeping it safe from other corruption.** A function you play with is *guarded*: its code
(the *Size* column says how much the code map knows) is left alone by every other rule and
by paint, so only your change touches it. That's automatic for a function you switched off
or kept as a switch; tick its box in the **Guard** column (or **Protect it from other
corruption** under the table) to guard one without changing it, and **And what it calls**
to guard the functions it calls too (the Guard cell then says *+ calls*). *auto* in the Guard
column means it's guarded anyway, while it's off or changed; hover it to see why. When a guard
goes up, bytes other corruption had already changed in it are put back. Paint stops at
guarded bytes and the message line says which function kept them. **Show in ROM** opens the
Memory page on its code with the **Functions** colours: function code light, guarded code
stronger, the first byte of a function that's off strongest; hover a byte to see whose code
it is.

Switches work while corruption is on (press **Corrupt**). Some functions can't be skipped
(one that reads data placed right after its call, or one the game needs to keep going):
the game breaks, and the crash guard turns that function back on. A few are called two
different ways; those can't be ticked at all.

The list grows as you play: the busiest functions show up in the first second of a scene,
rarer ones (a boss, a menu) when you get there. What everyone has learned is saved in the
library (*calls.<you>.json*), like the code map, so it carries over.

**On a timer.** Tick **Timer** before **Keep in Recipe**: *off for 2 s every 10 s* turns it
off and on by itself, counted from the start of the run. Short times make it flicker.

**Following the game.** Choose a memory trigger under **Follows** instead and the game turns it off
and on for you: *off while Airborne*, *off while not in a menu*. The triggers are the ones the rules use
(**Find a Bit** on the Find page makes them). Your own click or button still works in between,
until the trigger turns again. What the game did meanwhile stays done.

**What Do They Do?** A list of addresses says little. Go somewhere with something going on and
press the button above the table: the app plays the next seconds of the game unseen, once for each
of the 64 busiest functions, with that one off, and presses some buttons for you. Ten seconds or
so later **Without it** says what became of the game: how much of the picture differed, *sounds
different*, *stands still*, *crashes* or *the same*. Select one to see both pictures side by side,
and choose **Does something** to hide the rest. The game plays on meanwhile, and nothing in it
changes. *The same* is only about these seconds: a function for doors does nothing where there are none.

**Skip.** Off is all or nothing. The **Skip** slider under the table makes the game miss the
function only now and then: at 50% it runs in about half the frames, others each time. What it
does slows down or gets unreliable: a story that loses every other letter, a jump that sometimes
forgets to come down. The slider is the **Strength** of a rule in the recipe, so a pad, a trigger
or the music can move it too (*Strength Map…*). All the way left takes the rule out.

For chaos instead of picking: the rule type **Turn functions off** (ROM) turns random busy
functions off when it fires; **Back on after** puts each one back after a while, so with a
trigger every 10 s and 5 s here a different function is missing half the time. Starters:
**Function roulette** (each press of button 1 turns one more off) and **Function flicker**
(one off every 10 s, back 5 s later). **Skipped beats** skips a few in every frame, others each time.

**Pick from** says which functions such a rule may take: the 64 busiest, any it has seen, or **the
ones that show something**. For those the app first finds out, unseen, which functions the game
looks or sounds different without and can do without (ten seconds or so, as *What Do They Do?*
does). Skipping only those is the kindest and the most visible way to corrupt a game's code there
is here: Skipped beats does it. They're the ones of that place; press *What Do They Do?* again
somewhere else to add more.

### Another function in its place

**Stand In…** answers a question you can't guess: what if another of the game's functions ran each time this one is called? Pick a
function on the Functions page, best one that *does something* (see above), and press it. The app tries 40 others while you
play on, which takes a few seconds, and shows a picture of each that does something of its own. In our tests that cleared the
stage in Goof Troop, and gave Zelda a second Link.
- **Put It In**, or a double-click: it runs from the next frame. Pick another one and it takes over.
- **Put Back**: the game's own again.
- **Keep in Recipe**: in from the start of each run, or on one of the buttons.
- **Try Others**: another 40, from where you are now.

**What If…** answers the question for the whole game: *what could happen here?* The app changes the running code one way at a time,
or one byte of the data the game reads (movement tables, animations, texts, colours), plays the next seconds unseen, and shows a picture each time something comes of it that looks unlike everything before. A frame marks a small
difference. It stops at 18 pictures, after some seconds; **Show More** goes on, **Look Again** starts over from where you are now. Pick a picture
and press **Make It Happen** (or double-click it): it goes into the game and your recipe, and new pictures are tried on top of it. So you can build a
corruption one picture at a time. **Undo Last** takes the last one out again.

A stand-in is about as hard on a game as turning the function off. What you see in the picture is the next 2.5 seconds: later it can go
wrong, and the crash guard takes it back then.

## From a value to the code that sets it

You found where the game keeps your lives (**Find**). Press **Who Sets It?** and play on. When a life goes, the
line of code that took it is in the list, with what it did (*3 became 2*). Below it are the lines that ran
just before, each explained in words. Pick one and press **Change It**: leave the write out and lives are
never lost, or change the number a line or two up and you lose three at a time. **Start Over** forgets the
lines seen so far, so only what writes the value from then on shows up.

In Pocky & Rocky it led from the clock to two numbers, and now the time runs upwards.

## The game's own knobs

A game is full of numbers. Most are addresses, pictures and flags, and changing one breaks something. But some are *how fast you walk*, *how hard you
fall*, *how far a shot goes*. The app can find those.

1. Do something where a lot moves: walk both ways, jump, shoot.
2. Workshop, **Functions**, **Knobs**, and press **Find Knobs**. Play on; it takes about a minute, and they come as they're found.
3. Turn one. It counts at once, in the game and in your recipe.

The app plays your last eight seconds again, unseen, with one number a little lower and a little higher at a time. Where things go a little less far one
way and a little further the other, it's a knob. The three pictures show the same instant with it turned down, as it is, and turned up.

The marks on a slider are *none at all*, *the game's own*, *twice* and *three times* as much. All the way to the left is the other way round: walk left and
you go right. Numbers that belong together, such as the speeds for left and right, turn as one.

Give the good ones a name. Knobs are kept with the game, so they're there next time, and everyone who shares the library has them too. **Find More** in another
place of the game adds to them. The bin takes one out of your list.

**Also show the … that only say where a piece is drawn** adds the places: a head, a shadow, a letter. Turn a few and a character comes apart.

**Surprise Me** turns up to eight at random, at least one speed among them. Again: those go back and others are turned. What you turned yourself stays. It's a mild
way to corrupt a game: of sixty tries, fifty-nine were still going after a minute.

A knob you turned is a change in your recipe, so what changes can do it can do too: on the Recipe page, give it a button, a time, or a trigger to follow, like *twice as
fast while the button is held*. Turning it again keeps that.

## Changing how a function works

Turning gravity off is one thing; changing it is more fun. Select a function and **Change
It…**: its code, line by line, and what each line can become without breaking the shape of
the code. Don't read assembly? **Hover an instruction** and it says what it does in plain
words (*Adds a number to A… / #$04 is the number itself: 4*); hover **Can Become** for what
that kind of change does to the game:

- **a number**: `LDA #$04` becomes `LDA #$01` (gravity 4 → 1), or `ADC` becomes `SBC`;
- **a decision**: a branch becomes its opposite (*if on the ground* becomes *if in the air*),
  or *always*, or *never*;
- **a sum**: `ADC` ⇄ `SBC`, `INC` ⇄ `DEC`, `ASL` ⇄ `LSR`…: the speed goes the other way;
- **a write to memory**: left out, so what it moves, counts or remembers stands still; or a zero, or whatever
  another register holds, written instead. In Pocky & Rocky one of them sends the camera up the road without you;
- **a call**: skipped, or sent to another function of the game: the enemy runs the player's
  movement;
- **the whole function** (the first line): it runs 2, 3 or 4 times each time the game calls it.
  What it adds is added twice, so things speed up: in Goof Troop the walk, in FE4 the scrolling
  story. Some functions can't, and the text above the lines says why.

**Apply** changes it at the next frame (corruption on); **Put Back** undoes it. **Keep in
Recipe** keeps it, on a button that toggles it if you like, starting on or not, and with a
timer (*on for 1 s every 4 s*) or following a memory trigger (*on while Airborne*: another
gravity only in the air). Nothing else corrupts a function while you change it (its
code is guarded). If a change breaks the game, the crash guard goes back to before the game
first ran your change (as far as its last 30 seconds reach) and puts it back: going back
only a moment would keep what the change already did to the game's memory.

**Risk** says, for each line, how often a change like it stopped the game in tests, judged
from where the changed value goes next: *Low · a value in memory* (a speed, a timer),
*Medium · an index* (it picks an entry from a table), *High · a pointer* or *a call's input*.
Select a line and the line under the choices says why, in words, and the measured share (*about
4 in 100 changes like this stopped the game within 30 seconds*). Click the Risk header to
sort the lowest first; nothing is hidden. It's about the line, not the whole function: the
game's busiest functions (its main loop and what runs every frame) break more easily than
their lines suggest, so start a little further down the list.

**Try 5 s Ahead** plays the change you've set up five seconds ahead, unseen, and once
without it, then says what happened, under the risk: *still running* (and whether the picture
differs from without it), *froze after 1.2 s* (the picture stopped, where without the change
it kept moving), *crashed*, or *the game didn't run this code in 5 s* (try again where the
game uses it). Your game doesn't change; it pauses for about a second. The Risk column is the
average for changes like this one; the try is this change, here, now. In tests it saw about
4 in 5 of the changes that stopped a game within 30 seconds, and almost never called a
healthy one broken. What it can't see: a change that only does harm later, or somewhere
else in the game. It needs corruption on, like Apply, and runs while the game runs.

**What Does Each Line Do?** Trying lines one by one takes an evening. Go somewhere with something
going on and press the button above the lines: the app plays the next 2.5 seconds unseen, once for
each line with that line changed (a number at a quarter and at three times its size, a decision or a
sum the other way, a call skipped, a write left out or done with something else), and presses some buttons for you. **Tried** then says how much of the picture
differed, *sounds different*, *stands still*, *crashes* or *the same*. Click its header to put the
lines that do the most first. Select one to see both pictures side by side, with the value that did it already
filled in: **Apply** and see for yourself. Hover a line for everything that was tried there. In tests about half
of the changes did something and the game went on. Like the Functions page's *What Do They Do?*, it's about these
seconds: go to a fight to find out what the fighting code does.

**Surprise Me** (above the table on the Functions page) does all of that for you. It finds three lines
that do something you can see or hear, checks unseen that the game goes on with all three for ten seconds, and changes
them. The message says which ones, and they are in your recipe like any change you made yourself: save it, or open
**Change It** to take one out. Press it again and three others take their place, unless you gave one a
button, a timer or a trigger. It takes a few seconds, longer the first time in a new place; you play on meanwhile.
Turning corruption off ends the search. In tests 93 of 96 surprises kept the game moving for 20 seconds without the crash
guard's help. Go where the action is first: in a menu you get a surprise about menus.

**Slow Rot**, beside it, is Surprise Me that goes on. Pick a pace in its menu and play: every 10 seconds, 30 seconds or
2 minutes one more line is changed, on top of those before. It takes gentle ones, so the game goes bad slowly
instead of all at once. With ten in, the oldest is mended for each new one, and it can go on all evening. The button
counts them, and the message says what the last one was. In its menu, **Take the Last One Back** undoes the newest,
**Stop Here** ends it with everything left as it is, and **Mend It All** gives the game its own code back. The lines
are in your recipe, so **Save** keeps a rot you like. In tests 22 of 24 games still moved with ten lines in, without the
crash guard's help; with ten lines picked by chance, 6 did.

For chaos: the code rules (*Swap opcodes*, *Flip branches*, *NOP out*) and the aimed byte
rules can tick **Only inside the busiest functions**, so their changes land in the code the
game is running all the time, and **Only where a change is low risk**, so they pick the
lines Change It marks Low. Six changes a minute stacked up kept the game moving in 45 of 60
tests with it, against 33 of 60 without.

## Editing memory like a picture

The old Photoshop way, built in. In the Memory page's **Pixels** view:

- **Drag** to draw a rectangle and name it in the **Areas** list; **+ Rule** puts a rule on
  it, and the whole-area ops (*Shift*, *Flip*, *Levels*, *Filter*, *Stamp*, *Fill*) act on
  all of it.
- **Paint Mode** paints *in an area*: pick one first (or just select a place: it is kept as
  an area when you start painting; **Select All** for the whole memory). Drag to set bytes
  to **Value** with a **Brush**; the brush stays inside the area. Alt-click picks a byte's
  value. Each drag is one **stroke**. Painted bytes go into the recipe and are listed under
  their area as **Paint**; the bin on that line forgets them (**Clear
  Paint** on the ROM page forgets all the ROM's paint). Paint outside every area (from an
  older recipe, or an imported picture) is listed as **Other paint**. While painting, the
  strokes' history takes the place of *What's where*.
- **The eraser** (beside Undo and Redo while painting) turns the brush around: a drag takes
  the paint off the bytes it passes, inside the picked area. While it's on, the painted
  bytes are marked on the picture. On the ROM it is a draft like paint, and **Apply Paint**
  gives those bytes the clean game's values back. On the other memories the paint leaves
  the recipe and the bytes stay as they are until the next run. An erasing stroke is in the
  history and can be undone like any other.
- **Picture ▾ > Export PNG…** saves the selection (or the whole memory) as a greyscale
  picture; edit it in any image editor and **Picture ▾ > Import PNG…** puts the changed
  pixels back as paint (one stroke).

### Painting the ROM: draw first, then Apply

Painting the game itself usually crashes it, so ROM paint is a **draft**: the view shows
the bytes as you drew them (tinted, with a mark beside their rows) but the game doesn't have
them yet. Draw as much as you like, then press **Apply Paint**: everything drafted goes in
at once.

For the next **ten seconds** the app watches the game, whether you're corrupting or not. If
it crashes, the game goes back to the moment before Apply, the painted bytes come out
again, and your strokes are back in the draft. The page says so in orange: *Your paint
crashed the game: CPU stopped… It's back in the draft*. Undo a stroke or two and Apply
again: that's how you find the stroke that did it. If the game holds up for ten seconds,
the paint stays (a crash after that is the crash guard's, as usual). With *Catch crashes*
off on the Safety page there's no watch.

**Throw Away Draft** forgets the drafted strokes. Other memories (work RAM, VRAM…) aren't
drafted: they change as you drag, as before.

### Undo, redo and the history

**Cmd+Z** (Ctrl+Z) undoes the last stroke, **Shift+Cmd+Z** (Ctrl+Y) redoes it, while the
Memory page has focus; the arrows beside the draft do the same. **Paint History** under
*What's where* lists them, newest first: *Stroke · 24 bytes at 0x01C234 → EA*, *Applied ·
4 strokes, 54 bytes*. Click one to go back to just after it; the greyed ones after it can be
redone until you paint something new. Undoing an *Applied* takes it out of the game and its
strokes go back to the draft. The history is cleared when you load another game or recipe.

### Painting before the game starts

**Corruption > Start Games Paused**: a game you open waits before its first frame (the
panel says *Paused · Play starts it*). Paint the ROM and Apply, then **Play** at the top of
the panel (or **Emulation > Run**): the game boots with your paint, and the ten-second watch starts with its first
frame.

## Bending the picture

Every frame the game tells the console's picture chip how to draw: which mode, where each
layer is, which layers show. The memory called **picture** is that conversation: 47
settings, one byte each. **0 leaves a setting as the game set it**; any other value
changes it, and it stays that way until something writes again. So the picture is not
jittered, it is *held*: shifted, cut into slabs, leaned, upside down, in the wrong mode.

**It can't crash the game.** The settings are used only while a frame is drawn and the
game never sees them: it plays exactly as it would without. Use it with a code recipe for
a broken game in a broken picture, or alone for a hard mode (play a level mirrored).

- **Starters**: **Picture: shifted**, **slabs**, **seasick**, **wrong mode**, **flip on a
  key** (corruption hotkeys 1, 2, 3: upside down, mirror, stretch) and **roulette** (two
  settings at random every four seconds).
- **Your own rule**: **+ Rule**, **Memory: picture**, then pick a setting by name under
  **Setting**; the line below says what its values do, and *Random value* starts on values
  worth trying. A group (*Slabs*, *Wave*, *Every setting*…) lets the rule pick among several.
- **What** works as on any memory: *Random value* for a new look each time, *Add* to make
  something travel (add 3 to *Wave: phase* every frame and the wave rolls), *Flip bits*
  with a hotkey for on and off, *Freeze* to hold one value.
- **The settings**: the whole picture sideways, up and down and **mirror**; each layer and
  the sprites on their own; **slabs**, **lean**, **wave**; **upside down** and **stretch**;
  **mode** (the game's graphics read as another mode); which **layers show** and how
  **colours mix**; **mosaic**; a layer drawing another layer's map or tiles; tile and
  sprite **sizes**; and, on a mode 7 picture, **zoom**, **turn**, **lean** and **mirror**.
- The Memory page shows the 47 numbers (**Memory: picture**), named under *What's where*.
- **Back to Normal** puts the picture back; so does a new run. Stopping a recipe leaves the
  picture as it is, like any change.

## A worn processor

The memory called **cpu** is what the processor gets wrong. The game's own code runs and not a byte of it is changed, but in
some places a sum comes out one too high, a comparison is made with the number next to the right one, or a timer counts in
twos. It's always the same places, so the game is broken in one way of its own: a room that slides away, a beach at night,
text said twice.

**Worn CPU**, **Many at Once…** on the Workshop's Functions page tries many of them unseen and shows a picture of each. Pick one, **Use This
One**, and play on. The recipe keeps it. **Undo Last** goes back to the processor before; what came of it in the game stays.

**Worn CPU**, **One Sum at a Time…** is the precise one. A game only does arithmetic in a hundred places or so at a time. Each is tried
alone, one or eight off, and mostly just one thing goes wrong: Link walks through walls, a shadow leaves its owner, somebody's timer never ends. Pick
one, play, pick another on top, up to eight. **Undo Last** makes the last one right again.

**How far off** turns the last one you picked while the game plays. Some slide the whole cast across the screen and back; others flip between two things.
In the middle it's right.

- **It can crash**, unlike the picture and the sound. The guard takes it back, and then other places go wrong instead. With single
  places, the last one you picked is taken out, unless a rule was there to blame. The recipe still has it, so it
  comes back with the next run. To be rid of it, set its *wrong by* to 0 on the Memory page.
- In a rule, pick the memory **cpu**. *Wrong by* says how much, *in how many places* how often, and **Wrong places** which:
  each number is another broken game, so that is the one to map to a knob or let a rule roll. *One place 1* to *8* are the single ones:
  how far off, and the address.
- The starter **Worn processor** goes easy: one place in a hundred, others every ten seconds.

## Bending the sound

The memory called **sound** is the same idea for your ears: 41 settings between the game's
sound chip and what you hear, 0 for *as the game set it*. **It can't crash the game**: what you
hear is a second sound chip that plays along with the changes on it, while the game talks to
its own.

**The Sound page** in the Workshop is a mixing desk. Move a slider and you hear it at once; the
words beside it say what it does now (*2.5 semitones down*).

**Which sound plays for which**, further down that page: a game asks for each sound and tune by a
number, and the page lists those it has asked for. Pick another for any of them, or press *Mix Up*,
and the jump sounds like the door. The line of the sound that plays now is bold, so you find out
which is which by doing things in the game. The recipe keeps it.

1. Load a game with music playing, open the **Workshop**, **Sound**.
2. Move **Pitch**. The arrow beside a changed setting puts it back; **All Back** puts back
   everything, and **Undo** takes back your last change.
3. Under **Voices**, tick **Only** on one voice after the other: that is how you find out which is
   the melody, the bass and the drums. The bars show who is playing.
4. Give a voice another **Instrument**: it steps through the sounds this game has loaded, so it is
   always a real one. It changes at the next note.
5. Press **+** beside any setting to make a rule of it: the rule goes between the game's own value
   and the one you set. Give it a beat, a button, or *Only while* a trigger is true.

- What you set is kept in the recipe, and every run starts with it (**Also in This Recipe** on
  the Recipe page). Rules on the same setting take over while corruption is on, and you see
  them move the slider.
- **Whole sound**: pitch, out of tune, wobble; quieter, left and right, muffled, thin; and what
  breaks it: coarse, robot, stutter, backwards. **Voices**: pitch, instrument, off, hiss instead of
  an instrument, bent by the voice before. **Notes**: never let go, slow start, die away. **Echo**:
  how loud, how long, how much comes back, and its tone. A game without an echo gets one with
  *Loudness*.
- **With a strength map** a rule's strength can follow the game: the music goes sour while Mario
  is in the air. Strength decides how often a rule on one setting fires.
- **Starters**: **Sound: drunk band**, **wrong instruments**, **broken tape**, and **underwater on a
  key** (corruption buttons 1, 2, 3: under water, a long echo, robots; again to put it back).
- **Not here**: the tempo. The game's own music program keeps time, and changing that changes the
  game: use a rule on **aram** for it, which can stop the music for good. Music that comes from a
  CD-quality MSU-1 file isn't the sound chip's either.
- Hear nothing? The line at the top of the page says why: paused, or the app's sound is off.

## Remote control from a browser

A friend (or you, from your phone) can run the corruption from a web page: load one of
the starter recipes that come with the app, Corrupt and Stop, Chaos, Re-roll, *It crashed: go back*, *Back to normal*, each rule on or off and its
strength, the recipe's buttons, and a live picture of a memory to paint in (tick
**Paint**, choose a value, tap or drag). The game itself isn't on the page: stream it as
you normally would.

On the Workshop's **Sharing** page, **Remote Control**: tick **Allow remote control from a browser**. The app
then listens on this computer only (port 8095), so on its own only a browser on this
computer can reach it: **Copy Link** and open it here to try.

**From elsewhere** it needs a way in that you control, with a login in front. One way is a
Cloudflare Tunnel on a domain of yours, with Cloudflare Access letting in only the emails
you choose:

1. Route a hostname of yours to `http://localhost:8095` on this computer with
   `cloudflared`.
2. In Cloudflare Zero Trust, add an Access application for that hostname that allows only
   your and your friend's emails. Never route it without this.
3. Type `https://<that hostname>` into **Public address**, **Copy Link**, and send it.

The link carries a key after the `#`, which browsers never send to any server; the page
takes it out of the address bar and remembers it in that browser, so next time the plain
address is enough. **New Key** makes a new one: old links stop working, everyone connected
is dropped, and browsers that remembered the old key forget it. The panel says who is connected
(the email they logged in with), and the message line says what each of them does
(*Remote (erik@…): pressed button 1*).

What a remote can't do: anything with files (your own recipes, saving, ROMs, backups,
exporting), or settings; the starters it can load are built into the app. Painting only changes the emulated SNES, which the crash guard
looks after: the worst a remote can do is crash the game it's corrupting. Remote paint on
the ROM goes in at once (no draft), with the same ten-second watch.

If you change the code: `tools/install-hooks.sh` makes a pre-commit check that refuses
commits containing a word from your own `.private-words` (your domain, emails; that file
is never committed) or anything shaped like a secret.

## Viewers: your chat runs the corruption

While you stream, the people watching can corrupt the game: they type `!1` in your chat to
press the recipe's button 1. It's on the Workshop's **Viewers** page, off until you turn it on.

**With Twitch.** Type your channel's name, tick **Listen to Twitch chat**, and start a recipe
as usual. The app only reads the chat, so there is nothing to sign in to, and it can't
write there. **Copy Commands** copies one line with what everyone can type now, the recipe's buttons by
name: pin it in your chat.

| Typed | Does | Who, unless you change it |
|---|---|---|
| `!1` to `!9` | presses that button of the recipe | everyone |
| `!chaos 80` | sets **Chaos** | everyone |
| `!reroll` | **Re-roll** | everyone |
| `!strength 2 50` | sets the second rule's strength to 50% | moderators |
| `!rule 2 off` | turns the second rule off (or `on`) | moderators |
| `!normal` | back to normal, playing on from here | moderators |
| `!corrupt off` | corruption off (or `on`) | moderators |
| `!crashed` | **It Crashed**: goes back | moderators |

Under **Who May Do What** each can be for everyone, subscribers and VIPs, moderators, only you, or
nobody. Viewers can never paint, open files or change your recipes. Recipes with buttons (a rule
whose When is *I press a button*, or a function with a button) are the most fun here.

**How it's decided.** *One command after another* runs every command in turn, 5 seconds apart,
and a viewer waits 30 seconds before their next. *By vote*, commands are votes: the first
opens a round of 20 seconds, each viewer's last word counts, and the one with the most votes runs (a tie
goes to the one named first). In a vote the number alone is enough: `1`. What only
moderators may do runs at once, also during a vote. **Strength at most** is as far as viewers can
turn Chaos or a rule up. Your stream is some seconds behind the game, so leave time for it.

**Pause Viewers** stops it at once and forgets what waits. The panel's message line says who did
what (*Viewers: Ann pressed Swap*). Names aren't kept anywhere.

**With something else.** **Listen to another backend** connects to a program that passes viewers'
commands on: a bot, a Discord bridge, a page with buttons, channel point rewards. Give it the
program's address (`ws://127.0.0.1:9000` on this computer; anywhere else it must be `wss://`). It
gets an answer for every command, and what the buttons and votes are. How to write one is in
[the plan](./2026-12-28-viewers-plan.md#the-protocol-for-other-backends).

**Try it without a stream:** run `tools/viewers_backend.py`, tick **Listen to another backend**
with `ws://127.0.0.1:9000`, and type what viewers say: `Ann: !1`, `mod Bo: !normal`.

## Tips

- **Hover anything.** In the corruption panel, the Workshop and its editors, every button,
  field and list entry says what it does when you rest the pointer on it, down to each
  choice in an open list.
- **Keep Game on Top.** *View > Keep Game on Top* keeps the game window above other apps'
  windows, so you still see the game while you type in a terminal or a browser. The
  Workshop, the guide and dialogs stay above the game, so you can work in them as before.
  The choice is remembered between launches; pick it again to turn it off.
- **Number fields take only numbers.** An address or a byte's value is digits, or hex
  written `0x1A00` or `$1A00`; any other key does nothing. A number too big for the field
  becomes the biggest it takes when you leave it. Click a window's background (or press
  Tab) to finish typing in a field.
- **Sprites and colours often bounce back.** Most games repaint the sprite table and the
  palette every frame from their own copy in work RAM, so corrupting oam or cgram only
  flashes. Corrupt the copy instead: **Find Copies in WRAM** shows where it is.
- **Low work RAM crashes fast.** `0x0000-0x1FFF` holds the game's busiest variables and its
  stack.
- **Gentle first.** *Gentle WRAM noise* is the mild starter; for the wilder ones, turn
  **Chaos** down before pressing Corrupt and up from there.
- **Always new** is ticked and something great happens? Untick it and Save: the seed showing is the
  one that did it, also after Stop. Or press the star: a kept moment always plays the same.
- **Same seed, same chaos.** If something great happens, Save right away: with the start
  moment it plays out the same way again (as long as you press the same buttons).

## When nothing seems to happen

- **Is it on?** The Corrupt button reads *Stop* and the state bar reads *Corrupting* and counts changes.
- **Some memories bounce back.** Sprites and colours are often repainted every frame; see
  Tips.
- **Gentle recipes are gentle.** Turn **Strength, all rules** up, or a rule's **Strength**.
- **An aimed ROM rule needs a code map.** If the ROM line says nothing is known about
  its code yet, play the game a while first.
- **The game must be running.** A start waits for the next frame, so nothing happens while
  the game is paused.
