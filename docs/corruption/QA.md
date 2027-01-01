# Corruption tooling: manual QA

What headless tests can't check: the panel, the Workshop, the F7 key, and what corruption looks and sounds
like. The engine, recipe format, library and backup logic have unit tests, and
`corrupt-smoke` checks recipes inside the real core.

Use **a copy** of a ROM with battery save RAM (Final Fantasy VI, Fire Emblem, Zelda) in a
scratch folder. By default Snes9x writes the `.srm` next to the ROM.

## 0. The first ten minutes (start here)
Use a game you have never set up (a fresh library folder, so no recipes exist for it).
1. Follow **Start here** in the guide: open the game (**File > Open**), then **Corruption > Show Panel**.
   - [ ] While no recipe is loaded, the panel shows the **Start here** card.
2. In the **Recipe** list, pick **Starter: Gentle WRAM noise**.
   - [ ] It loads (no Load button), and the **Start here** card goes away.
3. Press **Corrupt (F7)** and play.
   - [ ] The button reads *Stop (F7)*, and things start going slightly wrong.
4. Press **Re-roll** (next to **Seed**).
   - [ ] The seed changes, and the glitches are different.
5. Press **Back to Normal**.
   - [ ] The game goes back to the moment you pressed Corrupt, with the ROM clean.
   - [ ] The state bar says *Not corrupting · back to normal*.
6. Click the **?** button at the top of the panel.
   - [ ] The guide opens.
7. Hover each button in the panel.
   - [ ] Every button shows a tooltip, and Corrupt names its key (F7). Back to Normal and Re-roll have no key.
