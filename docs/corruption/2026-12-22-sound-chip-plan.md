# The sound chip as a memory, and a desk to play it from (roadmap #93)

**Status (2026-12-22):** built by Mikael (with Claude), S1 to S6; see *How it went*. Left: listening. The sound half of the picture
chip (#88, `2026-12-15-picture-chip-plan.md`). Mikael asked for a thorough pass on how it is
to use, so the window is planned here as carefully as the engine.

## What it is

A ninth memory, **sound**: 41 one-byte settings between what the game tells the sound chip and
what you hear. 0 means "as the game said". A rule writes to it like to any memory, and what it
wrote holds until something writes again. So strength maps, *Only while*, buttons, Paint, kept
moments and Undo work on it from the start: the music goes out of tune while Mario is in the
air, and comes back when he lands.

## A second chip that listens

The picture lens (#88) swaps settings in while a frame is drawn and out again. Sound can't do
that: the sound CPU runs all the time, in between samples, and it can read back what each voice
is doing (`ENDX`, `ENVX`, `OUTX`). The chip also writes its echo into the sound CPU's own
memory, so a longer echo would overwrite the game's music.

So while any setting isn't 0, **a second copy of the sound chip runs beside the real one**. It
gets the same registers with the settings put on them, reads the same samples, and keeps its
echo in a buffer of its own. You hear the copy. The game keeps talking to the real chip, which
runs exactly as before, and nothing it can read ever differs. It is safe by construction, and
measured all the same.

- With every setting at 0 the second chip isn't running.
- A change fades over about 8 ms from one chip to the other, so turning it on or off doesn't click.
- A loaded state (a rollback, a moment) is noticed by the copy's sample counter no longer
  matching the real chip's; it then starts again from the real one. Frames nobody hears (#52's
  tests) leave the copy alone.
- Core changes: one pointer, `S9xCorruptSoundHook`, called before the chip runs and as each
  sample leaves it, and one `friend` line. Null in every other front end.

**Two kinds of setting.** Most change registers (pitch, instrument, echo). A few work on the
finished sound, as the picture lens moves finished lines: muffled, coarse, stutter, backwards.

**An instrument is always one the game has.** Asking the chip for sample number 173 usually
plays noise. *Instrument* steps through the game's own directory of samples and only stops at
entries that hold a real one, so a wrong instrument is a wrong *instrument*.

**It can't run away.** Echo that comes back louder than it left would grow to a roar. The
amount that comes back is kept below what the echo's filter would let grow, and only
the echo adds to the sound: noise, which is always at full swing, is turned down to match.

## The settings

Offsets are fixed: recipes name them. New ones go at the end. "Both ways" settings read as
signed: 255 is -1.

| # | Name | A value other than 0 |
|---|---|---|
| 0 | Whole sound: pitch | both ways, in eighths of a semitone |
| 1 | Whole sound: out of tune | each voice bent its own way, by up to that many sixteenths of a semitone |
| 2, 3 | Wobble: how far, speed | pitch swings by sixteenths of a semitone, speed in eighths of a beat a second (0: 5 a second) |
| 4 | Whole sound: quieter | 255 is silent |
| 5 | Left and right | 1 swapped, 2 the same in both, 3 only what differs between them |
| 6, 7 | Muffled, Thin | takes away the high, or the low, sounds |
| 8, 9 | Coarse: steps, speed | fewer bits, fewer samples a second |
| 10 | Robot | multiplies the sound by a tone, 8 Hz a step |
| 11 | Stutter | every other slice plays the one before again; 4 ms a step |
| 12 | Backwards | each slice is played backwards; 4 ms a step |
| 13–20 | Voice 1–8: pitch | both ways, as 0, for one voice |
| 21–28 | Voice 1–8: instrument | that many instruments further on in the game's own list |
| 29 | Voices silenced | a bit a voice |
| 30, 31 | Voices as noise, Noise: pitch | a bit a voice; 1 to 31 |
| 32 | Voices bent by the one before | a bit a voice (voice 1 has none before it) |
| 33 | Notes never let go | a bit a voice: its notes ring on until the next |
| 34, 35 | Notes: slow start, die away | 1 to 15; 1 to 31 |
| 36 | Echo on voices | flips a bit a voice |
| 37–40 | Echo: loudness, time, comes back, tone | time in 16 ms steps; tone 1 muffled, 2 thin, 3 hollow, 4 scrambled. *Loudness* gives a game without echo one |

**Tempo isn't here.** The game's own music program keeps time, on the sound CPU; changing it
would change the game.

## How it is to use

Three things are hard about sound: you can't see it, "voice 5" means nothing until you hear it,
and a number (value 24) says nothing about what it does.

**1. A Sound page in the Workshop: a mixing desk.** Change a setting and you hear it at once.
- **Voices:** one row for each of the eight: a meter that moves as it plays, which instrument
  it is playing, *On*, *Only* (hear it by itself: how you find out which voice is the bass),
  pitch, instrument.
- **Whole sound, Notes, Echo:** a slider per setting, with the value **in words** beside it
  ("3 semitones up", "after 240 ms"), never a bare number.
- **Every row can become a rule** (*Make a Rule…*): the rule editor opens with the place and
  sensible values filled in.
- **All Back** puts every setting back to the game's; an arrow beside a changed one puts back that.
- What you set belongs to the recipe, as paint does, and is kept with it. Undo works.
- **When you'd hear nothing it says so:** no game, paused, or the sound turned off in the app.
- Values a *rule* writes move the sliders, so you can watch a strength map work.

**2. The rule editor, for both chips.** Today the picture's 47 settings are one long list, with
*From*, *To*, *Shape* and *Bits* below it, which mean nothing for a named setting.
- *Area* reads *Setting* on the two chips, and the list has headings (Whole sound, Voices, …).
- With a setting picked, the address rows go away.
- *Random value* says what its lowest and highest do, in words, and for a both-ways setting
  goes below 0, so "a semitone down to a semitone up" can be written at all.

**3. Names that can't be mixed up.** `aram` was labelled *sound*; it becomes *sound RAM (songs,
samples)*, and the new one *sound (what you hear)*.

