# Still screens: ask the game before calling it frozen

**Status (2026-12-23):** built by Erik (with Claude). See *How it went*.

## What went wrong

The crash guard calls a picture frozen when it hasn't changed for 5 s while the player pressed
buttons three times. That is also what a text box, a pause screen or a results screen looks like to
a player pressing the wrong buttons. With corruption on, the game then jumped back and a rule was
re-rolled for nothing.

Measured with `corrupt-smoke <rom> <any recipe> 1800 0 --freezes 3 3 <dir>`: from three moments a
game, untouched play and play with random bytes in work RAM or the ROM, until the detector says
*frozen*. The truth is what happens next: the game is **dead** if its picture doesn't change in 20
more seconds, neither by itself nor for three other players who also press Start and Select.

| Game | Alarms on untouched play (9 runs) | What was on screen |
|---|---|---|
| Chrono Trigger | 9 | a text box |
| Lufia | 7 | a text box |
| Super Mario World | 3 | a paused level |
| Donkey Kong Country 2 | 3 | waits for Start |
| F-Zero | 1 | the results after a crash |
| Star Wing | 0 | |

Every alarm on untouched play was false. What the game does meanwhile doesn't tell the two apart: in
dead games work RAM often changes in every frame too, and the frame interrupt may be on.

## The design

- **Ask the game.** Before a frozen picture is taken for a crash, `ButtonProbe`
  (`corrupt/button_probe.h`) plays ahead, unseen: two frames without buttons for a picture to compare
  with, then each of the 12 buttons down for 4 frames and up for 4, then 24 frames for a slow answer.
  Any change of picture means the game is alive, and the probe stops there.
- **Start first, then A**, since pauses and text boxes are most of it. The button that worked last
  time goes first the next time: the same screen is asked about again after another 5 s.
- **In one go, between two frames**, not spread out like the ROM test (#52). A live screen answers in
  a few frames. A dead game costs all 122, once, right before the game jumps back anyway.
- **Corruption is off while it plays ahead**: the question is what the game does.
- **Only for a frozen picture, and only when there is something to blame.** A stopped CPU, a black
  screen and the rest are judged as before.
- **Everything is put back**: the state, the buttons held, the code map's marks. A kept moment isn't
  cut by it.
- **Paint's crash watch** (#66) asks the same way, so reading a text box after Apply Paint doesn't
  take the paint out.
- No setting: it only removes false alarms, and **It Crashed** still works on any screen.

## How it went

| | Alarms | Dead games | of them caught | Alive | of them let go |
|---|---|---|---|---|---|
| The moments it was built on (6 games) | 74 | 14 | 14 | 60 | 59 |
| New moments, later in the games, and Super Mario RPG | 46 | 23 | 23 | 23 | 23 |

- The one it didn't let go was a corrupted Mario that moved again by itself after 283 frames. It is
  rolled back, as before.
- The alarms repeat a handful of screens, so 83 false alarms are far fewer different situations.
- **Cost**, with nothing else running: 6 to 7 ms for a live screen (13 frames, Chrono Trigger), 58 to
  162 ms for a dead game.
- **Found on the way:** the first picture after a state is loaded can differ from the one before, so
  the picture to compare with has to come from the probe's own frames. The first version compared
  with the screen and called every dead game alive.
- **What it can't see:** a game whose pause menu still opens but where nothing else works counts as
  alive. That is a soft lock: the **It Soft Locked** button is for those.