8. **Corruption > Share Recipe…** (or the Workshop's **Recipe** page, **Share…**), and save the `.s9xrecipe` file.
   - [ ] One `.s9xrecipe` file is written.
9. In the Workshop's **Sharing** page, **Choose…** a different, empty library folder. Open the same game, then **Corruption > Import a Shared Recipe…** and pick the file.
   - [ ] The recipe lands in the Recipe list and loads, named like the original, or with a ` 2` after it if that name is taken.
10. Open the **Recipe** list and look at the starters.
   - [ ] All 15 are there: *Starter: Gentle WRAM noise*, *Low WRAM roulette*, *Music mangler*, *Palette drift*, *Sprite jitter*, *Stat swap on a button*, *Tile rot*, *Classic ROM sprinkle*, *Live ROM drip*, *ROM region shift*, *Branch flips*, *Operand nudge*, *Opcode swap*, *Pointer swap*, *Pointer roulette*.

## 1. Panel and library
1. `build/qt/snes9x-qt <copy>.sfc`, then **Corruption > Show Panel**.
2. Workshop > **Sharing** > **Library** > **Choose…** (an empty folder, or your clone of the shared library repo).
   - [ ] The panel shows `<TITLE> [xxxxxxxx]`, and the Sharing page shows *Library: <path>*.
   - [ ] The Recipe list holds only the starters (*Starter: …*), no recipes of your own.
3. Pick **Starter: Palette drift** in the Recipe list, then **Save** and give it a name.
   - [ ] The game's own copy shows up in the list and is selected; `recipes/<name>.json` exists under the game folder.
   - [ ] The game folder has a `.gitignore` with `save-backups/`.

## 2. Corruption runs
1. Choose the recipe in the **Recipe** list (it loads), then press **Corrupt (F7)**.
   - [ ] The button reads *Stop (F7)*. The state bar reads *Corrupting · 0:NN · N changes*, in blue; the rule table shows `drift` and *cgram 0x0000..0x01FF: add -2..2 x4, every 30 frames* (columns *Rule*, *What it does*, *Strength*), with no sideways scroll bar.
   - [ ] Colours visibly change. A game that refreshes its palette every frame shows short flashes.
2. Repeat with **Starter: Tile rot**.
   - [ ] Graphics decay within a few seconds.
3. Untick the rule's **On** box.
   - [ ] The changes made stop counting up.

## 3. The F7 key and the buttons
1. Open *Options > Shortcuts…* and look at the *Corruption:* rows.
   - [ ] Only one: *Corruption: Corrupt / Stop*, set to F7. No Back to Normal, Re-roll, Chaos, Mark Crash, Save Recipe or hotkey rows. Close the dialog.
2. Press **F7**.
   - [ ] The on-screen message says `Corruption ON … seed N`, and the panel's button reads *Stop (F7)*. Press again: `Corruption OFF`, and the button reads *Corrupt (F7)*. Shift+F7, F8 and F9 do nothing.
3. Load **Starter: Stat swap on a button** (its rule fires on a button press). In the Workshop's **Functions** page, keep a switch (a busy function, **Button 2**, **Keep in Recipe**) so the recipe has a rule button and a kept switch. **Save**.
   - [ ] The panel's **Buttons** section shows one named button for the rule (named after the rule) and one for the switch (named after what it does, e.g. *gravity off* if you named the function, otherwise its address).
   - [ ] A recipe with no buttons shows no **Buttons** section.
4. Press **F7** to corrupt, then press the rule's button a few times.
   - [ ] The changes made go up by one per press. The message line says what was pressed.
5. Press the switch's button.
   - [ ] The button stays lit and the function goes off. Press again: it goes dark and the function is back on.
6. Open the remote page (section 31, steps 1-2).
   - [ ] It shows the same named buttons; pressing one does the same as in the panel, and the toggle's lit state follows.
7. Check that the *When* box in the rule editor and the Functions page's combo say *When I press a button* and *No button / Button 1…9*.
   - [ ] No *hotkey* or *key N* wording anywhere in the app.

## 4. Save and reload a recipe
1. Workshop > **Recipe** > **Save As…** (or **Corruption > Save Recipe As…**) with the name `my test`.
   - [ ] `my-test.json` appears, with the current seed and the rule.
2. Edit `my-test.json` in a text editor (for example, `count` to 50), then Workshop > **Sharing** > **Look for New Recipes** and choose the recipe in the list again.
   - [ ] The change takes effect.
3. Break the JSON on purpose, then **Look for New Recipes** again.
   - [ ] It's listed as *(broken)*, and choosing it shows the error with its path.
4. Workshop > **Sharing** > **Open This Game's Folder**.
   - [ ] The game's library folder opens, with its `recipes` folder.
5. **New Recipe**, add a rule, then **Save** (the recipe has no file yet).
   - [ ] It asks for a name. Before saving, the list shows the recipe as *Untitled (not saved)*.

## 5. Save backups
1. Load the game.
   - [ ] The Workshop's **Safety** page, **Game Save Backups**, lists a row like *<date time> · when the game loaded*.
2. Play until the game saves (or use a recipe with an `sram` rule), and wait over a minute.
   - [ ] A new automatic backup row appears.
3. Select the *when the game loaded* row, then **Restore This Save…**.
   - [ ] It asks first. After you confirm, the game resets with the old save, and a row for the save as it was before the restore appears.
4. Quit.
   - [ ] A backup from closing exists on the next launch.

## 6. Sound
1. Pick **Starter: Music mangler**, press **Corrupt (F7)**, and wait a few changes (5 s each).
   - [ ] The music audibly glitches. It may also stop entirely; that's expected.

## 7. Crash guard
1. Pick **Starter: Low WRAM roulette** in a game you know, press **Corrupt (F7)**, and play. Open the Workshop's **Safety** page: make sure **Catch crashes and go back a few seconds** is ticked and **After a crash** says *Re-roll the guilty rule's dice*.
   - [ ] Within a minute or two, a crash is caught: the message *Crash caught: went back N s, re-rolled roulette* appears (hover it for the crash's cause), and the game continues from slightly earlier.
   - [ ] The panel's guard line says *Crash guard on · N crashes caught*, the Safety page says *N crashes caught. Last: …*, and the rule's *Crashes* column goes up too. With no crashes it says *Crash guard on · no crashes yet*.
   - [ ] After a few crashes it says *It has learned N dangerous spots (rules can avoid them).*
   - [ ] `journal.<you>.jsonl` in the game's library folder has a `crash` line, and a `recovered` line after about 10 calm seconds.
2. Set **After a crash** to *Turn the guilty rule off* and wait for a crash.
   - [ ] The rule's **On** box unticks itself.
3. Try the other choices of **After a crash**: *Whatever the recipe says*, *Skip the guilty rule's last changes*, *Halve the guilty rule's strength*, *Re-roll twice, then halve, then turn off*.
   - [ ] Each one does what its name says on the next crash.
4. Open a text box or menu and leave it alone for 10+ s with a rule active.
   - [ ] No rollback.
5. Press **It Crashed** in the panel (and **It Crashed: Go Back** on the Safety page).
   - [ ] It rolls back about 2 s.
6. Untick **Catch crashes and go back a few seconds**.
   - [ ] Crashes are no longer caught.
7. Fast-forward (Tab) with a rule active.
   - [ ] No false "frozen picture" rollbacks.

## 8. Rule editor
1. Choose any recipe, press **Corrupt (F7)**. In the panel, double-click a rule.
   - [ ] The rule editor opens. In the Workshop's **Recipe** page, selecting a rule makes the pencil, copy and bin buttons (edit, duplicate, remove) clickable.
2. Workshop > **Recipe** > **Add Rule…**, then **OK** with the defaults.
   - [ ] A `new rule` row appears and is selected; **Save** becomes enabled, and the state bar's time keeps counting (no restart).
3. Edit that rule: set **Memory** to `cgram (palette)`, **From** `0` **to** `0x1FF`, *What* `Add / subtract` −8..8, *When* every 10 frames.
   - [ ] The summary line under the form updates as you type.
   - [ ] Colours start changing within a second; any other rule carries on as before.
4. In the editor, set **to** to `0x300`.
   - [ ] **OK** greys out and a red line says cgram is only `0x200` bytes. Set it back.
5. Duplicate the rule (copy button), then remove the copy (bin button).
   - [ ] Remove asks first; the table is back to how it was.
6. **Save**.
   - [ ] **Save** is disabled again, and the recipe's JSON file has the new rule.
7. Edit something, then choose another recipe in the **Recipe** list.
   - [ ] It asks before discarding the changes. **No** keeps them.
8. **New Recipe**, **Add Rule…**, then **Save As…** `scratch` (Recipe page).
   - [ ] `scratch.json` appears in the recipe list, and **Save** works on it afterwards.
9. If the game has a `regions.json` (add one by hand; see README), open the editor.
   - [ ] **Region** lists the names; picking one fills the range and greys it out, and the saved JSON uses the name.

## 9. Strength, per rule and for all rules
1. Pick **Starter: Tile rot** (or any visible recipe), press **Corrupt (F7)**, and drag **Strength, all rules** down to 20 %.
   - [ ] The effect slows down right away, and **Save** becomes enabled.
2. Drag it to 0 %.
   - [ ] The changes made stop counting up. Back to 100 %: they resume, and the state bar's time never resets.
3. With two rules, drag one rule's **Strength** slider to 0 %.
   - [ ] Only that rule goes quiet.
4. Drag **Strength, all rules** in steps, and hover a rule's slider after each.
   - [ ] Its tooltip follows, e.g. *At 40% (100% × 40% for all rules): …*.
5. Pick **Starter: Music mangler** (one byte each time), set its rule to 20 %, and listen for a minute.
   - [ ] Glitches come noticeably less often than at 100 %.
6. Set **After a crash** to *Halve the guilty rule's strength* and play **Starter: Low WRAM roulette** until a crash is caught.
   - [ ] The guilty rule's slider drops to half.
7. **Save**, then choose the recipe in the **Recipe** list again.
   - [ ] **Strength, all rules** and the rule sliders come back where they were.

## 10. Where each run starts
1. Make sure **Remember where each run starts** is ticked. Choose a recipe, play to a memorable spot, and press **Corrupt (F7)**.
   - [ ] The note under the buttons says *This run starts from a new moment: Save keeps it, so the run can be replayed.*, and **Save** is enabled.
2. Play for 20 seconds with a visible recipe (Tile rot, Palette drift), then **Save**.
   - [ ] `recipes/<name>.anchor.frz` appears next to the JSON, and the JSON has `"anchor_state"`.
3. Walk somewhere else, then choose the same recipe in the **Recipe** list again.
   - [ ] The game jumps back to the spot from step 1 and the run starts; the message line says *Starting from its saved moment*.
   - [ ] Without touching the controller, the corruption looks the same as the first time (same tiles or colours at the same times).
4. **Re-roll**.
   - [ ] The start-moment note shows again.
5. Pause the game (P) and press **Corrupt (F7)** off and on.
   - [ ] The state bar says *Starting…* until you unpause.
6. Untick **Remember where each run starts** and choose the recipe again.
   - [ ] The game does not jump; the recipe starts where you are.
7. **Save As…** (Recipe page) a recipe that started from its moment, under a new name.
   - [ ] The new name gets its own `.anchor.frz`, and loading it jumps to the same spot.

## 11. Reboots
1. Press **Reset** (Ctrl+R) with a recipe on.
   - [ ] No rollback: a reset from Snes9x is not a crash.
2. Play **Starter: Low WRAM roulette** (**After a crash**: *Re-roll the guilty rule's dice*) in Pocky & Rocky or another action game for a few minutes.
   - [ ] If the game drops back to its title screen or boot logos, the message says `Crash caught (the game rebooted itself)` and play continues from just before.
3. In a game with a soft-reset combo (often L+R+Start+Select), press it with corruption off.
   - [ ] The game resets normally; nothing is rolled back.

## 12. Memory viewer
1. In the middle of gameplay, press **Workshop** in the panel and choose the **Memory** page.
   - [ ] The page shows WRAM as pixels (UX-11), with the dropdowns **Memory**, **Show as** and **Colour by**; some areas glow orange and keep changing, others stay plain.
   - [ ] Set **Show as** to **Hex**: the strip on the right shows where the busy areas are; clicking it jumps there.
2. Pause the game (P), wait, then unpause and stand still.
   - [ ] While paused the picture holds still; after unpausing, areas that stopped changing fade over about five seconds.
3. Pick **Starter: Gentle WRAM noise**, press **Corrupt (F7)**, and set **Colour by** to **Hits**.
   - [ ] A legend line under the view explains the colours.
   - [ ] Purple bytes appear scattered above `0x2000` as the recipe fires; **Clear Hits** (shown only with Hits) clears them.
4. Press **Find Copies in WRAM**.
   - [ ] The list shows at least one `oam` or `cgram` copy in WRAM (most games have both). Clicking one selects it.
5. With a palette copy selected, **+ Rule** (under **Areas**) > *Add / subtract*, −2..2, every 30 frames, count 4, **OK**.
   - [ ] The rule appears in the panel and the Recipe page, and colours drift and stay changed, unlike the **Palette drift** starter.
6. Switch **Memory** to **vram**, type `0x4000` in **Go to** and press Enter.
   - [ ] The view jumps to row `0x04000`.
7. Close the Workshop (or switch to another page).
   - [ ] The game runs as before (it stops watching when the Memory page isn't shown).
8. Look at the **Colour by** list for wram, then for rom.
   - [ ] Reads and Writes are offered only for wram; Code, Data, DMA and Changes only for rom.
   - [ ] Right after opening the page (wram, before switching memory) the list already leaves the ROM's out (UX-10). With the list closed and the box focused, the arrow keys and the mouse wheel never land on one that isn't offered.
9. On rom, scroll to the middle and press **Select All** (or Cmd+A) (UX-11).
   - [ ] The line under the view says the whole ROM is selected, first byte to last, and the view stays where it was.
10. Leave **Show as** on **Tiles**, quit the app, start it again and open the Memory page.
   - [ ] It opens in Tiles. Set it back to **Pixels**.

## 13. Named areas (now: Areas, section 60)
The **Named areas** list and its buttons are gone: the game's named areas are in the Memory page's **Areas** list, marked with a bookmark. Section 60 tests them.

## 14. Memory map
1. In the Workshop's **Memory** page, look at the **What's where** list on the left with **wram** chosen.
   - [ ] One line per area, like *Name · 0x0000..0x1FFF*: *Busiest variables (direct page)*, *Stack and system (crashes fast)*, *Game data (bank $7E)* and *Big buffers (bank $7F)*; hovering shows what each is.
2. Switch **Memory** to **vram** during gameplay.
   - [ ] Italic lines appear: BG tiles and tile maps for the current mode, and two sprite tile tables. Clicking one selects it in the grid.
3. Make a rule from **BG1 tiles** (click it, then **+ Rule** > *Random value*, every 30 frames, count 4).
   - [ ] Background graphics get garbled, sprites don't.
4. Walk into another area or open a menu that changes the screen.
   - [ ] If the game moves its layers, the italic lines update.
5. Switch **Memory** to **aram**.
   - [ ] **Echo buffer** and **Sample directory** appear. A rule on the echo buffer makes the sound smear or crackle, not crash.

## 15. Pixel view
1. In the Workshop's **Memory** page during gameplay, set **Memory** to **wram**, **Show as** to **Pixels**, and **Colour by** to **Plain**.
   - [ ] All of WRAM fits in the window: black and white bands, coloured stripes and noisy areas, with addresses down the left.
   - [ ] The colours are easy to tell apart and nothing looks blurry or smeared.
2. Hover a few dots.
   - [ ] The bottom row shows the address and value, and the value matches the same byte in **Hex**.
3. Click **+** a few times, then Ctrl+wheel over one spot.
   - [ ] The dots get bigger, rows get shorter, and the spot under the mouse stays under the mouse. **−** stops at 1×, **+** at 16×.
4. Set **Colour by** to **Activity**.
   - [ ] The memory turns grey and the busy bytes glow orange; they flicker as the game runs.
5. Drag across a band, then switch to **Hex** and back.
   - [ ] The same range is selected in both, and each view shows it. The line under the view and the first line of **Areas** say that range.
6. Click areas in **What's where**, then a found copy (Find Copies in WRAM).
   - [ ] Each is selected in the pixel view, with a blue bar beside its rows.
7. Switch **Memory** to **vram**, **cgram** and **oam** at a few zooms.
   - [ ] VRAM shows tile patterns; cgram comes out 32 bytes a row (one palette each), oam too.
8. Run a recipe with **Colour by: Hits**.
   - [ ] The recipe's writes show as purple dots on grey.
9. Switch **Memory** to **vram** and set **Row** to 64, then 66, then step back to 64 with the arrows.
   - [ ] At 64 the tile map areas (see What's where) look like upright blocky pictures; at 66 they lean. Each arrow click moves one byte.
   - [ ] Type 300 at 8×: rows scroll sideways, the addresses stay on the left, and clicking a dot still selects the right byte (check in **Hex**).
   - [ ] Switch **Memory** to **wram**: it's still on Auto. Back to **vram**: 64 again.
10. Resize the window and scroll with the plain wheel.
   - [ ] On Auto, rows reflow to the new width, the view stays near the same place, and the plain wheel scrolls without zooming.

## 16. Tile view
1. During gameplay, open the Workshop's **Memory** page, set **Memory** to **vram** and **Show as** to **Tiles**, and click **BG1 tiles** in What's where.
   - [ ] Real graphics appear: pieces of the background you see on screen, in the right colours. The format and palette boxes changed to match.
2. Click **Sprite tiles, first table**.
   - [ ] The characters' sprite pieces appear in their colours (palette 8 or nearby). Step the palette with the arrows: the colours change row by row; **Grey** shows plain greys.
3. Try **16** and **32 per row**, and zoom in and out (buttons and Ctrl+wheel).
   - [ ] Multi-tile sprites and font letters come out whole at some width; the zoom stays sharp, with faint lines between tiles from 3×.
4. Drag across a few sprite tiles.
   - [ ] They get a blue-and-white outline. Switch to **Hex**: the same bytes are selected, a whole number of tiles.
5. **+ Rule** > *Random value*: every 30 frames, count 4. Run it.
   - [ ] Just that character's graphics get garbled, live in the tile view too (set **Colour by** to **Hits** to see where).
6. Make a rule on **cgram** (palette drift) and watch the tile view.
   - [ ] The tiles change colour within a fraction of a second.
7. Hover a tile.
   - [ ] The bottom row shows its number and address.
8. Set **Memory** to **wram** in Tiles mode, 4 bpp, and scroll through.
   - [ ] Mostly noise, but some games show unpacked graphics somewhere; nothing slows down.

## 17. Crash map
1. Load a game, pick **Starter: Low WRAM roulette** (**After a crash**: *Re-roll the guilty rule's dice*), and press **Corrupt (F7)**. Play for 5 minutes.
   - [ ] Crashes get caught as before. The crash status adds *It has learned N dangerous spots (rules can avoid them).*
2. Open the library folder for the game.
   - [ ] There's a `crashmap.<you>.json` with lines like `"0x0320": [3, 1]`, sorted by address.
3. Open the Workshop's **Memory** page on **wram** with **Colour by: Danger**, in Hex, Pixels and Tiles.
   - [ ] Red marks where crashes happened, brighter where they happened more than once. Everything else is plain.
4. Edit the roulette rule and tick **Avoid dangerous bytes**. Its summary ends with "avoiding danger".
   - [ ] Over the next few minutes it crashes less than before (this is noisy; it's fine if it's only a little).
5. Close and reopen the game.
   - [ ] The Danger colouring and the panel's dangerous-spots count come back (the file was saved on close).
6. Copy the file to `crashmap.erik.json` in the same folder and reload the game.
   - [ ] The red gets stronger: both files count.

## 18. Crash counts in the viewer
1. Play a few minutes of **Starter: Low WRAM roulette** with the guard on, then open the Workshop's **Memory** page on **wram** in **Pixels**.
2. Set **Colour by** to **Crashes**.
   - [ ] Gold where crashes were blamed, brighter where there were more. Blocks that were only ever calm stay grey.
3. Hover a gold dot.
   - [ ] The line under the view adds `block 0x…: N crashes, M calm, danger 0.xx`, and `, hot` on hot blocks. Bytes the map knows nothing about show only the address and value.
4. If the panel says it has learned dangerous spots, switch **Colour by** to **Danger** and then **Crashes**.
   - [ ] A red tick sits in the address gutter beside each row with a hot block, at 1×. From 4× zoom up, hot blocks also get a white outline.
   - [ ] Activity, Hits and Plain show no ticks or outlines.

## 19. The game's reads and writes (WRAM)
1. Load a game and play to somewhere with sprites moving. Open the Workshop's **Memory** page on **wram**, **Pixels**.
2. Set **Colour by** to **Reads**.
   - [ ] Blue runs appear and change as you play. The sprite table copy (find it with **Find Copies in WRAM**) is solid blue: the game sends it to the PPU every frame.
3. Hover a blue dot.
   - [ ] `read N, written M a frame` after the value. A grey byte shows `read 0, written 0 a frame`.
4. Set **Colour by** to **Writes**.
   - [ ] Green where the game writes; the stack and the direct page are among the brightest.
5. Switch **Memory** to **vram**.
   - [ ] Reads and Writes are no longer offered in **Colour by**, and the hover has no read/written part.
6. Close the Workshop and play on.
   - [ ] No slowdown with the Memory page closed (the counting stops) or open.

## 20. ROM corruption
1. Load FF6 (a copy). Pick **Starter: Classic ROM sprinkle** and press **Corrupt (F7)**.
   - [ ] The game restarts from its boot. The panel's ROM line says about *ROM: 40 bytes changed*, and the Workshop's **ROM** page says *40 bytes changed, N of them used by the game so far.*
   - [ ] Edit the rule to **Bytes each time** 3000 and press Corrupt off and on: the game restarts again, visibly broken (garbled text, graphics or music).
2. **Re-roll** a few times.
   - [ ] Each re-roll (**Re-roll**) restarts the game with a different corruption. The same seed (type it back into the seed field and press Enter) gives the same one.
3. Press **Corrupt (F7)** to turn it off.
   - [ ] The game keeps running corrupted; the ROM page still counts the changes. **Restore Clean ROM** (ROM page, or **Corruption > The ROM…**) makes it say *Clean: nothing has changed the game itself.*
4. Pick **Starter: Live ROM drip**, press **Corrupt (F7)** and play for two minutes.
   - [ ] No restart. The ROM page's byte count grows by about 2 bytes every 10 s.
5. Open the Workshop's **Memory** page on **rom**, in Pixels with **Colour by: Hits**.
   - [ ] The changed bytes light up. Scrolling through 6 MB stays smooth.
6. With a classic recipe on, **Export ROM…** (ROM page, or **Corruption > The ROM…**) and open the file in another emulator.
   - [ ] It boots with the same corruption, without a checksum warning.
7. Make a live rule that's sure to crash (a small range in the game's code, *Random value*, every 60 frames, **Bytes each time** 50) with the guard on.
   - [ ] Crashes are caught and rolled back, and the game keeps running: the ROM bytes from after the checkpoint are put back.
8. Press **Back to Normal**.
   - [ ] The ROM page says *Clean: nothing has changed the game itself.*

## 21. Editing memory like a picture
1. Load FF6, open the Workshop's **Memory** page on **rom**, **Show as: Pixels**, and set the row width until something lines up (graphics show as tiles at 16, 32 or 64).
2. Drag a rectangle.
   - [ ] It's outlined and stays put when you scroll. The line below says its size, corner and row width, and it's listed first under **Areas** with its name open.
3. **+ Rule** > **Shift the whole area**, right by 1, and **Once, when the run starts**. OK, then press **Corrupt (F7)**.
   - [ ] The game restarts, and on the Memory page the rectangle's contents have moved one dot to the right.
4. Try **Flip**, **Levels → Posterize**, **Filter → Blur** and **Stamp** the same way.
   - [ ] Each changes only the rectangle; the rule's summary says what it does.
5. Press **Select All**, switch on **Paint Mode**, **Value** 0x00, brush 4, and scribble over part of the ROM. Alt-click a dot.
   - [ ] The dots turn black as you drag; Alt-click puts that dot's value in the value box. The ROM page says *N bytes painted* (in *N survivors · N pinned · N bytes painted*).
6. **Save** the recipe, press **Corrupt (F7)** off and on.
   - [ ] The paint is still there after the restart (it's in the recipe as patches). **Clear Paint** (ROM page) empties the count; the next start is clean.
7. Select a rectangle, **Picture ▾ > Export PNG…**, open it in an image editor, draw on it, save it (same size, greyscale), and **Picture ▾ > Import PNG…**.
   - [ ] The drawing appears on the Memory page and counts as painted bytes.

## 22. The code map
1. Load FF6 and let the intro play for a minute (or play a bit). Open the Workshop's **Memory** page on **rom** in **Pixels**, row width 256.
2. Set **Colour by** to **Code**.
   - [ ] Within a second, teal shows where the game's code is (FF6: the first 48 KB, bank `$C0`), opcodes brighter than operands. Everything else is dark grey.
3. Hover a teal dot.
   - [ ] The line below shows its CPU address, bytes, instruction and kind, e.g. `$C0:0053  22 06 00 C3 JSL $C30006 (jump)`. A dark dot shows only address and value.
4. Set **Colour by** to **Data**, then **DMA**.
   - [ ] Pink lines where the game reads tables; yellow-green where it copies graphics. Hover says `read as data` / `copied by DMA`.
5. Play on for a while; watch the ROM page.
   - [ ] *Known so far: N bytes of code, N of data, N of graphics (it learns as you play).* grows as you reach new places.
6. Close the game (or quit), then load it again.
   - [ ] The library's game folder has `codemap.<your name>.bin`, and the Code, Data and DMA colouring show what you saw last time straight away.
7. Copy someone else's `codemap.*.bin` into the folder (or rename yours to `codemap.erik.bin` and play a new area), and load the game.
   - [ ] Both maps show together.
8. Does the game run noticeably slower than before? (It should cost about 5%.)

## 23. Blame by execution
1. Load FF6 with a library set. Make a recipe with one rule: **Memory** rom, range `0x0`-`0xFFFF`, *Random value* 0-255, **When**: once, when the run starts, **Bytes each time** 300. Press **Corrupt (F7)** (the console restarts from the corrupted ROM).
2. Open the Workshop's **Memory** page on **rom**, **Pixels**, **Colour by: Changes**.
   - [ ] 300 orange dots in the first 64 KB; dim ones the game hasn't used, bright ones it has. Hovering says `changed from 0x…, used in N frames` or `not used yet`.
   - [ ] The ROM page says *300 bytes changed, N of them used by the game so far.*, and N grows as you play.
3. Play until it crashes (or let the intro run).
   - [ ] The message says something like `back 1.0 s, reverted 3 ROM bytes`, not `re-roll sprinkle`, and the game plays on.
   - [ ] The changed count dropped by only that many; the other orange dots are still there.
4. Keep going for a few minutes.
   - [ ] It doesn't give up and switch corruption off the way classic runs used to after a few crashes in a row (it still can, on a stubborn one).
5. Open the journal (`journal.<you>.jsonl` in the game's library folder).
   - [ ] Crash lines have `rom_action` and `rom_bytes` with the offsets.
6. Set **Colour by** to **Crashes** on the ROM.
   - [ ] The blocks of the reverted bytes show up.
7. Add `"rom_policy": "reroll"` to the recipe file and load it again; crash it again.
   - [ ] The message says `re-rolled N ROM bytes`, and those dots stay orange (a new value) instead of disappearing.

## 24. Code-aware corruption
1. Load FF6 and play (or let the intro run) for a few minutes, so the code map knows some code. Open the Workshop's **Memory** page on **rom** with **Colour by: Code** to see it.
2. Pick **Starter: Branch flips** and press **Corrupt (F7)** (the console restarts).
   - [ ] **Colour by: Changes** shows about 20 orange dots, all on teal (code) bytes. Hovering one shows a `BEQ`/`BNE`-style branch.
   - [ ] The game plays on, and something behaves oddly sooner or later.
3. Pick **Starter: Opcode swap**. Open its rule in the editor.
   - [ ] **What** says *Swap opcodes*, **Aim** has *All but these instructions* with `stack` and `width` ticked, and the choice of bytes is greyed out (code ops always aim at opcodes).
4. Make a rule on **rom**, range `0x0`-`0xFFFF`, *Add / subtract* -2..2, every 600 frames, **Bytes each time** 2, **Bytes: Operands** (under Aim), **Only these instructions**: `arith`, `compare`.
   - [ ] The summary line ends `operands of arith, compare`. OK is greyed out if you tick nothing under *Only*.
   - [ ] While it runs, every new orange dot is on a lighter-teal (operand) byte, never on a bright opcode.
5. Switch the rule's **Memory** to **wram**.
   - [ ] The **Aim** section disappears (it's hidden, not greyed), and nothing about the ROM is left on the form (UX-4).
6. Load a game you've never played (no code map), choose a recipe with an aimed rule, and press **Corrupt (F7)**.
   - [ ] It changes nothing: nothing is known to aim at yet.

## 25. Survivors and pins
1. Load FF6 (with a code map, see section 24) and **Starter: Branch flips**. Press **Corrupt (F7)** and play for a couple of minutes.
   - [ ] The ROM page grows *N survivors* (in *N survivors · N pinned · N bytes painted*).
2. On the ROM page, look at **Survivors and pins**.
   - [ ] A list of changes with where (`$C0:5AD7`), what (`D0 → F0`), the instruction before and after (`BNE … → BEQ …`) and how many frames it was used. Data changes say `data`.
   - [ ] With nothing yet, it says so instead of showing an empty table.
3. Select one or two, type a note, **Pin Selected**.
   - [ ] They move to **Pinned in this recipe** with your note; the ROM page says *2 pinned*; **Save** becomes enabled.
4. **Save** the recipe, press **Corrupt (F7)** to turn it off, untick the rule's **On** box, and press Corrupt again.
   - [ ] The console restarts, and **Colour by: Changes** shows just the pinned bytes, orange.
5. Make the game crash some other way (a ROM rule or **It Crashed: Go Back**).
   - [ ] The pinned bytes are never what gets reverted.
6. Select a pin, **Unpin Selected**, save.
   - [ ] It's gone from the list and the recipe file.
7. Open the recipe file in a text editor.
   - [ ] `"pins"` lists offset, value, `was` and the note. Change a `was` to a wrong value and load it: the panel says a pin was left out (made on another version).

## 26. Jump tables and pointer swaps
1. Load Goof Troop (or any game) and let it play for a couple of minutes, ideally through a few different scenes.
   - [ ] The ROM page says *N jump tables found, N with entries to swap*, and the numbers grow as new scenes show up.
2. Open the Workshop's **Memory** page on **rom**, **Colour by: Jumps**.
   - [ ] Blue marks: short runs of strong blue (entries the game used), lighter blue next to some (likely ones), and single marks at the instructions that jump.
   - [ ] Hovering a strong one says *entry N of M in a jump table for the `JMP ($xxxx,X)` at `$xx:xxxx`: goes to `$xx:xxxx`, jumped through N times*. A light one says *likely*. Hovering the instruction says it jumps through a table.
3. Pick **Starter: Pointer swap** and press **Corrupt (F7)** (the console restarts).
   - [ ] **Colour by: Changes** shows a few orange pairs of bytes, all on blue entries.
   - [ ] The game keeps running, and sooner or later something does the wrong thing (another behaviour, another screen, a step out of order) rather than crashing.
4. Press **Corrupt (F7)** a few more times with **Re-roll** between.
   - [ ] Most runs keep playing. Note the games and seeds that crash, and the ones that do something good.
5. Pick **Starter: Pointer roulette**, press **Corrupt (F7)**, then press **button 1** in the panel's **Buttons** a few times while the game runs.
   - [ ] Each press adds orange marks (two entries each, both ways) and the game changes live. **Back to Normal** puts them all back.
6. Open a pointer swap rule in the editor.
   - [ ] **What** says *Swap pointers in jump tables (ROM)* with its two checkboxes; there's no **Aim** section; **How Much** says *Entries each time* and *Which entries*.
7. Load a game you've never played (no jump tables yet) and press **Corrupt (F7)** with **Pointer swap**.
   - [ ] It changes nothing: nothing is known to swap yet.
8. Look in the game's library folder.
   - [ ] There's a `jumps.<you>.json` next to `codemap.<you>.bin`, one jump a line.

## 27. Live heat
1. Load a game, play, and open the Workshop's **Memory** page on **rom**, **Show as: Pixels**, **Colour by: Live**.
   - [ ] Yellow streaks flicker where the game is running code and reading tables, and fade over about three seconds when they stop.
   - [ ] Changing scene (a menu, a battle, a new area) moves the yellow somewhere else.
   - [ ] Hovering a yellow byte says *in use right now* (or *used in the last second or two*).
2. Switch the Memory page to **wram** and back to **rom** after a while.
   - [ ] It doesn't flash everything that ran meanwhile: only what runs from now on lights up.
3. With a ROM recipe running (say **Starter: Branch flips**), compare **Changes** and **Live**.
   - [ ] Changed bytes the game is using right now glow in **Live** too.
4. The game runs as smoothly with the Memory page on **Live** as on **Code**.

## 28. Instant revert
1. Load Goof Troop (or any game) and play for a couple of minutes, so the code map knows its code.
2. Pick **Starter: Code drip** and press **Corrupt (F7)**. Play on.
   - [ ] Now and then the message line says *Caught a bad jump: reverted 1 ROM byte*; hovering it shows *Caught at $xx:xxxx (jumped into the middle of an instruction): reverted 1 ROM byte and played the frame again*, and the on-screen message says *caught a bad jump*.
   - [ ] When that happens the game doesn't visibly stop or jump back: at most a one-frame hitch.
   - [ ] The ROM page counts *N bad jumps put back at once*.
   - [ ] Crashes the guard catches (*Crash caught … back 1.5 s*) are rarer than before; some still happen (slow damage).
3. Open the Workshop's **Memory** page on **rom**, **Colour by: Changes**.
   - [ ] Orange bytes stay where the game keeps running them; the ones caught are gone.
4. On the Safety page, untick **Undo a ROM change the moment it derails the game**, and play.
   - [ ] No more *Caught at*; the same kind of changes now end in crashes the guard catches and rolls back.
5. Load a save state (File > Load State) while **Code drip** is running.
   - [ ] The game continues from the loaded state; nothing jumps back to before it.
6. Look at the crash journal (`journal.<you>.jsonl` in the library).
   - [ ] Instant reverts are lines with `"event":"instant_revert"`, the kind of landing in `signal` and the bytes in `rom_bytes`.

## 29. Test before applying
Plan: `2026-12-21-spread-test-plan.md`.

1. Load Goof Troop (or any game) and play for a couple of minutes, so the code map knows its code.
2. Pick **Starter: Code drip** and press **Corrupt (F7)**. Play on for a few minutes, with music on.
   - [ ] No pauses and no stutter, in picture or sound, when the rule fires (every two seconds). The future is never shown or heard.
   - [ ] Now and then the message line says *Tested ahead: drip would crash, so it picked again*; rarely *Tested ahead: drip would crash every time, so it's skipped this time* (hover for the full story).
   - [ ] The ROM page counts *N changes tested first (N re-rolled, N skipped)*.
   - [ ] The line under **Test ROM changes before they reach the game** (Safety page) says *1 change is being tested now* most of the time.
   - [ ] Fewer *Caught at* lines than in section 28, though not none (changes the game uses only later aren't tried).
3. Open the Workshop's **Memory** page on **rom**, **Colour by: Live**.
   - [ ] Nothing lights up from the test runs (only what the game really runs).
4. While **Code drip** runs, press a button-driven recipe's button (say **Starter: Pointer roulette**, **button 1**).
   - [ ] Each press still does its swap, about a third of a second later: the press isn't lost to the test.
5. Edit that rule: **Test before it lands**: **Never**. Press the button again.
   - [ ] The swap now happens at once. The Safety page's line says how many of the recipe's ROM rules are tested (or *None of this recipe's ROM rules is tested*, when all say Never).
   - [ ] The line at the bottom of the rule editor ends *never tested first*, and hovering the box and each choice explains it.
6. In the rule editor, choose another **Memory** than rom, then rom with **Once, when the run starts (classic ROM)**.
   - [ ] **Test before it lands** is grey both times, and hovering it says why.
7. Save **Code drip** as a recipe, add `"test_first": 0` to its file, load it again and play.
   - [ ] No *Tested ahead* lines; the Safety page says *This recipe turns it off*. With the rule on **Always** they come back.
8. Untick **Test ROM changes before they reach the game**.
   - [ ] No *Tested ahead* lines, whatever the rule says; its changes land at once.
9. Tick it again. On the Safety page, set **Look ahead** to 0.5 with **Code drip** running.
   - [ ] Changes land almost at once, the line above it says so (*about 0.17 s*), and the run doesn't restart.
   - [ ] **Save** and load the recipe: it still says 0.5. Another recipe says 1. Unticking the switch greys the field.
10. Load a save state, rewind if you use it, keep a moment, and fast-forward while **Code drip** runs.
   - [ ] Nothing odd: no frozen picture, no sound glitches. The kept moment plays back the same.
11. Press **It Crashed** a second or two after a change landed.
   - [ ] The game goes back, and what lands next is not the same change again (Workshop > ROM lists them).

## 30. Test at first use (removed)
Removed on 2026-11-01: it didn't pay off (see FEATURES.md, *Tried and removed*). Nothing to check.
   - [ ] **Test ROM changes before they reach the game** (Safety page) has no *Tested at first use* lines and the ROM page no *at first use* count.

## 31. Remote control from a browser
1. Load a game, pick a recipe with a button rule (say **Starter: Pointer roulette**). In the Workshop's **Sharing** page, **Remote Control**, tick **Allow remote control from a browser**.
   - [ ] The line under it says *Listening on this computer, port 8095. Nobody connected.*
2. **Copy Link** (Public address empty) and open it in a browser on this computer.
   - [ ] The page shows the game and recipe; the address bar no longer shows the key.
   - [ ] The Sharing page says *Connected: this computer*, and the message line *Remote: this computer connected*.
3. On the page: **Corrupt**, move **Chaos**, press button **1**, turn a rule off and on, **Re-roll**.
   - [ ] Each one happens in the app at once, and the panel's message line says what the remote did.
   - [ ] Changes made in the panel show up on the page within a second.
3b. On the page, pick **Code drip** under *Starter recipe* and **Load**.
   - [ ] It asks first if a recipe is already loaded; then the app's panel shows Code drip and its rule, and the page lists the rule.
4. Memory: WRAM, tick **Paint**, value `FF`, tap the picture.
   - [ ] The byte changes (in the app's Memory page too); the message line says *painted 1 byte of wram with 0xFF*.
5. **New Key** on the Sharing page.
   - [ ] The page goes offline, then says the key is old. Opening a freshly copied link works again.
6. Through the tunnel, from a phone on mobile data, with **Public address** set:
   - [ ] The access gate asks for an email login first; after it, the page works as on this computer, and the Sharing page names the email that connected.
   - [ ] Opening the bare address without logging in shows only the gate, never the page.
7. Untick **Allow remote control**.
   - [ ] The page goes offline; nothing listens on port 8095 (`nc -z 127.0.0.1 8095` fails).

## 32. Proven blame (removed)
Removed on 2026-11-01: it didn't pay off (see FEATURES.md, *Tried and removed*).
   - [ ] The Safety page has no *Replay a crash that comes back to find its cause* switch, and no catch says *found by replaying it*.

## 33. Functions and kill switches
1. Load Goof Troop (or any game) and play for a few seconds. Look at the panel's ROM line and the Workshop's **ROM** page.
   - [ ] They say *N functions known* (a few dozen within seconds, more as you go to new places).
2. Open the Workshop's **Functions** page without pressing Corrupt.
   - [ ] The list shows addresses like `$80:99EE`, busiest now first, with *Now* (percent of the last 5 s), *Frames* and *Callers*.
   - [ ] A warning line says switches work while corruption is on.
   - [ ] Ticking **Off** does nothing and stays unticked.
3. Pick **Starter: Gentle WRAM noise** (or any recipe), press **Corrupt (F7)**, then in Functions tick **Off** on one of the top rows.
   - [ ] Something in the game stops or changes right away (a movement, a sound, the scroll, an enemy), and the game keeps running.
   - [ ] The line under the table says it was turned off; the ROM line says *1 function off*.
   - [ ] Unticking puts it back; the game behaves as before.
4. Try a few more of the busy ones.
   - [ ] One that breaks the game is caught: *caught a bad jump* or *Crash caught*, and its box unticks by itself.
5. Select a row, pick **Button 2**, write a note, **Keep in Recipe**.
   - [ ] *In Recipe* shows *button 2 · <note>*. The panel gets a named button for it; pressing it (or the same button on the remote page) turns the function off; again turns it on.
6. **Save** the recipe, **Back to Normal**, then load it again and press Corrupt.
   - [ ] The switch is still there (button 2, the note), on until you press the button. With **Starts off** ticked and kept, it's off from the start.
7. **Starter: Function roulette**, Corrupt, press button 1 a few times.
   - [ ] Each press turns one more busy function off; **Back to Normal** turns them all back on.
8. Close the game and open it again.
   - [ ] The list is there at once (from `calls.<you>.json` in the library's game folder).

## 34. Function bodies, guards and names
1. Load Goof Troop, play for a few seconds, open the Workshop's **Functions** page.
   - [ ] *Size* shows bytes for most rows (a dash for ones whose code the map hasn't seen run).
2. Select a busy row, type a **Name** (*scroll?*), press Return.
   - [ ] The *Name* column shows it; `names.<you>.json` appears in the library's game folder.
   - [ ] With a copy named `names.erik.json` (edit the name inside), the column shows *yours · theirs (erik)* after reopening the game.
3. Tick **Protect it from other corruption**.
   - [ ] The *Name* column says *protected*; the ROM line says *1 function guarded*.
4. **Show in ROM**.
   - [ ] The Workshop switches to the **Memory** page on the ROM, in Pixels, coloured by **Functions**, with the function's code selected; hovering a byte of it says *in function $80:…*, its name, its size and *guarded*.
5. Load **Starter: Code drip**, Protect a function again, press Corrupt and let it drip for a minute.
   - [ ] In the Memory page with **Changes**, no changed byte lands inside the protected function's code.
6. In the Memory page's Pixels view, **Select All**, then **Paint Mode** (the value and brush show only now), paint across the protected function's code.
   - [ ] The message line says *Kept N bytes as they were: guarded by $80:… (scroll?)*; those bytes don't change.
7. Tick **Off** on another function (corruption on).
   - [ ] Its code is guarded too while it's off (*guarded* in the column, strongest colour at its first byte in the Memory page); untick and the guard goes.
8. Untick **Protect**, **Save** with Protect on, reload the recipe.
   - [ ] Protect comes back with the recipe (`"protect"` in the file).

## 35. Changing how a function works
1. Goof Troop, a recipe on, Corrupt. Workshop > **Functions**, select a busy function, **Change It…**.
   - [ ] Its lines show (address, instruction, *Can Become*); a function with nothing to change says so.
2. Select a number line (`LDA #$..`), set another value, **Apply**.
   - [ ] *Now* says *now LDA #$..*; something in the game behaves differently (or nothing visible: try another).
   - [ ] **Put Back** undoes it; *Now* is empty again.
3. A branch line: **The opposite**, then **Always**, then **Never**, each with Apply.
   - [ ] The game keeps running or the crash guard catches it and puts it back.
4. A math line (`INC`, `ADC`…): Apply.
5. A call line: **Skip the call**, Apply; then **Call … instead**, Apply.
   - [ ] Near calls only list functions in the same bank.
6. Pick **Button 3**, untick **Starts on**, **Keep in Recipe**; press the panel's button 3 twice.
   - [ ] *Now* says *kept, button 3*; the button toggles it; the Functions page's *Name* column says *1 change*.
7. **Save**, **Back to Normal**, reload, Corrupt.
   - [ ] The change is back (`"changes"` in the file), off until you press button 3 (on from the start with Starts on).
8. A code rule (Starter: Branch flips), edit it, tick **Only inside the busiest functions**.
   - [ ] Its changes land only in function code (Memory page: **Functions** and **Changes**).

## 36. Timed switches
1. Workshop > Functions, select a busy function, tick **Timer**: off for 1 s every 3 s, **Keep in Recipe**, Corrupt.
   - [ ] It goes off and on by itself, every 3 s; the *Name* column says *off 1 s every 3 s*.
2. Change It…: a change **Kept with a timer** on for 0.5 s every 1 s.
   - [ ] It flickers.
3. **Starter: Function flicker** (or Function roulette with a trigger every 10 s and **Back on after** 5 s), Corrupt.
   - [ ] A function goes off every 10 s and comes back 5 s later (the ROM line's *off* count goes 1, 0, 1…).

## 37. Playing together live (shared library)
1. Two copies of the app on one computer: `SNES9X_PLAYER=a` and `SNES9X_PLAYER=b`, each with its own scratch config, both pointing at the same library folder; Goof Troop in both.
2. Play a minute in **a**, open the Workshop's **Functions** page, name a busy function *gravity* (press Return).
   - [ ] Within 30 s **b**'s message line says it picked up what the others learned; on **b**'s Functions page that function shows *gravity (a)*.
3. In **b**, save a recipe.
   - [ ] Within 30 s it shows in **a**'s recipe list, and **a**'s chosen recipe stays chosen.
4. Copy a recipe file to `<name>.sync-conflict-20261102-201512-ABCDEFG.json` in the game's `recipes/` folder.
   - [ ] It doesn't show in the list; within 30 s the message line says the sync kept two versions of it.
5. With Syncthing for real (README "Playing together live"): two computers, the always-on one holding the git clone.
   - [ ] A name set on one shows on the other within a minute; `tools/push.sh` on the always-on computer pushes a commit named *Session <date>: <games>*.


## 38. Cockpit and Workshop (#63)
1. Open a game with no recipe loaded, then **Corruption > Show Panel**.
   - [ ] The panel shows the game's name with a **Workshop** button and a **?** button, the **Start here** card, the recipe list, and the Corrupt and Back to Normal buttons. **Chaos**, **Seed** and **Re-roll** are hidden.
2. Pick a recipe with a few rules and a few buttons (for example the one from section 3, plus two more rules), in a normal-height window.
   - [ ] The **Start here** card goes away; **Chaos**, **Seed** and **Re-roll** appear; **Buttons** and **Rules** show. The whole panel fits without a vertical scroll bar.
   - [ ] Top to bottom: name and Workshop/?, state bar, recipe list and **Save**, message line, Corrupt (F7) and Back to Normal, the start-moment note (only when there is one), Chaos and Seed, Buttons, Rules, guard line, **It Crashed** and **It Soft Locked** under it, ROM line.
   - [ ] **Rules** shows only on/off, name and strength. Double-clicking a rule opens the editor.
3. Click the links: **Add or change rules**, then the guard line (*Crash guard on · …*), then the ROM line (*ROM: N bytes changed · …*).
   - [ ] Each opens the Workshop on the matching page (Recipe, Safety, ROM). Clicking a link while the Workshop is open switches its page instead of opening a second window.
4. Click through every Workshop page in the sidebar: Recipe, Functions, Memory, ROM, Safety, Sharing.
   - [ ] **Recipe**: name and notes; New Recipe, Save, Save As…, Share…, Import…; *Remember where each run starts*; the rules in full with Add Rule… and edit, duplicate and remove; **Also in This Recipe**.
   - [ ] **Functions**: same controls as before; **Change It…** opens its own dialog.
   - [ ] **Memory**: the memory viewer. The paint value and brush show only while **Paint Mode** is on.
   - [ ] **ROM**: what changed, what's learned, Export ROM…, Restore Clean ROM, Clear Paint, Survivors and pins.
   - [ ] **Safety**: the three crash guard switches, **After a crash**, crash count and last crash, **It Crashed: Go Back**, **Game Save Backups** (Restore This Save…, Open Folder).
   - [ ] **Sharing**: Library (Choose…, Open This Game's Folder, Look for New Recipes), Who's Here, Remote Control.
5. On **Functions**, select a function and press **Show in ROM**.
   - [ ] The Workshop switches to the **Memory** page, on the ROM, with the function's bytes selected.
6. Keep a switch (Functions: pick a busy function, **Button 1**, **Keep in Recipe**). Open **Recipe** > **Also in This Recipe**.
   - [ ] The switch is listed on one line. Press the bin at the end of its line and say Yes (UX-5): the line goes, the panel's button for it goes, and **Save** becomes enabled.
7. On **Safety**, untick **Undo a ROM change the moment it derails the game**. Load **Starter: Code drip**, press **Corrupt (F7)**, and play two minutes.
   - [ ] The ROM page's *bad jumps put back* count does not grow, and no *Caught at* lines appear (crashes are caught by the guard instead). Tick it again: the count grows again.
   - [ ] The switch is for the app, not the recipe: loading another recipe keeps it off (a recipe's own `"instant_revert": false` still turns it off when the switch is on).
8. Two copies of the app, `SNES9X_PLAYER=erik` and your own name, each with its own scratch config, both on the same library folder, same game. Play a minute in each (or learn something: name a function).
   - [ ] On **Sharing** > **Who's Here**, each copy lists both players, with when they last changed something, and *(you)* beside its own name.
   - [ ] With a `*.sync-conflict-*` file in the game's folder, a warning shows.
9. Open the **Corruption** menu.
   - [ ] It lists: Show Panel, Open Workshop, New Recipe, Save Recipe As…, Share Recipe…, Import a Shared Recipe…, The ROM (Export, Restore Clean)…, Library and Remote Control…, Guide…. Each opens what its name says (the Workshop page for the ROM and Library items, the guide for Guide…).
   - [ ] **Options > Shortcuts…** has only *Corruption: Corrupt / Stop*.
10. Switch the system between light and dark (or run with `TOUR_PLATFORM=cocoa`), and look at the panel and every Workshop page.
   - [ ] Text is readable, icons show in both, nothing is cut off, and the sidebar and pages use the same look as the rest of the app.

## 39. Panel quick wins (#64)
1. Open a game with no recipe, then pick a recipe in the list.
   - [ ] With no game the state bar reads *Load a game to start*; with a game and no recipe *Pick a recipe to start*; with a recipe and no run *Ready · press Corrupt to start*. Idle bars are light grey.
2. Press **Corrupt (F7)**, wait a few seconds.
   - [ ] The bar reads *Starting…*, then *Corrupting · 0:13 · 6 changes* (minutes:seconds, *1 change* for one), in the accent colour (blue). No *unsaved changes* text anywhere.
3. Press **Corrupt (F7)** again to stop.
   - [ ] The bar reads *Stopped · its changes stay until Back to Normal*, tinted as a warning.
4. Press **Back to Normal**.
   - [ ] The bar reads *Not corrupting · back to normal*, and the message line says nothing new.
5. Look at the bars in light and dark (system setting, or `TOUR_PLATFORM=cocoa`).
   - [ ] Corrupting (accent) and Stopped (tinted) are clearly different from each other and from the idle grey; the text is readable in both.
6. With a saved recipe loaded, move a rule's strength and press **Save** so a message shows (*Saved …*), and watch the panel.
   - [ ] The message fades after about 12 seconds. When it appears and fades, the Corrupt and Back to Normal buttons don't move.
7. Load Pocky & Rocky, make sure **Test ROM changes before they reach the game** (Safety page) is ticked, pick **Starter: Code drip**, press **Corrupt (F7)**, and play a few minutes.
   - [ ] Now and then the message line shows *Tested ahead: drip would crash, so it picked again*. Hover it: the full story shows.
8. Look at the panel's title.
   - [ ] It is the game's file name (for example *Pocky & Rocky (USA)*). Hover it: the library folder name (for example *POCKY ROCKY [72b2b3be]*) shows.
9. Press **Corrupt (F7)**. Click the seed number next to **Re-roll**, type `42`, press Enter.
   - [ ] The seed is a plain number with no box. The run restarts with seed 42 (the number reads 42).
10. Look at the guard line and the ROM line.
   - [ ] Each is one whole link with an icon and a chevron: *Crash guard on · no crashes yet ›*, *ROM: 12 bytes changed · 1 function off ›* or *ROM clean ›*. No separate *Safety* or *ROM* words.
   - [ ] Clicking the guard line opens the Workshop on **Safety**; clicking the ROM line opens **ROM**.
11. Pick **Starter: Tile rot** in the list.
   - [ ] A starter that has no file in the game's library yet shows as *<name> (new)* once loaded; after **Save** the *(new)* is gone.
12. Look at the **Functions** and **ROM** pages.
   - [ ] Neither has a **Refresh** button.
13. Corrupt for a minute. On **Functions**, select a function that isn't at the top, then switch to **Memory** and back.
   - [ ] The list is sorted busiest-first again, and the selected function is still selected. While you stay on the page, rows change in place and don't jump under the mouse.
14. On the **ROM** page, use a recipe with live ROM rules (**Starter: Code drip**), select a survivor row, and wait.
   - [ ] Survivors appear and update by themselves about every two seconds, and your selection stays.
15. On **Sharing**, untick **Allow remote control from a browser**.
   - [ ] **Public address**, **Copy Link** and **New Key** are hidden. Tick it again: they show.
16. Open the Workshop on **Safety**, make the window bigger, close it. Quit the app and start it again, load a game, press **Workshop**.
   - [ ] It opens on **Safety**, at the bigger size. **Corruption > Open Workshop** does the same. The panel's links still open their own page.
17. Load Pocky & Rocky with no ROM changes made (**Restore Clean ROM** if unsure) and look at the ROM line.
   - [ ] It reads *ROM clean ›*; it doesn't claim any function is off (one-byte stubs that are only a return don't count).

## 40. The Workshop's width and sidebar notes (#65)
1. Open the Workshop and make the window as wide as the screen.
   - [ ] Recipe, ROM, Safety and Sharing keep their text and tables about 100 characters wide, next to the list of pages; the rest of the window stays empty. Nothing is cut off at the right.
   - [ ] Functions and Memory still use the whole width.
2. With nothing loaded beyond a game, look at the list of pages.
   - [ ] No words beside any name.
3. Pick **Starter: Code drip**, press **Corrupt (F7)**, and stay on the **Memory** page.
   - [ ] Beside *Recipe* it says *1 rule*; beside *ROM* the number of changed bytes appears and goes up, without opening the ROM page.
4. On **Functions**, tick **Off** for one function; then paint a byte on **Memory**.
   - [ ] *Functions* says *1 off*; *Memory* says *1 painted*.
5. Move a rule's strength (Recipe page).
   - [ ] *Recipe* says *1 rule · unsaved*; after **Save** it says *1 rule* again.
6. Pick **Starter: Low WRAM roulette** and play until a crash is caught.
   - [ ] *Safety* says *1 crash* in the warning colour (white on the selected row). Untick **Catch crashes…**: it says *guard off*.
7. With someone else's files in the shared library for this game (or a copy of a library that has them), look at *Sharing*.
   - [ ] It says *1 here* (or more); with remote control ticked, *remote on*.
8. Turn on VoiceOver and move through the list of pages.
   - [ ] Each page is read with its words (*Functions, 1 off*).

## 41. Unsaved changes: Save, Don't Save, Cancel
1. Load a saved recipe, move a rule's strength (it now has unsaved changes), then press **New Recipe** (Recipe page).
   - [ ] It asks *Save the changes to "<name>" first?* with **Save**, **Don't Save** and **Cancel**.
   - [ ] **Cancel** (or Escape): nothing happens, no name is asked, the recipe and its change are still there.
2. Press **New Recipe** again and choose **Don't Save**.
   - [ ] An Untitled recipe starts (no name asked); the old recipe's change is gone.
3. Change the Untitled recipe (a rule, or just a function turned off), then pick another recipe in the panel's list and choose **Save**.
   - [ ] It asks for its name first (cancelling that cancels the switch); then it's saved and the other recipe loads. The same question comes for **Import…**.

## 42. Painting the ROM: draft, Apply, crash watch, history (#66)
1. Load Pocky & Rocky, don't press Corrupt. Workshop > Memory, **rom**, **Pixels**, **Select All**, **Paint Mode** on.
   - [ ] Under the toolbar: undo and redo arrows, *Paint here is a draft…*, **Apply Paint** (disabled) and **Throw Away Draft**. **Paint History** shows under **Areas**, in the place of *What's where*.
2. Zoom in at 0x000000, set **Value** DB, brush 8, and draw two strokes over the top rows.
   - [ ] The pixels change and are tinted, with a mark beside their rows; the game plays on unchanged. The history shows two *Stroke · N bytes at 0x… → DB* rows; the bar says *N bytes drafted*.
3. Press **Cmd+Z**, then **Shift+Cmd+Z**.
   - [ ] The second stroke disappears from the picture and greys out in the history, then comes back.
4. Press **Apply Paint**.
   - [ ] Within a second the game freezes or stops and comes back by itself (just before Apply); the bar says in orange *Your paint crashed the game: CPU stopped… It's back in the draft*; the panel's message says it too. The ROM page says the ROM is clean. The strokes are drafted again.
5. Undo both strokes; draw one over an area the **Code** colouring shows as unused (dark), and Apply.
   - [ ] *Applied N bytes: watching ten seconds for a crash*, then *Your paint held up for ten seconds: it stays*. The ROM page counts the changed bytes; the history shows *Applied · 1 stroke, N bytes*.
6. Press **Cmd+Z**.
   - [ ] The applied bytes come out of the game (ROM clean again) and the stroke is back in the draft.
7. **Throw Away Draft**, then **Cmd+Z**.
   - [ ] The draft empties (*Thrown away · 1 stroke*), and comes back.
8. Switch to **wram**, paint a stroke.
   - [ ] It changes in the game at once (no Apply button); **Cmd+Z** writes the old values back.
9. Safety page: untick **Catch crashes…**; Apply a crashing stroke on the ROM.
   - [ ] *Applied N bytes (the crash guard is off: no watch)*; the game stays crashed until you undo or go back to normal.
10. **Corruption > Start Games Paused**, then open the game again.
   - [ ] The game doesn't start; the panel says *Paused · Play (P) starts it*. The Memory page shows the ROM at once. Paint and Apply, then **Emulation > Run**: the game boots with the paint (or is taken back if it crashes within ten seconds).
11. On the remote page, paint the ROM.
   - [ ] It goes in at once and is taken back if it crashes within ten seconds.

## 43. Naming functions in the table (#67)
1. Workshop > Functions on a game with functions. Select a row with no name.
   - [ ] Its Name cell says *Double-click to name it*, readable whether the window is in front or not.
2. Double-click the Name cell, type `gravity`, press Return.
   - [ ] The cell shows *gravity*; the message says everyone sharing the library sees it; the **Name** field under the table shows *gravity* too.
3. Double-click it again: the editor starts with *gravity*. Type something else and press Esc.
   - [ ] Nothing changes.
4. Select another row and press Return (the Mac's edit key).
   - [ ] The Name cell opens for typing. Double-clicking Function, Frames or In play opens nothing.
5. Protect a function, or keep it on a button.
   - [ ] *protected* / *button N* shows in **In play**, not in Name, and the column is wide enough for it.
6. Empty a name and press Return.
   - [ ] *Name removed.*; with someone else's name for it in the library, theirs still shows (*jump (erik)*).

## 44. A small Workshop (#68)
1. Open the Workshop on **Memory** (rom, Pixels) and drag the window as small as it goes.
   - [ ] It gets to about 900 × 330 points. Nothing is cut off at the right; *Colour by* may be shortened (its list shows the whole choices). The picture stays tall enough to paint in, and the page scrolls to *Named areas*.
2. Open **Picture ▾**.
   - [ ] **Export PNG…** and **Import PNG…** are in it and work as before.
3. Visit every page at that size.
   - [ ] Each fits its width (Recipe, ROM, Safety and Sharing scroll vertically if they need to).

## 45. What follows Where in the rule editor (#69)
1. Workshop > Recipe > **Add Rule…**, with **Memory** wram. Open **What**.
   - [ ] The list has two bold headings, *Bytes* and *Areas, like a picture*, that can't be picked. The code options and their heading aren't in it (UX-4), and the arrow keys with the list closed never land on one. No option says "(ROM)".
2. Set **Memory** to rom and open **What** again.
   - [ ] A third heading, *Code: the ROM only*, is there with the code options under it. Pick *NOP out instructions*.
3. Set **Memory** back to wram.
   - [ ] **What** becomes *Random value*, and a line under it says *NOP out instructions works on the game's code, which only the rom has: switched to Random value.* OK stays enabled. Picking another option hides the line.
4. Edit an existing ROM rule that uses *Flip branches*.
   - [ ] It opens with *Flip branches* picked, and its settings page shows.
5. Open **What** and hover every entry and every heading (UX-1).
   - [ ] Each shows its own tooltip: a line or two on what it does to the game, then which memory it works on (any memory, best on graphics, or the ROM only). None is just its label again, and none runs off the screen.
6. Pick **Memory** oam, then rom, then wram (UX-3).
   - [ ] Each time **From** becomes its first byte and **to** its last: 0x21F for oam, the game's own ROM size minus one for rom, 0x1FFFF for wram. OK stays enabled.
7. Type `0x30000` in **to** (OK greys, the error line says why), then click into **From**.
   - [ ] **to** becomes 0x1FFFF and OK is enabled again. Text that isn't a number stays as typed, with its error.
8. Edit an existing rule with a small range.
   - [ ] It opens with its own range, not the whole memory.
9. On a game without battery save (most action games), open **Memory** in the rule editor, and the *Copy a block* option's **Copy from** (UX-4).
   - [ ] Neither lists sram. On a game with a save (an RPG) both do.
10. Load a recipe with an sram rule on the game without battery save and edit that rule.
   - [ ] **Memory** shows sram; in its list sram is greyed and its tooltip ends *this game has no sram (save RAM). Choose another memory.* OK is off until another memory is chosen.

## 46. Normal, Stay Here (#70)
1. Pick **Starter: Code drip** on Pocky & Rocky, press **Corrupt (F7)**, play until the ROM line counts changed bytes, and walk somewhere new.
2. Press **Normal, Stay Here** (under Back to Normal).
   - [ ] Corruption stops, the ROM line says *ROM clean*, and the game carries on from exactly where you were (no jump back). The state bar says *Not corrupting · ROM clean, playing on from here*. **Normal, Stay Here** greys out; **Back to Normal** still works (back to the run's start).
3. Corrupt again for a while, then **Back to Normal**.
   - [ ] As before: back to the moment you pressed Corrupt.
4. On the remote page, press **Normal, stay here**.
   - [ ] The same happens in the app, and the page says *went back to normal, staying here*.

## 47. What the instructions mean, on hover (#71)
1. Workshop > Functions, select a busy function, **Change It…**.
2. Hover a few instructions: a number (`LDA #$..`), a branch (`BNE …`), a call (`JSR`/`JSL`), one with `,X`.
   - [ ] Each tooltip says what the instruction does in plain words, then what its operand is: *#$04 is the number itself: 4*, *…where it jumps to*, *…the function it calls*, *…X picks the entry*.
3. Hover the **Can Become** cells.
   - [ ] Each says what that kind of change does to the game (a number, a decision, a sum, a call).

## 48. Functions: filters, the Guard column, ticks on a paused game (#72)
1. Workshop > Functions on a game you've played a while (with the default *Pause when unfocused* on). Press **Corrupt (F7)** in the panel, then click in the Workshop: the game pauses.
2. Tick **Off** on a busy function and wait a few seconds without going back to the game.
   - [ ] The box stays ticked; its tooltip says *Turns off when the game runs its next frame*. The panel's ROM line already counts it as off.
3. Click the game window so it runs.
   - [ ] The function goes off (watch what stops); the box is still ticked and the tooltip no longer mentions the next frame.
4. Pick **Show: Off**.
   - [ ] Only that function is left, and *1 of N* shows beside the combo. **Show: All functions** brings everything back and the count goes away.
5. Pick **Running now**, then type part of an address in the search field.
   - [ ] Both apply: only functions that ran in the last 5 seconds and match the text.
6. Tick the **Guard** box on another function.
   - [ ] The message says it's protected; select the row: **Protect it from other corruption** is ticked under the table. Tick **And what it calls**: the Guard cell says *+ calls*.
7. Look at the function you turned off in step 2.
   - [ ] Its Guard cell says *auto*; hovering it says it's guarded while it's off. **Show: Guarded** lists it and the one you protected.
8. A function whose Size is *–* (its code isn't known yet).
   - [ ] No box in Guard; hovering says there's nothing to protect yet.

## 49. What Strength means, for each rule (#73)
1. Pick **Starter: Low WRAM roulette** (or any recipe with a rule that changes several bytes), press **Corrupt (F7)**.
   - [ ] The panel says **Strength, all rules**; the word *Chaos* is gone (panel, Workshop, remote page).
2. Hover the rule's **Strength** slider.
   - [ ] It says what the rule does at 100%, in its words: *At 100%: changes 3 bytes each time it fires.*
3. Drag the rule to 50% and **Strength, all rules** to 50%, then hover again.
   - [ ] *At 25% (50% × 50% for all rules): …*, with fewer bytes; an *Add* rule also says *adding -1..1 instead of -2..2*.
4. Drag a one-byte rule to 10%.
   - [ ] *it fires on about 1 in 10 of its chances*; glitches come that much less often.
5. Workshop > Recipe: hover the same slider; then double-click the rule.
   - [ ] The same words on the Recipe page; in the editor, a line under **Strength** says them and follows the spin box and **Bytes each time** as you change them.
6. A code rule (Starter: Code drip, or an NOP-out or pointer swap rule).
   - [ ] It counts in its own things: *instructions*, *jump table entries*, *functions*.
7. On the remote page (QA 31), drag **Strength, all rules**.
   - [ ] Under each rule's slider, a line says what it does, and it follows within a second.

## 50. Always a recipe: Untitled until it's saved (#74)
1. Load a game and open the Workshop before choosing anything.
   - [ ] The top of the page list says **Untitled** / *Empty · not saved*; the window's title is *Untitled — Corruption Workshop*. The Recipe page says nothing is in it yet; **Add Rule…** works, **Save** is greyed. The panel still shows the *Start here* card and *Choose a recipe…*, and **Corrupt** waits.
2. Without picking a recipe, turn a function **Off** (Functions page; press Corrupt first so it takes).
   - [ ] The header now says *Not saved*, the title has the edited mark, the panel's list says *Untitled (not saved)* and **Corrupt** works. The Recipe page's *Also in This Recipe* lists the switch. No recipe called *Switches* appears (nor *Painted*, *Protected*, *Changes* or *Pinned* for the others).
3. Press **New Recipe**.
   - [ ] It asks Save / Don't Save / Cancel (the switch is worth keeping). **Save** asks a name, offering *My recipe*.
4. With a blank Untitled, press **Re-roll** or move **Strength, all rules**, then **New Recipe** or pick a starter.
   - [ ] Nothing is asked: an empty recipe has nothing to lose.
5. Look at the top of each page: Functions, ROM, Safety, Sharing; and paint on WRAM in Memory.
   - [ ] Each says what is the recipe's: Functions (Off, Guard, buttons, changes; names are everyone's), ROM (pins; what's learned is the game's), Safety (the app's), Sharing (nothing), Memory (the paint line says it's kept in the recipe).
6. Pick a starter, then a saved recipe and change it.
   - [ ] The header says *Starter · not yours yet*, then *Saved*, then *Changed since saved*.

## 51. The Safety page explains its switches (#76)
1. Load a game with a blank Untitled recipe and open **Safety**.
   - [ ] Under each switch a grey line says what it does. *Test ROM changes…* ends *This recipe has no ROM rules, so there's nothing to test now*; *Undo a ROM change…* ends *The ROM isn't changed, so there's nothing to watch now*.
2. Pick **Starter: Code drip**, press **Corrupt (F7)** and play a minute with Safety open.
   - [ ] The lines count up: *So far: N tested* (with *picked again* / *skipped* when it happened) and *So far: N put back* once a bad jump was caught.
3. Change **After a crash** through every choice.
   - [ ] The line under it says what each one does, and every one ends *Changed ROM bytes the game used just before the crash are put back either way*.
4. With VoiceOver, move to each switch.
   - [ ] It reads the switch's line as its description.

## 52. Claude's names in Functions (#42)
1. Put a `names.claude.json` (from the map-game skill) in a game's library folder and load the game.
   - [ ] Functions shows those names as *name (claude)*; a function you named yourself shows yours first, then *· name (claude)*.
2. Pick five names from `mapping.claude.md` and do what its *how to check* column says (turn the function off).
   - [ ] Note for each whether the game did what the name says; add the count to the plan's *How it went*.

## 53. Which changes don't crash (#77)
1. Load Goof Troop (or any game you've played with the app), open **Functions**, select a busy function and **Change It…**.
   - [ ] A *Risk* column says *Low*, *Medium*, *High* or *Unclear* and a few words (*a value in memory*, *an index*); Medium is orange, High red.
   - [ ] Selecting a line shows a line under the choices: the risk, why (*Stored into $7E:0D40*) and *about N in 100 changes like this stopped the game*.
   - [ ] Clicking the Risk header sorts lowest first; clicking Address puts code order back; the controls act on the line you picked.
2. Press **Corrupt (F7)**, apply a few *Low* lines one by one, playing a minute after each.
   - [ ] Note how many kept the game going; then the same with *High* lines.
3. Apply a change that breaks the game (a High line in the busiest function usually does), and wait.
   - [ ] The crash guard goes back to before you applied it (the message says how far), the line's *Now* is empty again, and the game plays on normally.
4. Make a **Flip branches** rule on the ROM and tick **Only where a change is low risk**.
   - [ ] The note under it says what that picks; the rule's line in the recipe ends *where a change is low risk*; saved and loaded, it stays ticked.

## 54. Try a change before it lands (#78)
1. Load Goof Troop (or any game you've played with the app), press **Corrupt (F7)**, open **Functions**, select the busiest function and **Change It…**.
   - [ ] **Try 5 s Ahead** sits left of Apply; hovering says it plays the change unseen and once without it.
2. Select the first line (in Goof Troop a `BEQ`), leave *The opposite*, press **Try 5 s Ahead**.
   - [ ] The game stops for about a second (no sound glitch beyond that, nothing odd on screen), then runs on as before.
   - [ ] A line under the risk says *Tried 5 s ahead:* and what happened (*froze after…*, *crashed…*, *Still running…*); froze and crashed are red, still running green.
   - [ ] The game itself didn't change: the line's *Now* is empty.
3. Pick another choice (*Always*): the answer goes away; try again and it answers for that one.
4. Apply a change the try called *froze* or *crashed*.
   - [ ] The game does go wrong within a few seconds (the crash guard then puts it back).
5. Apply a few changes the try called *still running* and play a minute after each.
   - [ ] Note how many kept the game going.
6. Try a line in a function that runs only somewhere else (a menu's, from the Functions list with few frames).
   - [ ] It says the game didn't run this code in 5 s.
7. Pause the game (or turn corruption off) and press Try.
   - [ ] Paused: it says *Trying…* and answers once the game runs. Corruption off: the button is greyed out.

## 55. Keep a golden moment (#47)
1. Load Goof Troop (or any game), pick *Gentle WRAM noise*, press **Corrupt (F7)** and play for half a minute.
   - [ ] **Keep This Moment (F8)** sits under Corrupt; hovering says how far back it reaches (*Keep the last 14 s…*).
2. Press **F8** while something is moving on screen.
   - [ ] The game stops for about half a second, then runs on.
   - [ ] The message line says *Kept the last N s: it plays back exactly*; hovering it gives the moment's name.
3. Open the Workshop's **Moments** page (or Corruption > Kept Moments…).
   - [ ] The moment is first, with its length and *your name · date time*; the line under the table names the recipe.
4. Select it and press **Play**.
   - [ ] Corruption turns off; the game jumps back and plays what you saw, your own moves included.
   - [ ] The panel's bar counts *Playing a kept moment · 3.2 of 14.2 s*, and Keep has become **Stop Playing**.
   - [ ] At the end, the message says the game is yours; you play on from there.
5. Play it again and press a pad button halfway.
   - [ ] The playback stops at once and you're in control (*You took over*).
6. Press **Back to Normal**, play 3 seconds, press F8.
   - [ ] It keeps about 3 s and says it starts where you went back to normal.
7. Rename the moment (pencil, type, Enter), then delete it (bin, confirm).
   - [ ] The file in the game's `moments` folder (folder button) follows both.
8. With a crash-prone recipe (*ROM code drip*), keep a few moments after the crash guard has rolled back.
   - [ ] Each says *plays back exactly* and is still 10-20 s long: a rollback doesn't shorten it (#79).
   - [ ] Play shows the game going on from before the crash, without the crash and the jump back.
9. Pause the game (Emulation > Pause) and press F8.
   - [ ] It keeps at once, from the frame on screen.
10. Copy a moment's file to Erik's library (or open the shared library on another machine) and Play it there.
   - [ ] It plays the same. On another version of the ROM, Play says it was kept on another version.
11. With a recipe that changes code (*ROM opcode swap* or *ROM code drip*), keep moments where sprites crowd the screen (#86).
   - [ ] Each says *plays back exactly*; once in a while F8's pause is a little longer (the check plays it again drawn).
   - [ ] Play shows the same frames, sprites flickering where they flickered.

## 56. Explore a moment (#45, #46)
1. Keep a moment while playing (F8), then open the Workshop's **Moments** page and pick it.
   - [ ] **Explore** sits beside Play; hovering explains it (about 4,000 tries an hour).
2. Press **Explore** and choose **For 10 Minutes**.
   - [ ] The message says it's exploring in the background; the game keeps running smoothly.
   - [ ] The sidebar shows *exploring* beside **Explored**.
3. Open **Explored**.
   - [ ] The line at the top counts what it tried, what kept running and what visibly changed, with **Stop Exploring**.
   - [ ] Within a minute or two the first candidates appear, best first, with six pictures of the picked one.
4. Pick a candidate and press **Play**.
   - [ ] Corruption turns off and the game plays the candidate's run; a pad button takes over.
5. Press **Keep as Recipe**.
   - [ ] The message names the new recipe; it's in the recipe list. Load it and press Corrupt: it starts from the moment's start and does much the same.
6. Press **Stop Exploring** (or wait the 10 minutes).
   - [ ] The line goes away; the candidates stay. The summary says how many it tried.
7. Press the arrow button.
   - [ ] The gallery opens in the browser: every candidate's pictures and recipe, in light and dark.
8. Delete the exploration (bin, confirm).
   - [ ] It's gone from the list and from the game's `explored` folder; the recipe you kept stays.
9. Below the candidates, look at **What it did**.
   - [ ] Three charts: a bar per kind (blue visibly changed, grey nothing showed, orange stopped), a histogram with the keep line, and dots over time with a best-so-far line.
   - [ ] Hovering a bar or a dot shows its numbers. The gallery has the same charts, in light and dark.
10. On a quiet moment (nothing moving), explore for 10 minutes.
   - [ ] Few or no candidates, rather than many that look like the moment.
11. Normal play (#82): start an exploration and open **Explored** right away.
   - [ ] For about half a minute the line says it's first playing the moment without corruption (12 of 37...), then counts tries as before.
   - [ ] The summary has a *Normal play: 37 runs...* line with normal play's best score.
   - [ ] The last column is **Find**; hovering one says why it was kept and its score. The text under the pictures says *Looks different beyond normal play* and/or *Acts different: ...*.
   - [ ] **How the scores spread** draws the keep line at normal play's best; **When the good finds turned up** plots find numbers with the line at 1.
   - [ ] Play a few *Acts different* candidates: does the game behave oddly (a mode it doesn't enter, enemies or physics wrong), not only look different?
   - [ ] An exploration from before still shows its score column and the 0.3 line.
12. Ratings (#83): pick a candidate, press **Play** and watch it, then answer **Is it a find?**
   - [ ] **Good Find** turns into *Rated Good Find* with a check; the **Rated** column shows a thumb up; the text under the pictures ends *You: good find.*
   - [ ] **Not a Find** switches it; pressing the chosen one again takes the rating back (the column empties).
   - [ ] `ratings.<you>.json` is in the exploration's folder; with Erik's file beside it (or a copy renamed `ratings.erbl.json`), hovering the column lists both, yours first.
   - [ ] Rate while it's still exploring: the rating stays when the list updates.
   - [ ] `build/tests/explore-ratings "<library>"` counts your ratings and prints how well each measure picks the good ones.
13. Normal play along the way (#84): explore for 10 minutes and watch the running line.
   - [ ] After the first tries it adds *Normal play, checked along the way: 0 of 20 runs without corruption would have been kept*, the count rising by one every 20 tries.
   - [ ] When it's done, the summary's normal play line counts those runs too and says how many would have been kept.
   - [ ] The candidates' find numbers and the charts agree with the final normal play (no find under 1 in the list).
14. Real moments (#85): keep 3-5 moments of real play with F8 (20 s+ in an action scene: Pocky, Zelda, Goof Troop out of the pause menu), then run `tools/explore_moments.sh "<library>" <rom> 30` overnight.
   - [ ] It explores each moment of that ROM (three at a time) and skips moments of other games.
   - [ ] Each shows up on the Explored page; rate the candidates after playing them, then run `build/tests/explore-ratings "<library>"`.

## 57. The docs page (#87)

1. Open the docs page's address (in the homelab runbook) in a private window.
   - [ ] The Cloudflare login comes first; after the PIN the page shows. Erik's email gets in too.
2. The hero.
   - [ ] The clip plays by itself, muted; drag the slider: clean on the left, corrupted on the right, the same frames.
3. The cards.
   - [ ] Each clip plays when it scrolls into view and stops when it leaves; **Hold to see it clean** shows the clean run while pressed (mouse, touch, and Space with the keyboard) and goes back on release.
   - [ ] The screenshots are sharp and about the size the window really is.
   - [ ] In Safari on the Mac and on the iPhone the videos play (they need byte ranges).
4. Light and dark (switch the system's), and phone width: nothing scrolls sideways, text is readable.
5. Rebuild after a change: `services/snes9x-docs/deploy.sh` in the homelab repo.
   - [ ] The footer names the new commit; a clip whose ROM is missing shows *isn't built yet*, the rest still do.

## 58. Script engines and script changes (#43, #44)

1. Open FF6 (or another RPG) with the panel showing and play through an event or two (the opening march, a conversation).
   - [ ] Within a minute the ROM page says *1 script engine found…* (or more), with commands and how many have a known length.
   - [ ] The library's game folder has `scripts.<you>.json`; Who's Here counts it.
   - [ ] Memory page, rom, **Hex**, Colour by **Scripts**: go to the offset the dossier or the ROM page suggests (FF6: `0x0A0000`); commands are strong, their numbers lighter. Hover one: *script command $35 (2 bytes) for the script engine at $C0:9A8E, ran here …*.
2. Goof Troop or Pocky & Rocky: play a few minutes.
   - [ ] No script engine is found (action games): the ROM page has no script line.
3. FF6, Add Rule…: What **Swap script commands**.
   - [ ] **Engine** lists the engines found (*$C0:9A8E: 52 commands, 25 to swap*), Aim is hidden, How Much says *Commands each time*.
   - [ ] On a game with none, the page says *No script engine found in this game yet…* and Engine is greyed.
4. Load the **Script swap** starter on FF6 and Corrupt; walk into an event you've seen (or keep a moment with F8 and play it back with it on).
   - [ ] Something in the event goes differently (another line, a missing character, the scene skips ahead) and the game keeps going more often than with random bytes.
   - [ ] The starter loads on Goof Troop too (its range is trimmed to the ROM) and does nothing there.
5. A rule *Nudge script arguments* −2..2, every 2 s, Corrupt in an event.
   - [ ] Dialogue, positions or characters shift; the game rarely stops.

## 59. A tooltip on everything (UX-2)
1. Open a game, pick a recipe, open the Workshop. Rest the pointer on every button, checkbox, field, slider, list and table in the panel and on each Workshop page; open every dropdown and rest on each entry.
   - [ ] Each one shows its own tooltip saying what it does. OK and Cancel are the only exceptions.
2. Workshop > Recipe > **Add Rule…**: do the same for every choice in **What** (each one's own page), **When** and **Aim** (Memory rom).
   - [ ] The same: nothing is silent. Memory's entries say what each memory holds.
3. Run the UI tour (`tests/qt/ui_tour.sh <out> <rom>`).
   - [ ] `audit.txt` and `audit-editor.txt` are empty.

## 60. Areas: pick the place on the picture (UX-12 to UX-15)
1. Load a game, open Workshop > **Memory** (wram, Pixels). Look at the left column.
   - [ ] **Areas** is above *What's where*. With an Untitled recipe it says *No areas yet. Drag on the picture…*; with a recipe from before, each rule is listed under its place, named for the first rule there.
2. Drag a box on the picture.
   - [ ] It's listed first, in italics, as *Area 1* with its size (*96 × 40*), and **the name is open for typing** without clicking anything.
3. Drag another box without typing.
   - [ ] The first one is gone from the list: nothing was kept. The new one is listed, name open.
4. Type `status bar` and press Return.
   - [ ] The area is in the list (no italics) and outlined on the picture with its name. The recipe says *Changed since saved*.
5. Drag a third box, type `enemies`, and instead of Return drag a fourth box somewhere else.
   - [ ] `enemies` was kept (typed names aren't lost); the fourth box is the italic first line.
6. Press Escape, then click `status bar` in the list, then its name on the picture.
   - [ ] Each picks it: highlighted in the list, outlined in the highlight colour, selected on the picture.
7. With `status bar` picked, **+ Rule** > **Shift the whole area**.
   - [ ] The menu has the three groups of the rule editor's **What** (on wram, no code group), each entry with a tooltip. A short editor opens: one line saying where (*On status bar: wram, 96 × 40…*), the Shift settings, **When**, **How Much**. No Memory, From or To.
8. OK. Press **Corrupt (F7)**.
   - [ ] The rule is listed under `status bar` with a ticked box and *100 %*. In the game that part of memory slides. Untick the box: it stops. Set its Strength to 0 and back.
9. Double-click the rule's line.
   - [ ] The whole rule editor opens; **Area** under Where says `status bar (wram)` and From/To are greyed. Change **Area** to *Custom range*, type another range, OK: the rule moves out from under `status bar` to its own line.
10. **+ Rule** > **More…** on `enemies`.
   - [ ] The whole editor, with **Area** on `enemies`.
11. Double-click `status bar`'s name (or the pencil), type `hud`, Return. Then try to name `enemies` `hud`.
   - [ ] The rule under it stays; the Recipe page's rule line says `hud`. The second rename is refused: *there's already an area called "hud"*.
12. Change **Row** to another width, then click `hud`.
   - [ ] At the other width `hud` shows as stripes; clicking it puts **Row** back to the width it was drawn in and selects the box.
13. Pick `enemies` and press the bookmark (**Keep for This Game**).
   - [ ] It gets a bookmark in the list; the game's `regions.json` has it with a `"rect"`. Make a new recipe (**New**): `enemies` is still listed, `hud` isn't. In the rule editor, **Area** offers *enemies (wram, this game's)*.
14. Back in the first recipe: press the bin on `hud`'s line; then the bin on a rule's line (with another line picked).
   - [ ] The area's name goes without a question and its rules are listed under their place again. Removing a rule asks first.
15. **Save** the recipe and open its JSON.
   - [ ] `"areas"` lists the recipe's areas with `range` or `rect`; rules on one say `"area"`. Load it again: the same list.
16. Press **Paint Mode** with nothing picked (switch **Memory** and back first).
   - [ ] It doesn't switch on; the line under the view says to pick an area first.
17. Drag a small box, press **Paint Mode**, and scribble across its edge with a big brush.
   - [ ] The box became *Area N*. Only the bytes inside it change; outside nothing happens. Under the area a line **Paint · N bytes** appears. *What's where* gives its place to **Paint History**.
18. Switch Paint Mode off, press the bin on the **Paint** line and say Yes.
   - [ ] The line is gone; the ROM page's painted count drops. The area stays.
19. **Picture ▾ > Import PNG…** something outside every area (or load an older recipe with paint).
   - [ ] It's listed last as **Other paint · N bytes**, and the bin forgets it.
20. Run the UI tour.
   - [ ] `06a` shows a drawn place with its name open, `06b` the short rule editor, `06c` two named areas outlined on the picture with rules under one; `audit.txt` is empty.

## 61. Number fields and leaving a field (UX-6)
1. Workshop > Recipe > **Add Rule…**. In **From**, type `12ab`, then clear it and type `0x1Ag0`, then `$7f`.
   - [ ] The field shows `12`, then `0x1A0`, then `$7f`: a key that doesn't belong in a number does nothing.
2. Copy the word `hello` and paste it into **From**; then paste ` 0x1A00 ` (with spaces).
   - [ ] The word changes nothing; the address goes in.
3. Pick **What** *Fill with a value*, type `999` in **Value** and click the dialog's background.
   - [ ] The cursor leaves the field and it says `255`. Typing `0x1FF` and pressing Tab gives `0xFF`.
4. Do the same in *Freeze* (**Value**), *Flip bits* (**Mask**) and *Shift* with wrap off (**Fill**).
   - [ ] Each becomes 255 (or 0xFF) on leaving.
5. In the panel, click the seed, type letters, then digits, and click the panel's background.
   - [ ] Only the digits go in; the click outside ends the typing. Enter still sets the seed.
6. Workshop > Memory: type in **Go to**, then click the words under the picture; open the rule editor, click into **Name**, then click a label, an empty part of the dialog, and a checkbox.
   - [ ] Each click takes the cursor out of the field. A click on another field or a list moves it there as before. Opening a dropdown or a menu while typing doesn't lose what was typed.
7. Memory page: draw an area, type a name without pressing Return, and click the page's background.
   - [ ] The area is kept under the typed name.

## 62. It Soft Locked (UX-9)
1. Load a game with no recipe, then pick one.
   - [ ] Without a recipe the panel shows neither **It Crashed** nor **It Soft Locked**. With one, both sit side by side under the crash guard line, and nothing is cut off at the panel's narrowest width.
2. Hover **It Soft Locked** in the panel and on Workshop > Safety.
   - [ ] The tooltip says it is for a game that still draws but doesn't answer, and that it goes back as It Crashed does.
3. Press **Corrupt**, play ten seconds, press **It Soft Locked**.
   - [ ] The game jumps back about two seconds; the message line says *Soft lock: went back …*.
4. Open Workshop > Safety and press **It Soft Locked: Go Back** there.
   - [ ] The last-crash text says *Soft lock (marked as soft locked) …*, the crash count went up by one each time, and the game went back again.
5. Press **It Crashed**.
   - [ ] The message says *Crash caught: went back …* again.

## 63. A bin on every line (UX-5)
1. With a recipe of two rules, look at the panel's **Rules**.
   - [ ] Each rule ends in a small bin; hovering it names the rule. Pressing one asks *Remove the rule "…"?*; No keeps it, Yes removes that rule and not the selected one.
2. Workshop > Recipe.
   - [ ] **Rules** has the same bin per rule, and no bin button beside the pencil and copy. Each line of **Also in This Recipe** (add a switch from Functions and a pin from the ROM page) has one; it asks before taking the line out.
3. Workshop > Moments, with two moments kept.
   - [ ] Each has a bin; it deletes its own moment after asking, whichever is selected. Play, rename and the folder button are as before.
4. Workshop > Memory: a named area with a rule and paint, an area kept for the game, and a fresh selection.
   - [ ] The area, its rule, its **Paint** line and the game's area each end in a bin that removes just that; the selection has none. There is no bin beside the heading.
5. Narrow the Workshop as far as it goes, and the panel.
   - [ ] The bins stay visible and the names shorten instead.

## 64. Keep Game on Top (UX-7)
1. Open a game and pick **View > Keep Game on Top**. Click another app (a browser).
   - [ ] The window stays where it was, at the same size, the game keeps running, and it stays in front of the other app.
2. Open the Workshop (F7), then the guide; open a rule editor, a confirm dialog (New Recipe with unsaved changes) and a file dialog (Save As…).
   - [ ] Each comes up above the game window and can be used.
3. With the Workshop open, turn **Keep Game on Top** off and on again.
   - [ ] The Workshop stays open at its place and size each time.
4. With it on, **View > Fullscreen** and back; toggle it once while full screen too.
   - [ ] The game fills the screen, comes back to its old size, and is still on top. (Not checked when it was built: full screen couldn't be entered in that session.)
5. Quit and start again; then turn it off, quit, start.
   - [ ] The item is checked and the window on top from the start; then off.

## 65. The paint eraser
1. Workshop > Memory, wram, Pixels. Draw an area, **Paint Mode**, paint a few strokes.
   - [ ] An eraser button sits beside Undo and Redo, only while painting; its tooltip explains it.
2. Press the eraser.
   - [ ] **Value** greys out and the painted bytes are marked on the picture. Drag over some of them: their marks go, the area's **Paint** count in the list drops, and the history says *Erased · N bytes of wram at …*. The bytes on the picture don't jump to another value.
3. Drag over bytes that were never painted.
   - [ ] Nothing is added to the history.
4. Cmd+Z, then Shift+Cmd+Z.
   - [ ] Undo puts the paint (and its marks) back; redo takes it off again.
5. Switch to rom, paint a small stroke on bytes the game doesn't run, **Apply Paint**, wait out the ten seconds. Press the eraser and drag over half of it.
   - [ ] The erased bytes show the clean game's values with the draft's tint; the bar says *N bytes drafted*. The game still has the paint.
6. **Apply Paint**.
   - [ ] The ROM page's changed and painted counts drop by the erased bytes; the history says *Applied*. Undo brings the paint back into the game.
7. Paint a stroke on the ROM without applying, then erase part of it.
   - [ ] The erased part leaves the draft; the drafted count drops.
8. Switch **Paint Mode** off and on.
   - [ ] The eraser is off again and Value is enabled.

## 66. The recipe without the Workshop (UX-8)
1. Open a game (a blank Untitled recipe) with the Workshop closed.
   - [ ] The *Start here* card mentions **+ Rule**; under it, **Rules** shows *No rules yet: + Rule adds one…*, with **+ Rule** and an arrow button at the heading's right.
2. Press **+ Rule**, make a rule, OK.
   - [ ] It's in the Rules table; Corrupt is enabled. The Workshop never opened.
3. Press the **⌄** beside Save.
   - [ ] A menu: New Recipe, Save As…, Share…, Import…; hovering each says what it does.
4. **Save As…** with a name, then **Share…** and **Import…** (cancel both dialogs), then **New Recipe**.
   - [ ] Save As adds the recipe to the list under its name; cancelling does nothing; New Recipe asks about unsaved changes first, then starts Untitled.
5. The arrow beside **+ Rule**.
   - [ ] The Workshop opens on its Recipe page.
6. Make the panel as narrow as it goes.
   - [ ] The recipe list, Save and the ⌄ still fit on one row; nothing scrolls sideways.

## 67. Reordering by dragging (UX-16)
1. On the Memory page (wram), draw two overlapping areas and name them *A* and *B*. Put a
   **Random value** rule on *A* and, with **+ Rule** on *A* again, a second one; one on *B*.
   - [ ] The list shows *A* with its two rules, then *B* with its rule.
2. Drag *A*'s second rule above its first.
   - [ ] They swap in the list, and on the Recipe page and in the panel.
3. Drag *A*'s rule onto *B*'s rule.
   - [ ] Nothing moves: a rule stays among its own area's rules.
4. Drag *B* above *A*.
   - [ ] *B* is listed first, and its rule is first on the Recipe page.
5. Save, load another recipe, load this one again.
   - [ ] The order is as you left it.
6. While corrupting, drag a rule: the run goes on (no restart).

## 68. A shape from a file (UX-17)
1. In the game's library folder, add to a recipe's `areas` an area with a `"shape"`, e.g.
   `{ "name": "blob", "target": "wram", "shape": { "row": 256, "runs": [ ["0x1010", "0x1013"], ["0x1110", "0x1117"] ] } }`,
   and a rule with `"area": "blob"` and a **Fill** op on a hotkey.
2. Load the recipe; open the Memory page on wram.
   - [ ] *blob* is listed as *12 bytes*; its rule is under it.
3. Corrupt and press the hotkey.
   - [ ] Only those 12 bytes change (watch them in the Hex view), not the bytes between the runs.
4. Open the rule in the full editor and press OK without changing From or To; save the recipe.
   - [ ] The file still has the `shape`.

## 69. Bending the picture (#88)
1. Load a game, play into a level, pick **Starter: Picture: shifted**, Corrupt.
   - [ ] The whole picture sits somewhere else, wrapped round the edges, sprites and status bar with it; it moves every four seconds and holds in between.
   - [ ] The game plays as normal: the controls work, the music goes on, nothing crashes.
2. **Back to Normal**.
   - [ ] The picture is right again at once.
3. **Starter: Picture: flip on a key**, Corrupt; press corruption hotkeys 1, 2 and 3, each twice.
   - [ ] Upside down, mirrored, stretched; the second press puts each back.
4. **Starter: Picture: slabs**, **seasick**, **wrong mode**, **roulette**, a while each.
   - [ ] Bands askew; a rolling wave; the game's graphics in another mode; a new surprise every four seconds. No crash in any.
5. **+ Rule**, **Memory: picture**.
   - [ ] **Area** lists every setting by name; hovering one says what it does; under it a line says the same for the one picked.
   - [ ] Picking **Mode** sets Lowest and Highest to 1 and 8. On another memory the settings aren't listed.
6. Workshop, **Memory** page, **Memory: picture**.
   - [ ] It shows as Hex, 47 bytes; *What's where* names them; the ones the recipe wrote are not 0. Back on wram it is Pixels again.
7. With a picture starter running, **Keep This Moment** (F8), then play it from the Moments page.
   - [ ] It plays back with the same bent picture.
8. Run a ROM starter and a picture starter's rules in one recipe until the guard steps back.
   - [ ] The Safety page never blames a picture rule; the picture is as it was at the checkpoint.

## 70. Pause and Play in the panel (UX-18)
1. Open a game with the panel showing.
   - [ ] Under the game's name: **Pause (P)** (or your Pause/Continue key), then Workshop and ?.
2. Press **Pause (P)**.
   - [ ] The game stops; the button says **Play (P)**; the state bar says *Paused · Play (P) starts it*; Emulation > Run is the way out too.
3. Press **P** on the keyboard, then use **Emulation > Pause** and **Run**.
   - [ ] The button follows each time (Pause while running, Play while paused).
4. In Settings > Shortcuts, set Pause/Continue to another key; close Settings.
   - [ ] The button shows the new key at once (and Corrupt and Keep This Moment show theirs). Clear the binding: the button says just **Pause**, and its tooltip says where to set one.
5. Close the game (or start without one).
   - [ ] The button is greyed.
6. A long game name, narrow panel.
   - [ ] The name is on one line, shortened in the middle; hovering shows all of it.

## 71. Strength maps (UX-19)
1. Load a recipe with two rules and press **Corrupt**.
   - [ ] Each rule has a **Map** button beside its strength; the rule names still fit.
2. Press **Map** on the first rule.
   - [ ] *Strength Map: <rule>* opens with *No inputs yet*; every control has a tooltip, every entry of Change its own.
3. **+ Input**; click **Unassigned**, **Map to a Key or Button…**, press **Q**.
   - [ ] The input says *Keyboard q*. Set Change to **Set while held**, value 100. Close.
4. In the game, hold **Q**, then let go.
   - [ ] While held the rule's slider shows 100 %; let go and it is back to what it was. The rule has the game pad icon; hovering its name says *Keyboard q*.
5. Open the map again; change it to **Add while held**, 0.5. Hold **Q** for two seconds.
   - [ ] The slider climbs about 30 a second, whole percents, and stops at 100.
6. Add an input, **Map to the Game Pad…**, pick **Any pad** and **R**, change **Subtract**, 25.
   - [ ] Each press of the game's R (whatever key it is on) lowers the strength by 25, down to 0; holding it does it once.
7. Escape while listening; the bin on an input; Unassign.
   - [ ] Escape leaves the input as it was; the bin removes the row; Unassign makes it *Unassigned* (it then does nothing).
8. **Save**, load the recipe again.
   - [ ] The map is still there (the recipe file has `strength_map`).
9. **Keep This Moment** while pressing the pad's R a few times, then play the moment back.
   - [ ] The strength moves the same way in the replay (pad inputs replay; key inputs don't).
10. While **Stop**ped, press the inputs.
    - [ ] Nothing moves: maps work only while corrupting.
11. Not held (UX-20): two entries on the pad's B: **Add while held** 1, and **Not held** ticked with **Subtract while held** 1.
    - [ ] While B is held the strength climbs; let go and it falls, every frame, between 0 and 100. Starting the run with B up doesn't count as a press.
12. One entry, **Not held**, **Add** 20, on a key.
    - [ ] Pressing the key does nothing; letting go adds 20. Hovering the rule's name says *Not held: …*.
13. Revert (UX-21): a rule on **vram** or **rom** (for example a vram *Add* every frame). Map **Right** to **Add while held** 1 and **Left** to **Revert while held**, 1, **by firing**. Corrupt a while with Right.
    - [ ] Holding Left the picture goes back towards normal, newest changes first, and the rule stops corrupting while held; let go and it corrupts again. Held long enough, it's back to normal (the ROM line says clean for a rom rule).
14. The same with **by byte**, and with a one-press **Revert** of 10.
    - [ ] By byte goes back a byte a step; each press of a one-press Revert puts back 10.
15. On a **wram** rule, open the map.
    - [ ] Revert and Revert while held are greyed; their tooltips say why. Every Revert tooltip warns that bytes changed since are left alone.
16. Tick and untick **Not held** on an entry, opening Change each time (UX-22).
    - [ ] Ticked, the choices read *Set while not held*, *Set on release*, *Add on release*, *Subtract on release*, *Add every frame not held*, *Subtract every frame not held*, *Revert every frame not held*, *Revert on release*, and their tooltips say *isn't held* or *release*; unticked, as before. The chosen one stays chosen.
17. Base strength on reset (UX-23): open the map of a rule with none, add an input (**Add while held**, 5, on a key).
    - [ ] *Base strength on reset* is ticked at the rule's strength. Set it to 10, corrupt and hold the key until the panel's slider is near 100, stop: it stays there. Start again: it's back at 10. Untick it, and a start keeps where it got to.

## 72. Find a value (#89)
1. Load a game with lives on screen (Pocky & Rocky, Goof Troop), play into a level. Workshop, **Find** page.
   - [ ] Only **Start** and **Is This Number** can be pressed; the line says *No search yet*.
2. **Start**.
   - [ ] *Remembered all 131,072 places*; the button now reads **Start Over**; the sidebar says *131,072 left*.
3. Play a few seconds without losing a life, **Stayed the Same**. Lose a life, **Went Down**. Repeat both until a handful are left.
   - [ ] The count drops with every answer; the list shows the places, and **Now** changes as the game does.
4. Pick the place that reads like the lives, set **Set it to** 9, **Set Now**.
   - [ ] The lives on screen become 9 (at once, or when the game next draws them). The Recipe page has no new rule or paint.
5. **Name It…**, type *Lives*.
   - [ ] *Kept as “Lives”*. In **+ Rule**, **Memory: wram**, **Area** lists *Lives*. Naming another place *Lives* is refused.
6. **Show in Memory**.
   - [ ] The Memory page opens on wram with that byte selected; **+ Rule** there, *Freeze*, and the lives never run out.
7. Back on **Find**: press **Went Up** when the number didn't.
   - [ ] *Nothing fits every answer*, in the warning colour; **Undo Last Answer** brings the places back.
8. **Start Over** with **A big number**, type the money or score, **Is This Number**; earn some, type the new number, **Is This Number**.
   - [ ] A two-byte place is found; **Show in Memory** selects two bytes.
9. Load another game.
   - [ ] The search is gone: *No search yet*.

## 73. Triggers, one bit, and Only while (#90)
1. Load a platform game (Super Mario World is the plan's example). Workshop, **Find**, **Look for**: *A flag: on or off (one bit)*.
   - [ ] The answers read **Turned On** and **Turned Off**; the number field is gone and **Is On** and **Is Off** are there.
2. **Start**. Stand still, **Stayed the Same**. Jump, and in the air **Is On** (pause the game if it is too quick). Land, **Turned Off**. Repeat with **Stayed the Same** often.
   - [ ] *Remembered all 1,048,576 bits*; the count drops; places read like *0x00072 bit 3*, and **Now** flips between 0 and 1 as you jump.
   - [ ] If nothing is left, it may not be a flag at all (Super Mario World's `$7E0072` is a number, 0 on the ground: look for *A small number*), or the game keeps it the other way round: **Undo Last Answer**, and use **Changed** in place of On and Off.
3. With one place selected, **Set it to** 1, **Set Now** while standing.
   - [ ] The game acts as if in the air for a moment (or whatever the flag means). Nothing else in that byte changed.
4. **Make a Trigger…**
   - [ ] The dialog says what the place is, *True while* starts as the bit is now, and **Make Trigger** is off until there is a name.
   - [ ] Named *Airborne*: *Made the trigger “Airborne”*. The same name again is refused.
5. Recipe page, **+ Rule**: Memory *cgram (palette)*, *Random value*, **Every** 1 frames, **Only while**: *Airborne*.
   - [ ] **Only while** lists *Always*, *Airborne* and *Not Airborne*, each with a tooltip saying what it reads.
   - [ ] The rule's line ends *, while Airborne*. With **Corrupt** on, the colours go wild only while in the air.
6. Edit the rule: **Only while**: *Not Airborne*.
   - [ ] Now the colours change only on the ground.
7. Edit it: When *Once, when the run starts*.
   - [ ] **Only while** is greyed.
8. Back on Find, the same place selected: **Name It…**, *Airborne flag*. **+ Rule**: Memory wram, **Area**: *Airborne flag*.
   - [ ] **Bits** reads *Only bit N* and is greyed; the rule's line says *(bit N)*.
   - [ ] *Fill with a value* 0, every frame: the flag never turns on, and the game otherwise plays as before.
9. A rule on a typed range with **Bits**: *Only bit 0*, *Random value*, on a place you can see (a counter on screen).
   - [ ] The number only ever changes by one: its other bits are left alone.
10. Close the app, open the game's folder in the library.
    - [ ] `triggers.json` has *Airborne*; `regions.json` has *Airborne flag* with `"only_bits"`.
    - [ ] Deleting the trigger from the file by hand, then editing the rule: **Only while** says *(this game has no such trigger)*, and the rule doesn't fire.

## 74. Triggers in strength maps (#91, #92)
1. Make a trigger as in section 73 (*Airborne* on a platform game). A recipe with one rule on **cgram (palette)**, *Random value*, every frame, strength 0.
2. The rule's **Map**, **+ Input**, **Unassigned** ▸ **Map to a Trigger** (#92).
   - [ ] The submenu lists the game's triggers by name; hovering one says what it reads (*Held while wram 0x00072 bit 3 is 1*). On a game with no triggers it is greyed and its tooltip points to Find's *Make a Trigger…*.
3. Pick *Airborne*, Change **Add every frame true**, 1. **+ Input**, *Airborne* again, tick **Not held**, **Subtract every frame false**, 0.5.
   - [ ] The Change choices say *true* (unticked) and *false* (ticked): *Set while true*, *Add when it turns true*, *Revert every frame false*…, each with a tooltip in the same words. Mapping a key in place of the trigger brings back the key words, and keeps Not held.
   - [ ] The rule has the game pad icon; hovering its name says *Trigger: Airborne, Not: Airborne*.
3. **Corrupt**, and jump about.
   - [ ] The rule's slider climbs while in the air (about 60 a second) and falls half as fast on the ground; the colours follow.
4. Close and open the rule's **Map** again.
   - [ ] The inputs read *Trigger: Airborne* (the second with **Not held** ticked); changing a value works and the input stays the trigger. **Map to a Key or Button…** is not greyed in the rows it opened with. Every control has a tooltip.
5. Change the first entry to **Add when it turns true**, 20.
   - [ ] Each jump adds 20 once, at take-off. Starting a run while in the air doesn't add.
6. **Keep This Moment** while jumping, then play it back.
   - [ ] The strength moves exactly as it did (a trigger replays, unlike a key).
7. Rename the trigger in `triggers.json` by hand and reload.
   - [ ] The map does nothing (the strength stays), also the Not held entry; in the map both inputs say *(this game has no such trigger)*.

## 75. Games without a frame interrupt (Star Wing)

Needs Star Wing (Starwing or Star Fox) or another SuperFX game. Plan:
`2026-12-21-frame-interrupt-plan.md`.

1. Open Star Wing, start a game, and load a live ROM recipe (the example *Live ROM drip*
   in `docs/corruption/examples/rom-live-drip.json`, or any rule on ROM with *Every N
   frames*). Make sure **Catch crashes and go back a few seconds** is ticked on the Safety
   page, then press **Corrupt (F7)** and play for a minute.
   - [ ] No *Crash caught (frame interrupt off for 5.0 s)* message 5 seconds after each
     change, and no jump back. (Before the fix it came after every change, and the guard
     finally gave up.)
   - [ ] The game's `journal.<you>.jsonl` gets no new `nmi_off` lines.
2. Corrupt hard enough to break it (Workshop > Recipe: raise the rule's strength, or press
   **It Crashed**).
   - [ ] A real crash (a stopped CPU, a frozen or black screen while you press buttons) is
     still caught, and **It Crashed** still goes back.
3. In Super Mario World (or any game that isn't SuperFX), go through QA 7 step 1.
   - [ ] Crashes are caught as before, *frame interrupt off* included.

## 76. Bending the sound (#93)
1. Load a game with music, app sound on. Workshop, **Sound**.
   - [ ] The bars move with the music, and *sound N* says what each voice plays. The line at the top says *As the game plays it.*
2. Drag **Pitch** left and right, slowly, without letting go.
   - [ ] You hear it as it moves, without clicks; the words follow (*2.5 semitones down*); the blue goes from the middle. **Undo** takes the whole drag back.
3. Try every slider under **Whole sound**, one at a time; put each back with its arrow.
   - [ ] Each does what its tooltip says, and with all of them back the game sounds as before. The game plays on normally throughout.
4. **Only** on voice 1, then 2, then untick.
   - [ ] You hear that voice alone; unticking brings the others back, as they were (a voice you had switched off stays off).
5. Voice with the melody: **Instrument** up a few steps.
   - [ ] From the next note it is another of the game's instruments, never plain noise. Hovering *sound N* says which one the game asked for.
6. **Echo: Loudness**, then **Comes back** to the far right, then **Loudness** back.
   - [ ] A long echo that still dies out; it never grows by itself.
7. **+** beside Pitch (with the slider at 2 semitones down).
   - [ ] The rule editor opens on *sound*, *Whole sound: pitch*, Random from 2 semitones down to as the game set it, in words. No address, Shape or Bits rows. OK: with **Corrupt** on, the slider moves by itself and says *(a rule)*.
8. In that editor: open **Setting**, then change **Memory** to wram.
   - [ ] The settings are under headings (Whole sound, Voices, Notes, Echo, Several at once), and the arrow keys step over the headings. Memory can be changed straight away, and the address rows come back.
9. **Save**, load another recipe, load this one again, **Corrupt**.
   - [ ] The settings come back. The Recipe page lists them under **Also in This Recipe** (*3 sound settings*); its bin takes them out.
10. **Back to Normal**.
   - [ ] The sound is the game's own; the Sound page says the recipe's settings come back with Corrupt.
11. Move a slider, then press **It Crashed**.
   - [ ] The game goes back, and the slider stays where you put it.
12. Mute the app (Settings, Sound), pause, close the game.
   - [ ] The line at the top says each time why you hear nothing; without a game everything is greyed.
13. Each **Sound:** starter for half a minute.
   - [ ] As its note says. No crash, no roar.

## 77. After the bug sweep (2026-12-22)
1. New Recipe, add a rule, then File > Open another ROM. Cancel; again with Don't Save. Then the same with quitting.
   - [ ] It asks each time. Cancel stays, with the recipe as it was.
2. Save an Untitled recipe as *My recipe*. New Recipe, add a rule, Save.
   - [ ] It offers *My recipe 2*. Typing *My recipe* asks before it replaces the first.
3. Corruption menu, **Start Games Paused** on. File > Open a game.
   - [ ] It waits before its first frame, and Run in the panel starts it. Off again: a game opened while another was paused runs.
4. Quit with the panel open, start again.
   - [ ] The panel is there.
5. Map a rule's strength to a key (*Add while held*), hold it, click in the Workshop, let go.
   - [ ] The strength stops climbing. Hold a direction in the game and do the same: the character stops.
6. While a game runs fast: paint on *cgram* and *vram* in long strokes, and drag sound sliders.
   - [ ] Smooth, no torn picture, no hang.
7. Workshop, Functions, on a game with no library data yet; leave it open and play.
   - [ ] The functions show up by themselves. Open another game: the list is that game's, and an open Change It window closes.

## 78. State variables and state jumps (#28, #33)
1. A game with no `states.<you>.json` yet (Goof Troop is good): play five minutes without corrupting: title, a menu, a level, some enemies.
   - [ ] The ROM page says *N state variables found, in N places of work RAM*. The library's game folder has `states.<you>.json` after a minute.
2. Memory page, *wram*, Colour by **States**.
   - [ ] A few bytes are lit. Hover one: *picks which routine the jump at $82:… runs, one of N (values seen: 0, 2, 4…)*. For another memory, States is greyed and says why.
3. New Recipe, Add Rule…, *wram*, What **Jump to another state**.
   - [ ] It is under *States: work RAM only*. **Variable** lists each jump with places and states; *How* says *Variables each time*. Choose *vram* under Where: it goes back to Random value and says why.
4. Same on a game never played before.
   - [ ] The page says *No state variable found in this game yet…* and Variable is greyed. Corrupt does nothing until some are found, and then starts by itself.
5. Load the **State jump** starter, Corrupt, play for some minutes.
   - [ ] Things happen that belong to the game but at the wrong time. Few crashes; the guard catches those.
6. A rule on one Variable after the other, every 2 s.
   - [ ] You can tell some apart: enemies, the player, the game's mode.
7. While it runs, note the number on the ROM page; stop with Back to Normal and play on.
   - [ ] The number doesn't grow while corrupted; after Back to Normal it can again.

## 79. Time echo (#94)
1. Load the **Sprites late** starter in a game with a character you steer, Corrupt.
   - [ ] After half a second every sprite trails half a second behind; the background and the game don't.
2. Edit its rule. Set **How long ago** to 2 s.
   - [ ] The line at the bottom says *back to 2 s ago*, and the sprites trail by 2 s.
3. In the same rule, pick **rom** under Memory.
   - [ ] What goes back to Random value and a line says why. In the list, *Time echo* is greyed for the ROM and its tooltip says why.
4. Memory page, *vram*: draw a rectangle on some tiles, **+ Rule**, *Time echo*, 3 s, every 180 frames. Walk into another room.
   - [ ] Every 3 seconds, tiles of a moment ago come back there.
5. A crash with an echo on *wram*: press **It Crashed**.
   - [ ] It goes back and plays on, and the echo goes on.

## 80. Hold a function off (#95)
1. Settings, General: untick **Pause emulation when window is not focused**. Corrupt with an empty recipe, Workshop, Functions. Select a busy function and hold **H**.
   - [ ] It goes off at once, its Off box is ticked while you hold, and the line says so. Let go: it's back.
2. Hold H and press the arrow down a few times.
   - [ ] One at a time: each comes back when the next goes off.
3. Hold **Hold to Turn Off (H)** with the mouse, then drag off the button and let go.
   - [ ] The same, and it's back.
4. Hold H and switch to another window (Cmd+Tab); again and close the Workshop.
   - [ ] The function is back both times.
5. Hold H on one that stops the game for good, let go, press **It Crashed**.
   - [ ] The game goes back and plays on, and the function is on.
6. Tick the setting again and hold H.
   - [ ] The line says the game is paused and which setting to change.
7. The recipe after all this.
   - [ ] Not edited: no switch in it.

## 81. Work RAM by behaviour (#96)
1. Open a game and at once Add Rule…, *wram*, Random value.
   - [ ] **Aim (work RAM, by what the game does)** has five boxes without numbers, and says to let the game play for 5 seconds.
2. Cancel, play 10 seconds, open it again.
   - [ ] Each box has a number; together they are the size of the place. Change From and to: the numbers follow.
3. Tick **Smooth** only, 1 byte every 30 frames, OK, Corrupt, and play.
   - [ ] Things that move or fade go wrong. The rule's line says *only smooth bytes*.
4. The same with only **Counter**, then only **Flag**.
   - [ ] They feel different from each other.
5. Pick *Fill* under What; then *vram* under Memory.
   - [ ] The boxes go away both times.

## 82. No false black screens (Star Wing, Chrono Trigger)
Plan: `2026-12-23-black-screen-plan.md`. Needs one of the two games.
1. Play with a mild recipe (3 random *wram* bytes every 30 frames), **Catch crashes and go back a few seconds** ticked, and keep pressing buttons for a minute.
   - [ ] No *Crash caught (black screen for 8.0 s…)* while there's a picture, and no jump back every 8 seconds.
2. Corrupt harder until the screen goes black for good, and keep pressing buttons.
   - [ ] After about 8 seconds the guard goes back.

## 83. Still screens aren't crashes
Plan: `2026-12-23-still-screens-plan.md`.
1. Play Super Mario World with a mild recipe (3 random *wram* bytes every 30 frames) and **Catch crashes and go back a few seconds** ticked. Pause with Start, then press the arrows and other buttons for 20 seconds, but not Start.
   - [ ] No *Crash caught (picture frozen…)*, and the game is still paused. Start goes on with the level.
   - [ ] No sound or picture from the buttons the app tried.
2. The same at a text box in an RPG (Chrono Trigger, Lufia), without pressing A.
   - [ ] The same text stays, and nothing jumps back.
3. Corrupt hard until the game really hangs, and press buttons.
   - [ ] After about 5 seconds it goes back, as before.

## 84. The Triggers page (UX-25)
Plan: `2026-12-20-memory-triggers-plan.md`. Super Mario World is the example; any game works.
1. Load the game, Workshop, **Triggers**.
   - [ ] With none: it says how to make one, and only **+ Trigger** is there.
2. **+ Trigger**. Address `$7E0072`, *A small number*, *the number is above* 0, name *Airborne*.
   - [ ] The line at the bottom says what it holds, and changes as the game runs.
   - [ ] Leaving the address field turns it into `0x00072`. **Make Trigger** is off until there is a name.
3. Jump about with the page open.
   - [ ] *Airborne* reads *true* with a filled mark in the air, and *false* with an empty ring on the ground. (Measured in M5: 0B and 0C going up, 24 coming down, 00 on the ground.)
4. Give a rule **Only while**: *Airborne*, and another a **Map** input *Trigger: Airborne*. Save the recipe. On the Triggers page double-click *Airborne*, name it *In the air*, **Save**.
   - [ ] Both rules now say *In the air* and still work, and the recipe isn't marked unsaved. Loading it again: the same.
5. The bin on *In the air*.
   - [ ] It asks, and names the recipe. After **Yes**, the rule editor says *this game has no such trigger*.
   - [ ] Making a trigger called *In the air* again brings both rules back.
6. **Show in Memory**.
   - [ ] The Memory page opens on that byte.
7. Name a two-byte area (Memory page, **Keep for This Game**), then **+ Trigger** and pick it under **Place**.
   - [ ] The address is greyed and *A small number* can't be picked.

## 85. Mario in the air (memory triggers, M5)
Plan: `2026-12-20-memory-triggers-plan.md`, *How M5 went*. Needs Super Mario World.
1. **⋯ > Import…** `docs/corruption/examples/super-mario-world/mario-in-the-air.s9xrecipe`, which brings its trigger *Airborne*, then **Corrupt**.
   - [ ] Standing and walking: the picture is clean and the rule's strength is 0.
2. Jump, high and long.
   - [ ] The background breaks up more the longer you are in the air, and you can still see Mario.
   - [ ] After landing it mends within about a second, and stays clean while you stand.
3. Jump again and again without stopping.
   - [ ] It gets worse from jump to jump, and mends when you stop.
4. Swim, climb and ride Yoshi (not measured).
   - [ ] Write down what the Triggers page says *Airborne* holds in each.

## 86. A recipe brings its triggers (memory triggers, M6)
Plan: `2026-12-20-memory-triggers-plan.md`, *How M6 went*. Any game; two library folders.
1. Make a trigger *Low* (section 84) and a rule with **Only while** *Low*. Save the recipe and **Share…** it.
2. On the Triggers page, delete *Low*.
   - [ ] The panel says *No trigger called Low in this game* under the rules, in the warning colour. Clicking it opens the Triggers page.
3. **Import…** the file.
   - [ ] The message says it brought the trigger *Low*; the notice is gone; *Low* is on the Triggers page and the rule fires while it's true.
4. Change *Low* to another address, and **Import…** the file again.
   - [ ] The message says your own *Low* means something else and theirs is *Low 2*. Yours is unchanged, and the new recipe's rule says *Low 2*.
5. **Import…** once more.
   - [ ] No *Low 3*: it uses *Low 2*.
6. Choose the other library folder, load the game, **Import…** the file.
   - [ ] Recipe and trigger are both there and work.
7. Keep a moment while the rule is running, then **Explore** it (Workshop, Moments).
   - [ ] Finds based on the recipe show the rule at work.

## 87. Viewers: chat runs the corruption (#54)
Plan: `2026-12-28-viewers-plan.md`. A recipe with buttons, such as the starter *Pointer roulette*.
1. In a terminal: `tools/viewers_backend.py`. Workshop, **Viewers**: address `ws://127.0.0.1:9000`, tick **Listen to another backend**, **Corrupt**.
   - [ ] The page says *Connected.* and *Listening.*; the sidebar says *listening*. The terminal lists the recipe's buttons.
2. Type `Ann: !1`, then at once `Bo: !chaos 30` in the terminal.
   - [ ] The button's effect happens at once, Chaos moves about 5 s later, and the panel says who did each. Each gets *waiting*, then *done*.
3. `Ann: !normal`, then `mod Mo: !normal`.
   - [ ] Ann is refused; Mo's happens at once.
4. **Commands run: By vote.** `Ann: 1`, `Bo: !chaos 80`, `Cy: 1`.
   - [ ] The page shows both with their votes and the seconds left; button 1 wins.
5. **Pause Viewers**, say something, click it again.
   - [ ] Nothing happens while paused.
6. Stop the script and start it again.
   - [ ] The page says it is trying again, with the seconds, and connects by itself.
7. A real Twitch channel: type its name, tick **Listen to Twitch chat**, and write `!1` in its chat from any account.
   - [ ] *Connected.* within a few seconds; the button is pressed. The channel's own account can do everything, a viewer only what *Everyone* may.
8. A channel that doesn't exist.
   - [ ] After about 10 s it asks whether the name is spelled right.
9. Quit and open the app.
   - [ ] The settings are as they were, and it connects by itself.

## 88. Surprise Me (UX-27)
1. Open a game with no recipe loaded. Press **Surprise Me** under *Start here*.
   - [ ] A starter loads and runs at once; the message says which. Something shows or sounds wrong within about 10 seconds.
2. **⌄ > Surprise Me**, five times.
   - [ ] Never the same one twice in a row, and never one that needs a button or changes the ROM.
3. **Back to Normal**.
   - [ ] The game is as before the last one started.
4. Add a rule to it, then **Surprise Me**.
   - [ ] It asks about the unsaved changes; Cancel leaves everything.

## 89. Try a rule in its editor (UX-28)
1. While playing, **+ Rule**: *vram*, a random value, 200 bytes. Press **Try**.
   - [ ] The picture changes at once, the game plays on behind the window (also with *Pause emulation when window is not focused* on), and a line says how many bytes changed.
2. **Try** again.
   - [ ] The last change is gone and there is another.
3. **Cancel**.
   - [ ] The change is put back (except what the game has redrawn itself), and the game pauses if it did before.
4. The same on *rom*, a big count, until it crashes.
   - [ ] Within ten seconds the game is back at just before the try, and the window says it crashed. The ROM line in the panel says it's clean.
5. Pause the game with **P** first, then **Try**.
   - [ ] The line says the game is paused; it stays paused.
6. Pick *Time echo*.
   - [ ] **Try** is grey and its tooltip says why.

## 90. The Area list follows the memory (UX-29)
Needs a game with areas in two memories, such as one drawn in *vram* and one in *wram* on the Memory page.
1. **+ Rule**, Memory on *wram*, open **Area**.
   - [ ] Only the *wram* areas are there. With *vram* picked, only those; with a memory that has none, the Area row is gone.
2. Pick an area, then another **Memory**.
   - [ ] Area is back on *Custom range* (the row is gone if the new memory has no areas), the fields hold all of the new memory, and **Shape** and **Bits** are back to normal.
3. On a Mac: open **What** with *vram* picked, and hover an entry.
   - [ ] No code options in the list, not even grey ones; the entry's tooltip shows.
4. On the Memory page, *vram* picked, open **Highlight**.
   - [ ] Nothing that only the ROM or *wram* has, not even grey.

## 91. Contrast in the Pixels view (UX-30)
1. Memory page, **Pixels**, *wram*, **Colour by** *Activity*.
   - [ ] Bytes at 255 are fully white and 0 is black; the shades between are easy to tell apart.
   - [ ] What the game changes still stands out in orange, also where the bytes around it are white.
2. The same on *vram* and *rom*, with *Hits*, *Danger* and *Code*.
   - [ ] The marks are easy to see; area outlines and names too.

## 92. Calmer overlays (UX-31)
1. Memory page, *wram*, each of **Hex**, **Pixels** and **Tiles**, **Colour by** *Activity*, then *Reads*.
   - [ ] The strongest marks are half see-through: the byte's shade, number or picture shows under them.
2. Stand still in the game after moving.
   - [ ] What stopped changing fades over about five seconds, then is quite gone, with no tint left.
3. *rom*, **Colour by** *Live*.
   - [ ] What the game no longer uses fades over three seconds.

## 93. The picture stays put (UX-32)
Memory page, **Pixels**, *rom*, **Row: Auto**, the Workshop at its usual size and then as narrow as it goes.
1. Move the mouse slowly over code, tables and empty parts.
   - [ ] The text under the picture changes; the picture doesn't move, resize or change its row width.
2. Pick an area, turn **Paint Mode** on, paint, erase, undo, **Apply Paint**, turn it off.
   - [ ] The picture stays exactly where it was all the way. **Value** and **Brush** are in the bar above it, with undo and the eraser.

## 94. Reset and keep corrupting (UX-33)
A recipe with painted ROM bytes, a rule on *picture* and one on *rom*. Press **Corrupt** (the game starts over, since the ROM is painted) and let it get messy.
1. Press the round arrows in the *picture* rule's row.
   - [ ] The picture is straight at once and starts bending again. The ROM line still says bytes changed.
2. Press **Reset to Normal and Continue Corrupting**.
   - [ ] The game plays on where it was, no reset. The ROM line drops to clean and counts up again; the bar still says *Corrupting*, its clock goes on, and the strengths haven't moved.
3. Add a rule on *wram*.
   - [ ] Its arrows are grey, and hovering says why.
4. Press **Stop**.
   - [ ] The big button greys; a rule's arrows still put its changes back.

## 95. Corrupt without a reset (UX-34)
1. Pick a recipe with only live rules.
   - [ ] There is no *Start by resetting the game* in the panel.
2. Pick one with painted ROM bytes, play into a level, untick **Start by resetting the game**, press **Corrupt**.
   - [ ] The game plays on in the level, and the ROM line says bytes changed. What it reads all the time looks or acts wrong at once.
3. Play on, then press **Back to Normal**.
   - [ ] You're where you pressed Corrupt, with a clean ROM.
4. Tick it again and press **Corrupt**.
   - [ ] The game starts over.
5. Untick it, **Save**, pick another recipe and come back.
   - [ ] It's still unticked.

## 96. Addresses from a RAM map (UX-35)
1. Memory page, *vram*. Copy `$7E160E-$7E1619` from somewhere, paste it into **Go to**, press Enter.
   - [ ] The page switches to *wram* with 12 bytes picked. The line under them says `0x0160E to 0x01619 (12 bytes)` and `$7E160E-$7E1619`. **+ Rule** works on them.
2. The same with `$7E160E`, `7E:160E+12` and `$7E160E 12 bytes`.
   - [ ] One byte, then twelve, twelve.
3. Type `0x30000`, then `$7E160E $7E1619`.
   - [ ] The line says it's past the end, then that it isn't an address. What was picked stays picked.
4. Rule editor, **Memory** on *rom*, **Custom range**: paste `$7E160E-$7E1619` into **From**.
   - [ ] Memory becomes *wram*, From `0x0160E`, to `0x01619`, at once.

## 97. An area's name and size are typed apart (UX-36)
1. Memory page: double-click an area's name, type another, press Return.
   - [ ] It's renamed; its size is as it was.
2. Double-click its size, type `lots`, press Return.
   - [ ] The line under the picture says why not; name and size are as they were.

## 98. Type an area's size (UX-37)
1. Paste `$7E0072` into **Go to**, then double-click **1 byte** on the selection's line, type `9`, press Return.
   - [ ] 9 bytes are selected: `$7E0072-$7E007A`.
2. Name it, add a rule, then type `$20` as its size.
   - [ ] 32 bytes, still picked and outlined; the rule editor's From and to show the new range.
3. The same with a rectangle drawn in **Pixels**: `16 x 8`, then `12`.
   - [ ] The rectangle changes shape; `12` is refused with what to type instead.
4. Type `99 MB` on an area.
   - [ ] It goes to the memory's end, and the line says so.
5. An area with a bookmark (kept for the game) that a recipe uses.
   - [ ] It asks, naming the recipes. No leaves it. Clicking away instead of pressing Return leaves it too.
6. A flag ("bit 3").
   - [ ] Its size doesn't open.

## 99. Once, as a trigger turns true (UX-38)
Super Mario World with *Jumping* (`$7E0072` is one of `$0B, $0C`) is the example.
1. A rule on the ROM, **When**: *Once, each time a trigger turns true or false*, *Jumping turns true*. Corrupt, and jump.
   - [ ] The rule fires once a jump, not for as long as Mario rises. Nothing happens on the ground.
   - [ ] **Only while** is greyed for such a rule.
2. *Jumping turns false*.
   - [ ] It fires as he starts to fall instead.

## 100. A trigger on several values (UX-39)
1. Triggers page, **+ Trigger**, `$7E0100`, a small number, *the number is one of*, `$0F-$13`. Name it *Loading a level*.
   - [ ] Leaving the field tidies the list; the line below says whether it's true now.
   - [ ] Enter a level: it is true while the level loads, and false once you play.
   - [ ] Nonsense in the list says what's wrong, and **Make Trigger** is off.

## 101. A trigger resets everything (UX-40)
1. In the panel, **Map** beside **Reset to Normal and Continue Corrupting**, **+ Input**, *Loading a level* (section 100). Corrupt the ROM and the picture, then enter another level.
   - [ ] Both are clean as the level loads, once, and the rules go on from there.
   - [ ] The Map button has the game pad icon, and its tooltip names the trigger.
2. A key as another input.
   - [ ] Pressing it does the same. Saved and loaded again, both are still there.

## 102. The Script page (UX-41)
1. Workshop, **Script**, **Examples**, **Every Third Time**.
   - [ ] It uses the game's jump trigger if there is one, and says *In use*. The sidebar says *in use* too.
2. Give a rule **When**: *Every third turns true*. Corrupt, and jump a few times with the page beside the game.
   - [ ] *count* goes 1, 2, 0; *Every third* says how many times. The rule fires on every third jump.
3. Break a line.
   - [ ] The line is marked, the message says which and why, and the counting goes on as before.
   - [ ] Mended, the mark goes and the count starts over.
4. Type a block by hand.
   - [ ] Return keeps the depth; `end` and `else` step back. **Insert Trigger** on an empty line makes a block.
5. Save, load another recipe and come back; share it and import it in another library.
   - [ ] The script comes along, with the game's triggers it listens to.
6. Load a recipe from before today.
   - [ ] The page is empty, and the recipe works as it did.
7. Light and dark, on the Mac's own style (`TOUR_PLATFORM=cocoa`).
   - [ ] The text is in a fixed-width font, the words are bold and notes quiet but readable.

## 103. New seed every start (UX-42)
A recipe with a saved moment and a rule on *Random value* shows it best.
1. In the panel, untick **Always new** (as every recipe starts). **Corrupt**, watch, **Stop**, **Corrupt**.
   - [ ] The same run again, and the same seed.
2. Tick it. **Corrupt**, **Stop**, **Corrupt**.
   - [ ] Another seed each time, and another run. The recipe isn't marked *unsaved* by that, only by the tick.
3. Save, load another recipe and come back.
   - [ ] The box is still ticked, and loading rolled a new seed too.
4. **Stop** after a run you liked, untick it, **Save**, load the recipe again.
   - [ ] That run's seed, and the same run from the saved moment.
5. Tick it, then type a seed and press Enter.
   - [ ] The tick goes off, and **Stop**, **Corrupt** uses the typed seed.
6. With it ticked, keep a moment (the star), and play it twice.
   - [ ] The same both times.

## 104. Run a function twice (#97)
Goof Troop, in a level, corruption on. Workshop, **Functions**, a function that runs every frame, **Change It…**
1. Select the first line, *the whole function*, choose **Twice**, press **Apply**. Try a few functions.
   - [ ] For some, something in the game goes faster or happens twice. *Now* says *runs 2 times*.
2. Select the line of its first instruction and press **Apply**.
   - [ ] It says that the whole function running again is in the way.
3. Choose **4 times**, **Button 5**, **Keep in Recipe**. Press button 5 in the panel a few times.
   - [ ] It goes on and off, and the game plays on.
4. Open a function whose code begins with a branch.
   - [ ] There is no such line; the text above the table says why it can't run twice.

## 105. What did that? (#98)
Run *Code drip* or another live ROM recipe until something looks odd, and press **F8** (Keep This Moment).
1. Workshop, **Moments**, select it, **What Did That?** Play on meanwhile.
   - [ ] The line counts playbacks and the changes left. The game doesn't stutter.
   - [ ] It ends with one or a few changes, each with its address, what it was and became, and when.
2. **Play Just That.**
   - [ ] The same thing goes wrong at the end.
3. **Keep as Recipe**, pick it in the panel, **Corrupt**.
   - [ ] It starts from the moment's start, with only that changed.
4. Ask about a moment where nothing was corrupted.
   - [ ] It says there's nothing to explain.

## 106. On a note (#99)
1. Load a game with music, **New**, *Picture: dance*, **Corrupt**, with the sound on.
   - [ ] The picture jolts with the music, and stands still when nothing plays.
2. Workshop, **Sound**: note the instrument number of the drum. Edit the first rule, **When**, *Any instrument* to that number.
   - [ ] It only jolts on the drum.
3. Make a rule in work RAM or the ROM fire **On a note**, *Every 8 notes*.
   - [ ] The line says *every 8 notes*, and the rule fires.
4. Rewind or let the guard go back.
   - [ ] The rule goes on in time.

## 107. Save as GIF (#100)
1. Keep a moment (**F8**), Workshop, **Moments**, select it, **Save as GIF**, *The Moment*. Play on meanwhile.
   - [ ] It asks where, offering Downloads and the moment's name. The game doesn't stutter.
   - [ ] The line under the buttons says it was saved, and its size.
2. Open the file in a browser and send it to a phone.
   - [ ] It plays at the game's speed, sharp, again and again.
3. *Beside It Without the Changes*.
   - [ ] Two pictures: the left one is the same play without the corruption.

## 108. Follow a value (#102)
Goof Troop (USA), first beach, one player. `0x00111` in work RAM is how far right you are, `0x00114` how far down.
1. **+ Rule**, Memory **picture**, Setting **Lean**, What *Follow a value of the game*, address `0x111`, -40 to 40. OK, **Corrupt**, walk left and right.
   - [ ] When reads *every frame*. The picture leans one way at the left edge and the other at the right.
2. **+ Rule** on wram `0x211` following `0x111` *Scaled*, 216 to 40; another on `0x214` following `0x114`, *The same value*.
   - [ ] The man in the straw hat walks as your mirror image.
3. Change the first to *Only its movement*, Times -1.
   - [ ] The fields for lowest and highest go away, Times appears.
4. Name a value on the Find page, then open the rule again.
   - [ ] The name is under **Follow**, and picking it hides the address.

## 109. Where am I? (#103)
Any game, standing where you can walk. Workshop, **Find**.
1. **Moves Left and Right.**
   - [ ] At once a short list, with a line naming the likeliest. The game doesn't jump and no sound is heard.
2. Select the first, walk about, then **Set Now** with another number.
   - [ ] *Now* follows you, and Set Now moves you.
3. **Follow It…**, OK, **Corrupt**.
   - [ ] The rule editor opens with the picture's lean, and the picture leans as you walk.
4. Do 1 with the game paused in the app, and in a text box of the game.
   - [ ] Paused in the app it still answers. In the text box it says it found nothing, and why.

## 110. Characters (#104)
Goof Troop, first beach (or any scene with people in it). Workshop, **Characters**.
1. **Who Is Here?** and keep playing.
   - [ ] A percentage counts up, the game plays on without a stutter you'd mind, no odd sounds.
   - [ ] The list shows the right pictures, and *You* is you.
2. Pick the man in the hat, **Mirrors You**, **Corrupt**, walk about.
   - [ ] He walks as your mirror image. The recipe has two more rules, named for it.
3. **Holds Still** on yourself.
   - [ ] You can't leave the spot.
4. Pause the game in the app and look again.
   - [ ] It still finishes.
5. Go to another room.
   - [ ] The rules act on whoever is kept there now, or nobody. Looking again gives the new people.

6. Drag the man in the hat around in the picture (#129).
   - [ ] He follows the mouse, in the picture and in the game window, and the game plays on meanwhile.
   - [ ] Let go in a movement: he flies on a little. Hold still first and he's just put down.
   - [ ] Move the mouse out of the picture: the game pauses again, if it does that when it isn't in front.
7. Drag yourself through a wall, then walk.
   - [ ] You walk on from there. The box follows you.
8. Click the picture and press an arrow key.
   - [ ] The one picked moves a little that way.
9. F8, then play the moment back.
   - [ ] It does all of it again.
10. Pick the man in the hat, **What Else Could It Be?…** (#130).
   - [ ] Pictures come one by one, each unlike the others, while the game plays on.
11. Pick a picture, **Do It Once**. Then another, **Keep It So**.
   - [ ] It happens in the game. The second adds a rule to the recipe, named for the character.
12. **Undo Last** twice.
   - [ ] The rule is gone, and he is himself again or nearly: what the game did meanwhile stays.
13. Pick yourself, **What Could It Do?…** (#131).
   - [ ] The window says "What could you do?", and the pictures differ where you stand, not all over.
   - [ ] **Make It Happen**: it does, and the change is in the recipe.
   - [ ] Close it, then **What If…** on the Functions page: it's about anything again.

## 111. Skipped beats (#105)
FF6's opening (or any game with text), then **Functions** in the Workshop, corruption on.
1. Pick a busy function and pull **Skip** to 50%.
   - [ ] What it does gets slower or unreliable; *In play* says *skips 50%*; the box in **Off** doesn't flicker.
   - [ ] The recipe has a rule named *skip …*, and its Strength in the panel is the slider's.
2. Pull it back to the left.
   - [ ] It works as before and the rule is gone.
3. **Protect** the function, then Skip.
   - [ ] It is still skipped.
4. Give that rule a strength map (a pad button sets 100%).
   - [ ] Holding the button turns the function off, letting go doesn't leave it off.

## 112. What do they do? (#106)
A game with something going on (Goof Troop's first beach), **Functions** in the Workshop. Corruption can be off.
1. **What Do They Do?** and keep playing.
   - [ ] The button counts up, the game goes on without a stutter you'd mind and no odd sounds, done in 10 to 20 s.
   - [ ] *Without it* fills in from the busiest down.
2. Choose **Does something**, go down the list.
   - [ ] Two pictures beside the settings, and you can see what differs.
3. Corrupt, tick **Off** on one of them.
   - [ ] The game does what the picture said.
4. Pause the game in the app, and again.
   - [ ] It still finishes.
5. Load another ROM.
   - [ ] The column is empty.

## 113. Only the ones that show (#107)
Load a game, play to a place with something going on.
1. **Starter: Skipped beats**, Corrupt, play on.
   - [ ] Nothing for ten seconds or so (the journal says it's finding out), then things blink, slip and lose letters.
   - [ ] Hardly a rollback.
2. Open the rule: **Pick from** says *The ones that show something*. Set it to *The 64 busiest*.
   - [ ] Rougher: more rollbacks.
3. Start it on a title screen.
   - [ ] When it finds none it tries again by itself, about every 20 s, also once you're in the game.

## 114. What does each line do? (#108)
A game with something going on. **Functions**, **What Do They Do?**, pick one that does something, **Change It**.
1. **What Does Each Line Do?** and keep playing.
   - [ ] The button counts up, *Tried* fills in, the game goes on.
2. Click **Tried**, pick the first line.
   - [ ] Two pictures; the value (or *and make it ...*) is the one under the pictures.
3. Corrupt, **Apply**.
   - [ ] The game does what the picture said, if you're still in that place. **Put Back** ends it.
4. Press it again and close the window halfway.
   - [ ] Nothing goes on; the next window starts empty.

## 115. Surprise Me (#109)
Load a game, play to a place with something going on. **Functions**, corruption off.
1. **Surprise Me** and keep playing.
   - [ ] The message says how far it is; then corruption is on, three lines are named, and something is odd.
   - [ ] The game never paused or jumped.
2. Again.
   - [ ] What was odd is normal again, something else is odd. The Recipe page has three changes, not six.
3. **Change It** on one of the functions, change that line's number, **Keep in Recipe**, then Surprise Me.
   - [ ] Your number is still there.
4. Save the recipe, load it.
   - [ ] The same three.
5. Pause the game in the app and press it.
   - [ ] It finishes; resume and see.
6. Press it, then turn corruption off (or **Back to Normal**, or load another recipe) while it looks.
   - [ ] It says it stopped, and nothing turns corruption on by itself.
7. Give one of its lines a button in **Change It**, **Keep in Recipe**, Surprise Me.
   - [ ] That line and its button are still there.
8. **What Does Each Line Do?**, and type a number for a line while it runs.
   - [ ] Your number is still there when it ends.

## 116. Follow a trigger (#110)
A game with a memory trigger (or make one: **Find**, *A flag*, search for something you can turn on and off, **New Trigger**).
1. **Functions**, tick a function off that shows, choose the trigger under **Follows**, **Keep in Recipe**, Corrupt.
   - [ ] It's off while the trigger is true and on when it isn't. The Timer row can't be used beside it.
2. While the trigger is true, turn the function on by its button in the panel.
   - [ ] It stays on until the trigger has gone away and come back.
3. **Change It**: change a number, **Follows**, *while not*, **Keep in Recipe**. Save, load.
   - [ ] The line changes only while the trigger is false, also after loading.
4. Rename the trigger.
   - [ ] The recipe follows the new name.

## 117. Lid closed (Mac)
1. Play over the remote page with the lid closed (`lid-sleep.sh --do-not-sleep-on-lid-close` first).
   - [ ] Full speed, not slow motion.
2. Lid open: **Surprise Me** in a place you've been.
   - [ ] A few seconds.

## 118. A write to memory (#111)
**Functions**, **What Do They Do?**, pick one that does something, **Change It**.
1. Pick a line that starts with STA, **Instead**: *Not at all*, Corrupt, **Apply**.
   - [ ] What it wrote stands still, or nothing shows. **Put Back** ends it.
2. The same line, *Write zero*, **Keep in Recipe**; close the window and open it again.
   - [ ] The line says it's kept, and *Write zero* is chosen.
3. A line with INC or DEC and a place in memory.
   - [ ] It offers the other way and *Not at all*. INX and INY only the other way.

## 119. Who sets it? (#112)
A game with lives, energy or a clock. **Find** it, pick it, **Who Sets It?**
1. Play on without touching the value, then make it change.
   - [ ] Nothing, or only what writes it all the time; then the line that changed it, with what it did.
2. Pick that line and look at the list below.
   - [ ] It reads downwards and ends in that line.
3. Pick a line with a number, **Change It**, another number, Corrupt, **Apply**.
   - [ ] The value changes by that instead. **Put Back** ends it.
4. Pick the write itself, **Change It**, *Not at all*.
   - [ ] The value stands still.
5. Leave the window open and load another game.
   - [ ] It says it no longer watches.

## 120. Slow Rot (#113)
In a place where something is going on, **Functions**, **Slow Rot**.
1. *A Line Every 10 Seconds*, and play on for a minute.
   - [ ] The first line within some seconds, then one about every ten; the button counts them and the message names each.
   - [ ] The game goes bad little by little, and you can still play.
2. Pause for half a minute.
   - [ ] No new lines.
3. *Take the Last One Back*.
   - [ ] The count goes down by one, and what that line did ends (what it did to memory may stay).
4. *Stop Here*, then look at **In play**.
   - [ ] No more lines; those there stay. **Save**, load the recipe again: they're back.
5. *Mend It All*.
   - [ ] None of them left in the recipe.
6. Start it again and press **Back to Normal**.
   - [ ] It says it stopped, and it stays stopped.
7. Surprise Me, a few times.
   - [ ] All three lines stay in: the guard doesn't put one back in the first seconds.

## 121. What does the memory do? (#114)
In a place where something is going on, **Workshop**, **Memory**, *wram*.
1. Select 2000 bytes or so near the start, **What Does It Do?**, and play on.
   - [ ] The button counts, and the game runs as smoothly as before.
   - [ ] Dots turn green, blue or red. Hover one: it says what happened.
2. Press the button while it counts.
   - [ ] It stops, and the colours stay.
3. Select one green byte, **Show Me…**.
   - [ ] Two pictures, and you can see what differs.
4. Add a rule on wram with *Only bytes that do something*, and press play.
   - [ ] The number beside it fits what the page coloured.
   - [ ] You see far more happen than with the box off.
5. The same rule in another game, with nothing found yet.
   - [ ] It starts looking by itself, and the rule comes alive after some seconds.

## 122. Another function in its place (#116)
In a place where something is going on, **Corrupt**, **Functions**, **What Do They Do?**, and pick one that does something.
1. **Stand In…**, and play on.
   - [ ] It counts to 40 in some seconds, and pictures come up one after another.
   - [ ] The line on top says how many do something, how many did the same as off, and how many broke the game.
2. Double-click a picture.
   - [ ] The game does what the picture shows. The picture says *in now*, the table *another one runs instead*.
3. Pick another one and **Put It In**.
   - [ ] It takes over without putting the first one back.
4. **Change It…** on the same function.
   - [ ] It says another function runs in its place now.
5. **Put Back**, then **Try Others**.
   - [ ] The game is itself again. New pictures come.
6. Keep one on button 4, press 4 a few times.
   - [ ] In and out. Save, load the recipe: button 4 still does it.

## 123. What could happen here? (#117)
In a place where something is going on, **Functions**, **What If…**, and play on.
1. Wait.
   - [ ] Pictures come up one by one, each unlike the others. It stops at 18, or says why not.
   - [ ] A small difference has a frame around it.
2. Double-click one.
   - [ ] The game does about what the picture shows. Corruption starts if it was off. The line *In now* names it.
   - [ ] New pictures come, with the first change in all of them.
3. Pick two more, then **Undo Last** twice.
   - [ ] The game loses the last one first. The recipe has only the first one left.
4. **Stop**, then **Show More**.
   - [ ] The pictures stay and new ones come after them.
5. Pause the game and pick one.
   - [ ] New pictures come while it's paused. Go on: the pick is in.
6. Pick one that says *data at …* (hover over the pictures).
   - [ ] It goes in like the others. The Recipe page lists it as *data at* an address, and it can be removed there.
7. Save the recipe, load another one.
   - [ ] The window says it stopped. *In now* is gone. **Look Again** works.

## 124. The GIF is the moment (#120)
1. Keep a moment, **Save as GIF**, *The Moment*. Delete the moment (the bin in its row).
2. Drag the GIF from the Finder onto the Moments page.
   - [ ] The moment is back in the list and selected. **Play** shows the same as the GIF, and any button takes over.
3. Drop it again.
   - [ ] Still one in the list.
4. **Open One Sent to You…** with any other GIF, then with the first one while another game is loaded.
   - [ ] A line says why not, both times.
5. Send the GIF to a friend in the chat you use and get it back from there.
   - [ ] It still opens. If it doesn't, that chat makes a new file: send it as a file.

## 125. The Explorer grows its finds (#121)
1. Keep a moment with some action in it, **Explore**, 10 minutes.
   - [ ] The Explored page lists finds of the kinds *change* and *grow*. Their text says which code or data was changed.
   - [ ] No two finds in the list look the same all the way through.
   - [ ] *What each kind did* has a bar for both.
2. **Play** a *grow* find.
   - [ ] The game does what the pictures show.
3. **Keep as Recipe**, open the Recipe page.
   - [ ] Its changes are listed one by one and can be removed there.

## 126. Pictures of kept moments (#122)
1. Keep a few moments, open the Moments page.
   - [ ] Within a few seconds each row has a small picture of how it ended, and the picked one six across its run.
   - [ ] The game you play doesn't stutter meanwhile.
2. Pick another one, rename it.
   - [ ] The pictures follow.
3. Close and open the app.
   - [ ] The pictures are there at once.

## 127. More Like This (#123)
1. On the Explored page pick a candidate you like, **More Like This**, 3 minutes.
   - [ ] A line says it's looking. Within a minute or two the page shows an exploration called *More like …*, and it fills up.
   - [ ] The pictures are recognisably the same find, each with something more.
2. Pick one of those and press **More Like This** again when it's done.
   - [ ] It goes on from there.
3. **Play** and **Keep as Recipe** on one.
   - [ ] The game does what the pictures show, both times.

## 128. Kept things do it again (#124)
1. Corrupt with a starter that changes code until something shows, and **Keep This Moment**.
2. Play on for a minute or two. On the Moments page pick it, **Keep as Recipe**.
   - [ ] The message names the recipe.
3. Open it on the Recipe page.
   - [ ] Its changes say *goes in after … s*. The rule that did it is there, turned off.
4. **Corrupt**, and hold still or press about what you pressed.
   - [ ] It starts where the moment starts, and the same thing happens after about the same time.
5. The same with **Keep as Recipe** on an Explorer's candidate of the kind *code*.
   - [ ] It does what the candidate's pictures show.

## 129. The one that got away (#125)
1. Corrupt for some seconds until something shows, then **Back to Normal**.
   - [ ] **Keep What You Left (… s)** shows in the panel. Its tooltip names the recipe and says that you went back to normal.
2. Play on for a few seconds, then press it.
   - [ ] The message says it plays back exactly, and the button goes.
   - [ ] The Moments page has it, and it plays what you saw before you went back.
3. Corrupt again, **Back to Normal**, and press F8 at once.
   - [ ] The same: it keeps what was there before.
4. Corrupt, then load a saved state, and press **Keep What You Left**.
   - [ ] It's kept, and the message says that it couldn't be checked.

## 130. The game's own knobs (#126)
1. Play something where you walk, jump or shoot. In the last seconds, do all of it, both ways.
2. Workshop, Functions, **Knobs**, **Find Knobs**, and go on playing.
   - [ ] The line counts up, and knobs come as they're found. The game doesn't stutter.
   - [ ] After about a minute it says how many speeds and places there are.
3. Turn a speed to about twice as much.
   - [ ] What moved goes faster at once. The Recipe page has the change, called *speed*.
   - [ ] All the way to the left it goes the other way.
4. **Back to Normal** in the panel, with the window open.
   - [ ] The slider goes back to the middle by itself.
5. Tick **Also show…** and turn a few places.
   - [ ] Something on the screen comes apart.
6. **All Back**.
   - [ ] The game is as it was, and the changes are gone from the recipe.
7. Give one a name, close the app and open it again.
   - [ ] The knobs are there at once, with the name. **Find More** somewhere else adds to them.
8. **Surprise Me** a few times, having turned one yourself.
   - [ ] Others are turned each time, the last ones are back, and yours stays. The game goes on.
9. Pause the game and move a slider.
   - [ ] It stays where you put it, and counts when the game goes on.
10. Turn one, turn corruption off, then **All Back**.
   - [ ] The game is as it was.
11. With no library chosen: find knobs, name one, then choose a library folder.
   - [ ] They're still there, and in the folder. What that folder already had is too.
12. With a friend on the same library:
   - [ ] Their knobs show, with their name for one in grey, and turning one works.

## 131. Mix a kept moment in (#132)
Any game with rooms (Lufia II, Zelda).
1. F8 in one room. Go to another, further on.
2. Workshop, **Moments**, pick the one kept, **Mix Into Now…**.
   - [ ] Pictures come while the game plays on, some with things from the other room.
3. Pick one, **Do It Once**.
   - [ ] It happens in the game, about as in the picture.
4. **Undo Last**.
   - [ ] What it went over is back. What the game did with it meanwhile may stay.
5. F8, then play that moment.
   - [ ] It does the same again.

## 132. The game's own words (#133)
A game in English with people who talk (Lufia II, Zelda, FF6, Fire Emblem).
1. Workshop, **ROM** page, a few seconds after the game has loaded.
   - [ ] It says how many words of its text it found, and a few of them.
2. Load the starter **Wrong words**, turn corruption on, talk to somebody.
   - [ ] They talk nonsense in the game's own words. The box, its speed and its lines are as before.
3. Turn corruption off and talk again.
   - [ ] They make sense.
4. **Frog cheese**: edit its rule, type names of your own, talk to somebody.
   - [ ] Your names are in what they say.
5. In that rule, **Its own letters, mixed up**.
   - [ ] It can almost be read.
6. Pocky & Rocky: add a rule, rom, **Change words of the game's text**.
   - [ ] The rule says the app can read no text in this game.

## 133. Export Patch (#134)
1. A clean game, Workshop, **ROM** page.
   - [ ] **Export Patch…** is grey: nothing is changed.
2. Starter **Wrong words**, corruption on, **Export Patch…**, into the folder of the ROM with the ROM's own name.
   - [ ] A small .bps file, and the line under the buttons says how to play it.
3. Corruption off, close the game and open the ROM again.
   - [ ] It says it's BPS patched, and people talk nonsense from the start.
4. Take the .bps file away again.

## 134. The show (#135)
1. A game with nothing kept and nothing explored. Play for ten seconds. Workshop, **Explored**, **Watch the Show…**.
   - [ ] It says it kept the last seconds, and that it's looking. You can play on.
   - [ ] Within two or three minutes the first find plays in the game by itself.
2. Watch a few.
   - [ ] One comes after the other without a click, and the game doesn't pause though the window is in front.
   - [ ] Two of one kind seldom come in a row, unless there's nothing else.
3. **Good Find** on one, **Not a Find** on another.
   - [ ] The first plays on, the second goes to the next at once. The Explored page has both ratings.
4. Press a button on the pad.
   - [ ] The game is yours, still corrupted. **Go On** goes on with the show.
5. **Previous**, **Again**, **Keep as Recipe**.
   - [ ] They do what they say. The recipe is in the list, and Corrupt plays it.
6. Close the window while one plays and the search runs.
   - [ ] The game is yours, and the Explored page no longer says it's exploring.

## 135. Which sound plays for which (#136)
Goof Troop, Pocky & Rocky or Zelda, in the middle of the game, sound on.
1. Workshop, **Sound** page, *Which sound plays for which*. Play for a minute.
   - [ ] The sounds come into the list as the game asks for them, and a line turns bold when its sound plays.
2. **Mix Up**, and play on.
   - [ ] Other sounds than before when you do the same things. The game itself plays as ever.
   - [ ] Some mixes stop the music: a tune's number went to a sound. **Mix Up** again gives another.
3. Choose one line's sound yourself, another back to **itself**.
   - [ ] You hear it the next time the game asks.
4. **As the Game Asks**.
   - [ ] All its own again. Music that was stopped comes back with the next tune the game starts.
5. Mix, save the recipe, Back to Normal, Corrupt.
   - [ ] Its own sounds at normal, the same mix after Corrupt.
6. Mix, play for fifteen seconds, F8, and play the kept moment.
   - [ ] The moment has the mixed sounds.

## 136. Everything drawn as something else (#137)
FF6 with people on the screen, Fire Emblem's map, Pocky & Rocky or Goof Troop.
1. Workshop, **Characters**, **Draw Them as Others…**.
   - [ ] Pictures come within seconds, each unlike the others, while the game plays on.
2. Pick one where you recognise somebody, **Draw It Like This**, and walk around.
   - [ ] Everybody is drawn like that as they move. Walls, hits and talk are as ever.
   - [ ] What was on the screen already changes when it moves or the place loads again.
3. **Undo Last**.
   - [ ] They come back as they were as they move.
4. Put one in, save the recipe, Back to Normal, Corrupt.
   - [ ] Normal, then the same look again.
5. Starter **Picture: somebody else**.
   - [ ] Somebody new every three seconds.

## 137. A worn processor (#138)
Any game, somewhere you can walk around.
1. Workshop, **Functions**, **Worn CPU**, **Many at Once…**.
   - [ ] Pictures come within half a minute, each unlike the others, none of them static. The game plays on.
2. With corruption off, pick one, **Use This One**, and play.
   - [ ] Corruption is on now, so the guard looks.
   - [ ] The game does what the picture shows, or something like it. The Recipe page lists the processor's settings.
3. **Undo Last**.
   - [ ] Nothing new goes wrong. What had already may stay.
4. Use one and play until it crashes.
   - [ ] The guard goes back, and the panel says that other places go wrong now.
5. Keep This Moment (F8), Back to Normal, play the moment.
   - [ ] Normal is normal. The moment plays as it was.
6. Starter **Worn processor**.
   - [ ] Now and then something is off; every ten seconds it may be something else.

## 138. One sum at a time (#140)
Any game, somewhere you can walk around.
1. Workshop, **Functions**, **Worn CPU**, **One Sum at a Time…**.
   - [ ] Pictures come within ten seconds. Under each is an address and how far off, and picking one says what it is there.
2. **Use This One** on one where something small is off, then play.
   - [ ] That goes wrong, and little else.
3. **Use This One** on another.
   - [ ] Both go wrong. **Undo Last** makes the last one right again.
   - [ ] **How far off** changes the last one while the game plays, and in the middle nothing of it is left. The recipe keeps where it stands.
4. Memory page, memory **cpu**, *One place at a time*.
   - [ ] They're there, with their addresses.
5. Pick one that crashes the game, if you find one.
   - [ ] The guard goes back, and says that one of the wrong places is out. The others can still be turned and taken back.