Not planned: a preset list. The settings are explained where they are.

## Tests

1. Unit (`sound_chip_test.cpp`): the table (no gaps, offsets as documented, words for every
   value of every setting), registers, the instrument list, the finished-sound settings, that
   echo can't grow.
2. Real core: a test ROM that plays notes and reads the chip back. With all settings random
   every frame, every save state is the same as without. A lens that changes nothing gives the
   same samples, bit for bit. A state saved with settings brings them back; unheard frames
   leave the sound alone.
3. `corrupt-smoke --sound`: on real games, whether the state ever differs, how much the sound
   did, what it costs a frame, and a WAV per setting to listen to.
4. Qt: the page and the editor, offscreen; the tour.

## Milestones

1. **S1** the settings and their arithmetic. 2. **S2** the second chip. 3. **S3** the numbers.
4. **S4** the Sound page. 5. **S5** the rule editor. 6. **S6** docs, docs page, clips.

## How it went

Built 2026-12-22.

**The game never notices, measured.** `corrupt-smoke <rom> <any recipe> 600 0 --sound 3`: 1,800 frames
of pseudo-play, then 600 played clean, with a second chip whose settings change nothing, and with
all 41 re-rolled every frame (three seeds). The game's state is hashed each frame.

| Game | Frames whose state differed | Samples a neutral second chip got wrong | A frame, without and with it | Instruments |
|---|---|---|---|---|
| Goof Troop | 0 of 1,800 | 0 of 639,746 | 0.35, 0.42 ms | 25 |
| Pocky & Rocky | 0 of 1,800 | 0 of 639,746 | 0.30, 0.37 ms | 31 |
| Fire Emblem 4 | 0 of 1,800 | 0 of 639,748 | 0.38, 0.44 ms | 29 |
| Final Fantasy VI | 0 of 1,800 | 0 of 639,748 | 0.47, 0.54 ms | 24 |
| Zelda | 0 of 1,800 | 0 of 639,746 | 0.32, 0.40 ms | 28 |
| Lufia II | 0 of 1,800 | 0 of 768,850 | 0.37, 0.45 ms | 54 |

With every setting changing, about 0.1 ms a frame.

**What the numbers and pictures changed**

- *Noise was three times as loud as the music.* It is turned down now (Goof Troop: 3,241 to 2,147,
  the music is 2,454).
- *Slow start made Goof Troop louder* (3,816): it drives its notes' loudness by hand, and the chip's
  own envelope threw that away. The level and the fall are carried over now (1,831).
- *The instrument list held junk*: 91 for Goof Troop. The directory has no length; reading past it
  took samples for entries. It ends where the first sound after it starts, and empty memory is no
  sound (25).
- *"As the game set it" beside 25 sliders hid the one you moved.* A setting at rest says nothing.
- *A pitch slider at rest looked half full.* It is filled from the middle.
- *The meters were invisible on the Mac while playing*, since the Workshop isn't the active window
  then.
- *The rule editor* had a gap under every short page and its summary could lie over the last row,
  for all memories; and a picked chip setting locked Memory. Fixed for all of them.

**What it doesn't do**

- **Nobody has listened yet.** The tests say that the sound changed, that the game didn't, that echoes
  die out and that nothing gets much louder; not whether it is any good.
- Tempo (the game's own program), and MSU-1 music.
- *Notes never let go* does nothing in a game that never ends its notes itself (Goof Troop).
- A state saved with settings starts the second chip over from the game's when loaded, so a kept
  moment's sound can differ in the first notes.
