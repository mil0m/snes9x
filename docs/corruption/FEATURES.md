# Corruption features: where everything is

This fork of Snes9x adds live RAM and ROM corruption for fun, with tooling that keeps the game alive. Three layers:

- `corrupt/` is the Qt-free engine and logic. It is unit-tested against fake memory (`tests/corrupt/fake_memory.h`).
- `qt/src/` is the app glue. `CorruptionSession` is the hub and lives on the emulation thread. `CorruptionDock` holds the panel (`Cockpit`) and opens the `Workshop`; both act through `CorruptionControl` (the app's `SessionControl`, a fake in tests).
- The core has a few tiny hooks, so upstream merges stay easy.

Ideas that were built and then removed are listed at the end, under *Tried and removed*: check there before building a new safety feature.

Each feature has a plan doc in `docs/corruption/`, tests, and a numbered section in `QA.md` (manual checks). `GUIDE.md` is the player's guide (shown in the app by "? Guide"). Paths below are relative to the repo root; plan docs are `docs/corruption/<date>-<name>.md`, shortened to the name.

## Where things happen each frame

Inside the frame (core): `cpuexec.cpp` calls `S9xCorruptFrameHook` at V=1 (frame start, not VBlank start, because games copy OAM/CGRAM shadows in VBlank). That is `CorruptionSession::frameHook` -> `onFrame` -> `Engine::on_frame` (kill switches flip first, then rules fire, writes go to memory, backups tick). During a run ahead (`running_ahead`) it only calls `engine.on_frame`.

Right before each frame, `CorruptionSession::beforeFrame()` (#47, from `Snes9xController::mainLoop`): a kept moment playing back sets its pads and writes (or ends, or is taken over), then `MomentRecorder::before_frame` notes the pads and takes a keyframe every 10 s. The frame hook's writes go to the recorder too (`hook_begin`/`hook_end`), and every corruption write reaches it through `RecordedMemory` under the ROM keeper.

Between frames, `CorruptionSession::betweenFrames()` (`qt/src/CorruptionSession.cpp`), under the session mutex, after `S9xMainLoop()` returns:

1. Back to normal, if requested: engine off, `RomKeeper::restore_clean`, load the run's anchor.
2. Instant revert (#51): `tracer.take_derail()` -> `InstantRevert::after_frame`; a caught bad jump fixes the ROM byte and replays the frame.
3. `RunControl::between_frames`: starts a pending run at a frame boundary (restore clean ROM, ROM at_load rules, power cycle unless the recipe says no, anchor, pins, other at_load rules).
4. `RomBlame::collect`: which changed ROM bytes the game used this frame.
5. `CrashMap::observe` the frame's writes (before a rollback can discard them).
6. `CrashGuard::between_frames`: detector, policy, rollback; then `RomKeeper::after_guard`.
7. Derail watch on/off, `InstantRevert::keep` (frame-start checkpoint), crash-map survivals and save.
8. `MemoryWatch::observe` (heat, hits), WRAM access counters, `RomHeat::observe` (Live overlay).
9. Code map, jump log and call log housekeeping: reload, tick, `call_log.end_frame()` (#26), save, copy for the viewer twice a second, jump-table search.
10. Guard notice to the status line.
11. `testAhead()` (#52): a step of the test of the ROM changes held back, from exactly here.
12. `tryPending()` (#78): a change asked for with Change It's *Try 5 s Ahead*, played ahead with and without it.
13. `keepPending()` and `startPending()` (#47), last: a Keep checked from here and saved; a moment to play back loads for the next frame.

Between the threads: the emulation thread holds `CorruptionSession::gate` (`qt/src/FrameGate.hpp`) from `beforeFrame()` to `betweenFrames()`. A session method that reads or writes the core's memory from the UI thread takes a `FrameGate::Outside` first, before the mutex, and so happens between two frames. The tracer notes calls while a frame runs, without the mutex: `CallLog::reading()` is a reader's turn. What the bug sweep of 2026-12-22 found: `2026-12-22-bug-sweep.md`.

## Phases 1 and 4: recipes, panel, shaping while playing (#2-#5, #14-#17)

**Recipes, rules, triggers, ops (#2)** - JSON recipes replace Lua. A recipe holds rules; a rule picks addresses in a memory target, a trigger says when, an op says what to write.
- Code: `corrupt/recipe.h` (Recipe, GameId), `recipe_json.cpp` (parse/emit, never throws), `rule.cpp` (Rule, pick addresses, AimedBytes), `trigger.cpp` (every_n, hotkey, at_load, windows), `ops.cpp` (Op, OpState), `memory.h` (Target, AddressRange, MemoryAccess), `rng.cpp` (seeded, replayable), `rule_text.cpp` (rule summaries in words), `engine.cpp` (Engine, EngineSnapshot, event log).
- Tests: `tests/corrupt/{recipe_json,rule,rule_text,trigger,ops,engine,rng,memory,examples}_test.cpp`; `examples_test.cpp` loads every file in `docs/corruption/examples/`.
- Measure: `corrupt-smoke <rom> <recipe>` (default mode: clean run vs recipe run, checks writes land).
- Docs: `ram-corruption-design`, `phase1-engine-recipes-plan`; QA 1-4; GUIDE "Recipes and rules".
- Gotchas: rules get run-time ids; snapshots and guard crash counts key on them. The frame hook is at V=1.

**Core memory access** - the real emulator behind `MemoryAccess`.
- Code: `corrupt/core_memory.cpp` (CoreMemory), `corrupt/core_access.cpp` (SnesCoreAccess: save/load state, reset, `rom_offsets`, `locked_rom`, unseen frames), `corrupt/hook.h`. Sound of unseen frames goes nowhere and leaves the waiting samples alone (`S9xSetSoundUnheard`, `apu/apu.cpp`).
- Tests: `tests/headless/guard_integration_test.cpp`, `tests/headless/headless_core.cpp` (core without a window).
- Docs: `phase1-engine-recipes-plan`.

**Panel, starters, library path (#4)** - the cockpit (since #63) with a Start here card, the recipe list, status lines.
- Code: `qt/src/Cockpit.cpp`, `RecipeActions.cpp` (load, new, save, share, import, the rule editor; shared by the cockpit, the Workshop and the menu), `CorruptionSession.cpp`, `Starters.cpp` (13+ bundled starters, shared by panel and remote), `qt/src/resources/corruption_examples.qrc` (+ `docs/corruption/examples/*.json`).
- Tests: `tests/corrupt/examples_test.cpp` (checks the qrc too), `tests/qt/cockpit_test.cpp`.
- Docs: `phase1-engine-recipes-plan`, `ux-pass-plan`; QA 0, 1; GUIDE "Start here".

**Strength, per rule and for all rules (#15, #73)** - a live strength slider per rule and one for the whole recipe (*Strength, all rules*, once *Chaos*); they multiply. Below 1 a rule picks fewer bytes, Add and Flip bits hit softer (`scaled_op`), and under one byte a firing it fires less often. Since #73 every rule slider's tooltip (and the editor's line under Strength, and the remote page under each rule) says what that means for the rule, in its units: `describe_strength` in `corrupt/rule_text.cpp`, from the numbers `tick_rule` uses. The file and the remote protocol keep `intensity` and `chaos`.
- Code: `Engine::set_intensity`, `set_rule_intensity` (`corrupt/engine.cpp`), `qt/src/IntensitySlider.cpp`, the cockpit's *Strength, all rules* slider, `describe_strength` (`corrupt/rule_text.cpp`).
- Tests: `tests/corrupt/engine_test.cpp`, `rule_text_test.cpp`, `rule_test.cpp`, `tests/qt/intensity_slider_test.cpp`, `cockpit_test.cpp`, `workshop_test.cpp`, `rule_editor_test.cpp`.
- Docs: `phase3-live-panel-plan` "#15", `cockpit-workshop-plan` "#73"; QA 9, 49; GUIDE "The words".

**One key and the Buttons (#4, #63)** - one corruption shortcut, Corrupt/Stop (F7). The recipe's slots 1-9 (`"hotkey"` in the JSON) are named **Buttons** in the cockpit and on the remote page: a rule on a slot fires each press; a slot with only switches and changes is a toggle that shows whether it's on.
- Code: `qt/src/EmuConfig.hpp` (`eCorruptionToggle` only, num_shortcuts 56), `EmuApplication::handleCorruptionBinding`; `corrupt/buttons.cpp` (`recipe_buttons`: labels, toggles, on; `recipe_kept`), `qt/src/ButtonsBar.cpp`, `Engine::press_hotkey`; `status_json`'s `buttons`.
- Tests: `tests/corrupt/{buttons,trigger,engine,remote_api}_test.cpp`, `tests/qt/buttons_bar_test.cpp`.
- Docs: `cockpit-workshop-plan`; QA 3; GUIDE "The F7 key and the buttons".

**Live rule editor (#14)** - add, change and remove rules while the game runs; only the edited rule restarts.
- Code: `qt/src/RuleEditor.cpp`, `Engine::replace_rule`, the cockpit's rules and the Workshop's Recipe page.
- Tests: `tests/qt/rule_editor_test.cpp` (offscreen, writes PNGs).
- Docs: `phase3-live-panel-plan`; QA 8; GUIDE "Recipes and rules".

**Saved moments / anchor (#17)** - a recipe carries `<stem>.anchor.frz`; runs start at a frame boundary, and "from the saved moment" replays exactly.
- Code: `corrupt/run_control.cpp` (RunControl: Fresh/FromAnchor/AnchorFailed), `Engine::hold_starts`, `CorruptionSession` (`moment_on_disk`).
- Tests: `tests/corrupt/run_control_test.cpp`; `guard_integration_test.cpp` ("starting from the saved moment replays the same run").
- Measure: `--replay`.
- Docs: `phase3-live-panel-plan` "#17"; QA 10.
- Gotchas: a moment is about 800 KB uncompressed.

**Save backups (#5)** - automatic continuous SRAM backups, so SRAM is allowed freely.
- Code: `corrupt/save_backup.cpp`, `CorruptionSession::backupDir/backups`, the Workshop's Safety page.
- Tests: `tests/corrupt/save_backup_test.cpp`.
- Docs: `phase1-engine-recipes-plan`; QA 5.

**Library and sharing, .s9xrecipe (#3)** - any folder as library (aimed at a shared repo); Share/Import one file with the saved moment inside.
- Code: `corrupt/library.cpp` (Library: recipes, regions, rename/delete region, crash maps, code maps, jump logs, journal paths), `corrupt/share.cpp` (SharedRecipe, base64 moment, regions flattened), the Workshop's Recipe page and the Corruption menu (Share, Import); its Sharing page picks the library.
- Tests: `tests/corrupt/library_test.cpp`, `share_test.cpp`.
- Docs: `ux-pass-plan`; QA 1, 4; GUIDE "Sharing with a friend".

## Phases 2 and 5: crash guard (#6-#9, #19-#20)

**Crash guard, detector, policies, journal (#6-#9)** - detects a dead game, rolls back to a checkpoint, steps further back on repeats, gives up (corruption off) after 5 fruitless crashes in a row or 40 total.
- Code: `corrupt/crash_detector.cpp` (CrashDetector, FrameSignals, DetectorConfig), `corrupt/crash_guard.cpp` (CrashGuard, CoreAccess, ByteBlame, GuardOutcome), `corrupt/policy.cpp` (re-roll suspect rule, disable, revert...), `corrupt/journal.cpp` (JSONL event log), session `configureGuard`.
- Tests: `tests/corrupt/{crash_detector,crash_guard,journal}_test.cpp` (policies are in crash_guard_test.cpp), `tests/headless/guard_integration_test.cpp` (STP, NMI off, crash loop, a game that never turns NMI on).
- Measure: `--guard [noblame]` (prints crashes, rollbacks, liveness).
- Docs: `phase2-crash-rollback-plan` ("Findings while building"); QA 7; GUIDE "When the game crashes".

**Games without a frame interrupt (2026-12-21)** - the NMI-off check only arms once the game has had NMI on since the detector's last reset (a run start, a rollback). Star Wing (SuperFX) never turns NMI on, from power on through play, so before this every corrupted run of it was caught as *frame interrupt off for 5.0 s* 5 s after the first change, rolled back and re-rolled until the guard gave up.
- Code: `CrashDetector::observe` / `reset` and `nmi_armed()` in `corrupt/crash_detector.*`.
- Tests: `tests/corrupt/crash_detector_test.cpp` ("a game that never turns the frame interrupt on…", "one frame with the frame interrupt on arms the check", "reset forgets…"), `tests/headless/guard_integration_test.cpp` ("a game that never turns the frame interrupt on isn't taken for a crash", test ROM `testrom::build_no_nmi`).
- Measure: `--guard` with `CORRUPT_STATE=<gunzipped .000>` to start from a moment of real play.
- Docs: `frame-interrupt-plan` (the evidence, the choices, *How it went*); QA 75; GUIDE "When the game crashes"; README `crash_detection`.

**Games that end their frames with the screen off (2026-12-23)** - a black screen is the screen off (or dark) as the frame ends *and* an all-black picture. Star Wing and Chrono Trigger switch the screen off below their picture in nearly every frame, so before this 8 s of corrupted play with button presses was a crash there. A still picture in such a game now counts as frozen (5 s), as elsewhere.
- Code: `FrameSignals::picture_black` (`picture_hash` in `corrupt/core_access.cpp`), `CrashDetector::observe`.
- Tests: `tests/corrupt/crash_detector_test.cpp` ("a screen switched off only as the frame ends…", "such a game with a still picture…", "frames that weren't drawn neither end…"), `tests/headless/guard_integration_test.cpp` (test ROM `testrom::build_blank_late`).
- Measure: `--ram-kinds` prints an `alarm` line for each thing the detector says of untouched play.
- Docs: `black-screen-plan`; QA 82; GUIDE "When the game crashes"; README `crash_detection`.

**Still screens that wait for a button (2026-12-23)** - before the guard (or Paint's crash watch) takes a frozen picture for a crash, it presses each button once, ahead and unseen. If the picture changes, it's a text box, a pause or a menu, and nothing happens.
- Code: `corrupt/button_probe.{h,cpp}` (`ButtonProbe::press`, `ProbeConfig`), `CrashGuard::set_still_check`, `PaintWatch::set_still_check`, `CorruptionSession::stillScreenAnswers` (the frame hook leaves the engine out while `probing`).
- Tests: `tests/corrupt/button_probe_test.cpp`; `crash_guard_test.cpp` ("a still picture that answers to a button…"); `paint_watch_test.cpp`; `guard_integration_test.cpp` ("a text box isn't a crash…", test ROM `testrom::build_text_box`).
- Measure: `--freezes [seeds] [moments] [dir]` (false alarms and dead games, with the truth from playing on; `CORRUPT_PROBE_HOLD/_GAP/_TAIL`).
- Gotcha: compare pictures with one from the frames played ahead, never with the screen: the first picture after a state load can differ by itself.
- Docs: `still-screens-plan`; QA 83; GUIDE "When the game crashes"; README `crash_detection`.
- Gotchas: a run that starts with NMI off and is broken before the game ever turns it on is no longer caught by this signal (frozen, black, CPU stopped and *It Crashed* still are). The tracer follows the main CPU only: bytes the SuperFX reads from ROM never count as used, so blame by use can't single them out.

**Keep Game on Top (UX-7)** - *View > Keep Game on Top* keeps the game window above other apps; the windows it owns (Workshop, guide, dialogs) get the same so none is left behind it. Remembered as `KeepGameOnTop` (Operational).
- Code: `ui::keepOnTop` / `ui::isKeptOnTop` in `qt/src/UiKit.*`, the menu item in `EmuMainWindow.cpp`, `CorruptionDock.cpp` (Workshop and guide made while it is on), `EmuConfig.*` (`main_window_on_top`).
- Tests: `tests/qt/ui_kit_test.cpp` ("keepOnTop …"), `tests/qt/workshop_test.cpp` ("Keep Game on Top (UX-7) …"). QA 64.

**It Soft Locked (UX-9)** - a button beside *It Crashed* (panel and Safety page) for a game that still draws but no longer responds. Same path as a marked crash (`CrashSignal::Manual`: same rollback, blame, counts, journal signal); only the words say soft lock (headline "Soft lock: went back …", journal text "marked as soft locked"). Whether it should teach the crash map or blame something else is open (UX.md, *Ideas for other epics*). No hotkey; not on the remote page.
- Code: `corrupt/crash_guard.*` (`mark_soft_lock`), `CorruptionControl::markSoftLock`, `CorruptionSession::markSoftLock`, `qt/src/Cockpit.cpp`, `qt/src/WorkshopPages.cpp` (Safety).
- Tests: `tests/corrupt/crash_guard_test.cpp` ("marking a soft lock…"), `tests/qt/cockpit_test.cpp`, `tests/qt/workshop_test.cpp`. QA 62.
- Gotchas: NMI-off natural stretches reach 2.7 s so the threshold is 5 s; STP stalls the frame hook; frozen screens need button presses.

**Reboot detection (#20)** - a game jumping back to its reset code counts as a crash. Heuristic signal.
- Code: `corrupt/core_access.cpp` (wraps the reset handler's first opcode in the `S9xOpcodes*` tables), `CrashDetector` (`reboots`, `Reboot` kind).
- Tests: `guard_integration_test.cpp` (boot/reset are not reboots; a rebooting game is caught).
- Docs: `reboot-detection-plan`; QA 11.

**Crash map, learner, keeper, avoid_hot (#19)** - 16-byte blocks with crash and survival counts; hot = at least 2 crashes, danger >= 0.4 and raw crash rate >= 3x the memory's other blocks. `avoid_hot` skips hot writes; opt-in, not default.
- Code: `corrupt/crash_map.cpp`, `crash_learner.cpp` (blames last 180 frames of the guard window; survival after 900 frames), `crash_map_keeper.cpp` (mine vs others; saves after a crash, every minute, on close), Library `crashmap.<user>.json`, `Rule.avoid_hot`, `Engine::set_hot_mask`.
- Tests: `tests/corrupt/{crash_map,crash_learner,crash_map_keeper}_test.cpp`.
- Measure: `--learn [held] [from]` (learning seeds, then held-out seeds: plain vs avoid vs random-blocks control; `tests/headless/learn_summary.py` sums split runs).
- Docs: `crash-map-plan`; QA 17; GUIDE "When the game crashes".
- Gotchas: evaluate on held-out seeds only; crash loops give no survivals. Gains showed on FE4 only.

## Phases 4 and 5: memory viewer (#16, #18, #23, #24)

**Memory watch and viewer (#18)** - live view of any target with heat and hit counts.
- Code: `corrupt/memory_watch.cpp` (MemoryWatch, MemorySnapshot, `find_copies`), `qt/src/MemoryViewer.cpp` (toolbar, overlays, sidebar), `MemoryView.cpp` (hex), `MemoryPane.hpp` (interface hex/pixels/tiles share), `MemorySource` interface (fake in tests).
- Tests: `tests/corrupt/memory_watch_test.cpp`, `tests/qt/memory_view_test.cpp`, `memory_viewer_test.cpp`.
- Docs: `memory-viewer-plan`; QA 12; GUIDE "The memory viewer".

**Find copies** - lists where WRAM holds copies of OAM and CGRAM.
- Code: `find_copies` in `corrupt/memory_watch.cpp`.
- Measure: `--copies`.
- Docs: `memory-viewer-plan`; QA 12.

**Find a value (#89)** - the Workshop's **Find** page: where in work RAM does the game keep a number? Start remembers every byte; each answer (Stayed the Same, Changed, Went Up, Went Down, Is This Number) keeps the places that fit, compared with the answer before; Undo Last Answer. The places left are listed with live values; **Set Now** writes one once (a check, nothing kept), **Name It…** keeps it as a region of the game, **Show in Memory** selects it on the Memory page. One or two bytes (low byte first, any address), or one bit since #90 (below). Work RAM only.
- Code: engine `corrupt/value_search.{h,cpp}` (`ValueSearch`, `ValueTest`, `ValueHit`; over a span of bytes, nothing of the SNES); app `qt/src/FindPage.{hpp,cpp}`, `WorkshopPage::Find` (last in the sidebar; its note says how many are left), `CorruptionControl::find*` and `FindState`, `PanelStatus::finding/find_left`; session `findState`, `findStart`, `findAnswer`, `findUndo`, `findStop`, `findSet` (through the moment recorder), `findName` (refuses a name already used). The search is forgotten when a game loads or closes.
- Tests: `tests/corrupt/value_search_test.cpp`; real core `guard_integration_test.cpp` suite *find a value (#89)* (the test ROM's frame counter found among 131,072 bytes); `tests/qt/find_page_test.cpp`; the tour's `17e`.
- Smoke: `--find [every] [targets]`: the pseudo-player plays, work RAM is looked at every `every` frames, and for bytes of each kind (changing rarely, sometimes, busy) the search is played out with truthful answers: answers until 10 places are left, and places left at the end. Numbers in the plan's *How it went*.
- Docs: `2026-12-19-find-a-value-plan.md`; GUIDE "Finding where a number is kept"; QA 72.

**Memory triggers, a rule's Only while, and places of some bits (#90)** - three things that go together. (1) A **memory trigger** is a name for a condition on the game's memory, kept per game in `triggers.json`: one or two bytes or one bit, *is*, *above* or *below* a value (states only; no events). (2) A rule's When has a gate, **Only while** (`"while"` / `"while_not"` in `when`): the rule keeps its timing and fires only in frames where the trigger is true (or isn't). (3) A place can be **some bits of its bytes** (`"only_bits"` on a rule, a recipe's area and a named area): whatever the op writes, the other bits stay. The Find page searches for **one bit** (Turned On, Turned Off, Is On, Is Off) and has **Make a Trigger…**; Name It on a bit keeps the byte with only that bit. This is M1 and M7 of the memory triggers plan; M2 is #91 (below); M3 to M6 (a Triggers page, the map's Input menu, the Super Mario World measurement, sharing) are open.
- Code: engine `corrupt/memory_trigger.{h,cpp}` (`MemoryTrigger`, `trigger_true`, `trigger_reads`, `describe_memory_trigger`, `single_bit`), `Trigger::only_while/only_while_not`, `Engine::set_memory_triggers`, `gate_open`, `missing_triggers` (triggers are read once as a frame starts, before the strength maps and any write), `Region::bits`, `Rule::bits`, `BitsMemory` in `rule.cpp` (a wrapper around the memory a rule writes through; the logged events are what landed), `recipe_json.cpp` (`parse_triggers`, `write_triggers`, `get_only_bits`), `Library::load_triggers/set_trigger/delete_trigger`, `ValueSearch::kBit` (a place is byte * 8 + bit; `ValueHit::bit`). App: `FindPage` (`word`, `askTrigger`, `trigger_dialog`), `RuleEditor` (`bits_combo`, `while_combo`, `setTriggers`), `CorruptionControl::findMakeTrigger/triggers`, session `loadTriggers` (at load, every 30 s with the library check, and when the editor asks), `findSet`/`findName` with a bit.
- Tests: `tests/corrupt/memory_trigger_test.cpp` (suites *memory triggers* and *places of some bits*), `value_search_test.cpp` (*find one bit*); real core `guard_integration_test.cpp` suite *memory triggers and bits (#90)* (a rule gated on a bit of the test ROM's frame counter; a rule holding one bit of it; bit 0 found among 1,048,576); `tests/qt/find_page_test.cpp`, `rule_editor_test.cpp` (*bits and triggers*); the tour's `17f` to `17h`.
- Smoke: `--find-bits [every] [targets]` (the bit version of `--find`), and `--gate`: picks a bit of work RAM that is on about half the time, then checks that a gated rule on the picture lens fires in exactly the frames the bit was on, that the given recipe gated plays twice to the same state, and counts its firings against ungated. Numbers in the plan.
- Docs: `2026-12-20-memory-triggers-plan.md` (*Taken as #90* and *How #90 went*); GUIDE "A flag: one bit", "Rules that wait for the game: triggers"; README recipe format; QA 73.
- Gotchas: a trigger the game doesn't have makes its rules never fire, `while_not` included. An `at_load` rule can't have a gate. A rule that names a named area takes the area's bits (its own `only_bits` is an error). The gate is checked by the engine, not `should_fire`, so a test that calls `tick_rule` directly doesn't see it. A two-byte trigger's `bit` is of its first byte.

**Triggers as strength map inputs (#91)** - M2 of the memory triggers plan: a strength map input can be one of the game's memory triggers (`{"input": {"trigger": "Airborne"}}`), held while it is true. Every change works on it unchanged: *Add while held* every frame it's true, *Add* when it becomes true, Not held when it stops; so a rule's strength can grow while Mario is in the air and fall (or revert) on the ground. The Strength Map window picks one since #92 (below).
- Code: `MapInput::trigger`, `HeldInputs::triggers` (name to true/false, as read this frame; a name not there is a trigger the game doesn't have: never down, also Not held), `input_down`, `describe_input`, `validate_strength_map` (one kind an input) in `corrupt/strength_map.*`; `Engine::named_triggers` (gates and map inputs, read once at the frame's start), `step_strength_maps(triggers)`, `set_held_inputs` keeps the triggers, `missing_triggers` names map inputs too; `recipe_json.cpp` (`"trigger"` in an input).
- Tests: `tests/corrupt/memory_trigger_test.cpp` suite *triggers in strength maps (#91)*; real core `guard_integration_test.cpp` suite *triggers in strength maps (#91)* (a map on a bit of the test ROM's frame counter: the strength follows it frame for frame); `tests/qt/cockpit_test.cpp` (the window shows a trigger input and keeps it).
- Smoke: `--gate` grows a part 4: a picture lens rule mapped to the flag (up 1 a frame while on, down 0.5 while off) must follow it frame for frame, and the recipe with that map on every rule must play twice to the same strengths and state.
- On a real game (M5): `--triggers <triggers.json> <play.txt|-> [dir]` plays a recipe with a game's own triggers: what each place holds and for how long, how far the picture is from clean while the trigger is true and while it isn't, how often it is clean again before the trigger comes back, the same with the map taken off, and whether the game played on the same. The play file is buttons in words (`28 Right+Y+B`), so a scene can be reached from power on. The example it measured, *Mario in the air*, is in `docs/corruption/examples/super-mario-world/` (recipe, trigger, play); `examples_test.cpp` checks such folders, which the app doesn't bundle.
- Docs: `2026-12-20-memory-triggers-plan.md` (*Taken as #91*, *How #91 went*, *How M5 went*); GUIDE "A trigger that moves a rule's strength"; README recipe format; QA 74, 85.
- Gotchas: a press of a trigger input is remembered in `MapState::held`, which the engine's snapshot carries, so rollbacks and run-aheads need nothing more. A map that starts (or is edited) while its trigger is true counts it as held, not a press.

**Map to a Trigger (#92)** - M4 of the memory triggers plan: the Strength Map window's Input menu has **Map to a Trigger ▸**, the game's triggers by name (each one's tooltip says what it reads; greyed with none, pointing to Find's Make a Trigger). For a trigger input the Change choices say *true* and *false* in place of held and released (*Add every frame true*, *Set when it turns false*), and the input reads *Trigger: Airborne*; one the game doesn't have reads *(this game has no such trigger)*. Picking a trigger, key or pad keeps the entry's Not held. Also fixed: *Map to a Key or Button…* was greyed in the rows the window opened with (it asked for the listener before the panel had handed it over).
- Code: `StrengthMapDialog::setTriggers`, `triggerFor`, `rowText`, `changeTip(change, not_held, trigger)`, `labelChanges(combo, input)`, `showInput` (relabels Change and Not held when the kind of input changes); `Cockpit::openStrengthMap` hands it `control.triggers()`.
- Tests: `tests/qt/cockpit_test.cpp` (*Map to a Trigger (#92)*, *Map to a Trigger with none*).
- Docs: the plan's *Taken as #92*; GUIDE "A trigger that moves a rule's strength"; QA 74.

**The Triggers page (UX-25)** - M3 of the memory triggers plan: the Workshop's **Triggers** page lists the game's triggers with what each reads, when it is true, and a mark that is lit while it's true (ten looks a second while the page is shown). **+ Trigger** and **Edit…** open one window: name, memory, an address (also as RAM maps write it, `$7E0072`) or a named area of one or two bytes, a flag or a number, when it is true, and what the place holds right now. A rename rewrites the recipes that name the trigger (gates and strength map inputs), the running one too; a delete asks, names those recipes, and leaves them.
- Code: `qt/src/TriggersPage.*` (`TriggersPage`, `TriggerDialog`), `WorkshopPage::Triggers`; `CorruptionSession::lookAtTriggers`, `triggerReads`, `saveTrigger`, `deleteTrigger`, `triggerUsers`; `Library::rename_trigger`, `recipes_using_trigger`; `Engine::rename_trigger`; `uses_trigger`, `rename_trigger_in` in `corrupt/recipe.h`; `typed_address` in `corrupt/memory_trigger.*`.
- Tests: `tests/qt/triggers_page_test.cpp`; `tests/corrupt/memory_trigger_test.cpp` (renames, users, typed addresses); the tour's `17i` and `17j`, and its `flows.txt` (made, renamed and deleted in the real session).
- Docs: the plan's *Taken as UX-25*; GUIDE "The Triggers page"; QA 84.
- Gotchas: `lookAtTriggers` doesn't read the library, `triggers()` does (the page asks for that every five seconds). The list can be filled again while a window is open, so nothing may hold a reference into it.

**A recipe brings its triggers (UX-26)** - M6 of the memory triggers plan: a shared recipe (`.s9xrecipe`) and a kept moment carry the memory triggers their recipe names. Importing adds them to the game and says which; one of yours is never changed (a taken name with another condition comes in as *Airborne 2*, and the imported recipe names that). The explorer, which runs a moment's recipe in a process of its own, now has its triggers: before, a rule waiting for one never fired there. The panel says under the rules when the loaded recipe names a trigger the game lacks, linking to the Triggers page.
- Code: `triggers_of` in `corrupt/recipe.h`, `same_condition` in `memory_trigger.*`, `write_shared`/`read_shared` (`share.cpp`), `Moment::triggers`, `Library::import_triggers`; `CorruptionSession::importRecipe` and `keepExplored`; `PanelStatus::missing_triggers`, `Cockpit`'s `missing_triggers` line; `snes9x_explore.cpp`.
- Tests: `tests/corrupt/share_test.cpp`, `memory_trigger_test.cpp` (importing), `moment_test.cpp`, `examples_test.cpp` (the example's `.s9xrecipe` is what sharing writes); `tests/qt/cockpit_test.cpp`; the tour's `17k` and `flows.txt` (shared, deleted, imported, imported over another meaning). `corrupt-smoke --triggers ... <dir>` also writes `scene.s9xmoment`, for the explorer.
- Docs: the plan's *Taken: M6* and *How M6 went*; GUIDE "Sharing with a friend"; QA 86.
- Gotchas: both files kept their version number; an older app skips the `triggers` key. Playing a kept moment never needed triggers (it replays the bytes written). Recipes synced as plain files in a shared library use that game folder's `triggers.json`, so they need nothing.

**Triggers that do more (UX-38 to UX-40)** - (38) A rule's When can be *each time a trigger turns true* (or false): once a jump. (39) A trigger's fourth test, *is one of*: values and ranges, typed as RAM maps write them. (40) A trigger, the game pad or a key can press *Reset to Normal and Continue Corrupting*: **Map** beside that button.
- Code: `TriggerType::TurnsTrue/TurnsFalse`, `Trigger::turns`, `Engine::gate_open`; `TriggerTest::AnyOf`, `ValueList`, `typed_values`, `values_text` in `corrupt/memory_trigger.*`; `Recipe::reset_on`, `Engine::watch_reset_inputs`, `take_reset`, `LiveReset::between_frames`, `CorruptionSession::setResetInputs`; `StrengthMapDialog`'s second constructor (the window `reset_inputs`).
- Tests: `tests/corrupt/memory_trigger_test.cpp`, `live_reset_test.cpp`; `tests/qt/rule_editor_test.cpp`, `triggers_page_test.cpp`, `cockpit_test.cpp`; the tour's `17p` to `17r`.
- Docs: `2026-12-31-trigger-scripts-plan.md`; GUIDE "Rules that wait for the game: triggers" and "A trigger that resets everything"; README recipe format; QA 99 to 101.
- Gotchas: what each trigger was the frame before is in `Engine::FrameMemory` (`before`), which snapshots and timelines carry; anything new the engine must remember from one frame to the next goes in there, or rollbacks and tests ahead drift. An older app refuses a recipe with the new keys and leaves out a trigger with `any_of`. `corrupt-smoke` doesn't act on `reset_on`.

**Scripts (UX-41)** - the Workshop's **Script** page: a small script in the recipe, with variables, `if`, and triggers of its own that rules, strength maps and the reset can use like the game's. Runs once a frame, right after the game's triggers are read and before anything uses them. Not Lua: Snes9x has no scripting, a Lua state can't be copied for every rollback and test ahead, and a shared recipe must be safe and always finish (no loops, only forward jumps).
- Code: `corrupt/trigger_script.{h,cpp}` (`TriggerScript::parse` to flat steps, `step`, `ScriptState` with everything that changes, `rename_in_script`); `Recipe::script`, `corrupt/recipe.cpp` (`uses_trigger`, `script_triggers`, `triggers_of`); `Engine::set_script`, `script_state`; `CorruptionSession::lookAtScript`, `setScript`; `qt/src/ScriptPage.*`; `setTriggers(game's, script's own)` on the rule editor and the strength map. `script_engines.*` and `script_swap.*` are something else: the games' own scripts.
- Tests: `tests/corrupt/trigger_script_test.cpp` (language, limits, random scripts, rollback, renames, the file); `tests/qt/script_page_test.cpp`; real core `guard_integration_test.cpp` (*a script counts what the running game does*); the tour's `17n` and `17o`.
- Docs: `2026-12-31-trigger-scripts-plan.md`; GUIDE "Scripts: count, compare, combine"; README recipe format; QA 102.
- Gotchas: a block sees the script's own triggers as the frame before left them, so the order of blocks never matters. `ScriptState` belongs to one version of the text (`FrameMemory::script_edit`): a snapshot from before an edit starts the new script over. A script's trigger goes before one of the game's of that name.

**Named areas / regions (#16)** - a place of the game with a name, for every recipe; rename rewrites recipes, delete inlines the place. Since the areas plan a region can be a rectangle, and they are made with **Keep for This Game** in the Areas list (the old "Name Selection" and "Named areas" list are gone).
- Code: `corrupt/library.cpp` (`set_region`, `rename_region`, `delete_region`, `regions.json`), `Region` in `corrupt/area_ops.h`.
- Tests: `tests/corrupt/library_test.cpp`.
- Docs: `phase3-live-panel-plan` "#16"; QA 60.

**Areas: the Where picked on the picture (UX-12 to UX-15)** - drag on the Memory page's pixel view (or Select All, or a typed range in the full editor) and the place is listed under **Areas** with its name open for typing; **+ Rule** puts any What on it (a short editor without Where), Paint Mode paints inside it, Keep for This Game shares it. Areas live in the recipe (`"areas"`, rules say `"area"`); moving an area moves its rules. An area is only the Where: When and How Much stay per rule.
- Code: engine `corrupt/recipe_areas.{h,cpp}` (`area_rows`, `check_area`, `free_area_name`, `painted_in`, `loose_paint`), `Recipe::areas`, `Rule::area`, `Engine::put_area/rename_area/remove_area/set_rule_area/area_to_region`; app `qt/src/AreasList.{hpp,cpp}` (the list: selection first, naming, + Rule, on/off, Strength, remove, keep), `MemoryViewer` (`selectedPlace`, `showArea`, `markAreas`, `paintToggled`), `PixelView` (`setRectDrag`, `setAreas`/`AreaMark`, `setPaintClip`, `onAreaClicked`), `RuleEditor` (`setAreas`, `setCompact`, `setOp`, `opGroups`; Area lists only the chosen memory's, UX-29), session `areaRows`, `saveArea`, `renameArea`, `deleteArea`, `nameRulesPlace`, `keepArea`, `removePaintIn`, `removeLoosePaint`, `recipeAreas`.
- Tests: `tests/corrupt/recipe_areas_test.cpp`, `recipe_json_test.cpp` (areas), `tests/qt/memory_viewer_test.cpp` suite "areas in the viewer".
- Smoke: the UI tour's `06a`-`06c` and `10b`.
- Docs: `2026-12-10-areas-plan`; GUIDE "Areas: pick the place on the picture"; README recipe format; QA 60.

**Reordering by dragging (UX-16)** - in the Areas list, drag a rule up or down among its area's rules, or one of the recipe's areas above or below another: the recipe's order changes (rules fire top to bottom, so where places overlap a later rule works on what an earlier one left). An area's rules move with it as one block, before the first rule of the nearest area below that has rules (else after the last of the nearest above). Live: no restart; a moved rule keeps its runtime, mutes and log by its id, but its index (part of each firing's random draw) changes. The game's areas, *Other paint* and the selection don't move.
- Code: `Engine::move_rule`, `Engine::move_area` (`reorder_rules`); session `moveRule`, `moveArea`; `MemorySource::moveRule/moveArea`; `AreasList::canDrop`, `dropLine` and its tree's drag events.
- Tests: `tests/corrupt/reorder_test.cpp`; `tests/qt/memory_viewer_test.cpp` ("dragging reorders…", drops sent to the tree).
- Docs: the areas plan's *Reordering by dragging*; GUIDE "Areas"; QA 67.

**Areas that aren't rectangles, step 1: the shape in the engine (UX-17)** - a place can be a shape: any bytes in one memory, held as sorted runs (`corrupt::Shape`: a range is one run, a rectangle one a row) with the row width it was drawn at. Rules, a recipe's areas and `regions.json` take `"shape"`; per-byte ops pick its bytes, area ops work on the rectangle around it and write only inside it, aimed ROM rules keep the aimed bytes inside it, an area's paint is the painted bytes in it. Nothing in the app draws one yet: it shows as its bytes, and the rule editor keeps a rule's shape while its memory and ends stay.
- Code: `corrupt/area_ops.{h,cpp}` (`Shape`, `shape_region`, `validate_shape`, `apply_area_op(..., within)`), `Region::shape`, `Rule::shape`, `set_shape`, `rule.cpp` (pick, aim, validate), `recipe_json.cpp` (`get_shape`, `place_json`), `rule_text.cpp`, `explore.cpp`; app `RuleEditor` (`placeText`, `build`), `AreasList` (`sizeText`).
- Tests: `tests/corrupt/shape_test.cpp`; `tests/qt/rule_editor_test.cpp` ("a rule on a shape keeps it…").
- Docs: the areas plan's *Shapes other than rectangles, step 1*; README recipe format; QA 68.
- Gotchas: paint isn't tied to an area in the recipe (the patches inside its place are its paint), so two overlapping areas both list the same painted bytes. Imported pictures and the remote page's paint aren't clipped to an area. A rectangle area is one only at its own row width (picking it sets the width). The list is read from the recipe and `regions.json` twice a second, not every frame.

**Memory Map sidebar** - fixed hardware layout, plus live VRAM and ARAM layout from PPU/DSP registers.
- Code: `corrupt/memory_map.cpp` (MapArea, VideoLayout, SoundLayout; `video_map`, `sound_map`), `SnesCoreAccess::video_layout/sound_layout`.
- Tests: `tests/corrupt/memory_map_test.cpp`.
- Measure: `--map`.
- Docs: `memory-viewer-plan`; QA 14.

**Pixel view and row width** - memory as colours (cubehelix), rows a power of two >= sqrt(size) by default; row width 1-4096 (0 = auto); zoom 1-16; hover label.
- Code: `corrupt/byte_colour.cpp`, `qt/src/PixelView.cpp` (`setRowWidth`), viewer Hex/Pixels combo. Pixels is what the page opens in, the last view is kept between launches (`EmuConfig::corruption_memory_view`, set and heard by the dock through `setViewMode`/`onViewModeChanged`), and **Select All** (Cmd+A, `selectAll`) selects the whole memory without scrolling (UX-11).
- Tests: `tests/corrupt/byte_colour_test.cpp`, `tests/qt/pixel_view_test.cpp`.
- Measure: `--dump <dir>` writes raw `.bin` per target; env `CORRUPT_DUMP_DIR`, `CORRUPT_SHOTS_DIR` make the Qt tests render real memory PNGs.
- Docs: `memory-viewer-plan`; QA 15.

**Tile view** - decodes 2/4/8bpp and mode 7 tiles with the live palette.
- Code: `corrupt/tile_decode.cpp` (`snes_colour`), `MapArea.tile_format`, `MemorySource::palette()`, `qt/src/TileView.cpp`.
- Tests: `tests/corrupt/tile_decode_test.cpp`, `tests/qt/tile_view_test.cpp`.
- Docs: `memory-viewer-plan`; QA 16.

**Crash frequency overlay (#24)** - Danger (rate) and Crashes (count, gold) overlays; hot blocks get a gutter tick and outline; hover shows counts.
- Code: viewer overlays in `qt/src/MemoryViewer.cpp`, `CrashMap` counts.
- Tests: `tests/qt/memory_viewer_test.cpp`.
- Docs: `crash-frequency-plan`; QA 18.

**WRAM access map (#23)** - Reads (blue) and Writes (green) overlays of the game's own accesses (Activity only sees value changes).
- Code: `corrupt/core_access.cpp` (`WramAccessCounter`), `MemoryWatch::observe_accesses` (EMA per frame). Core: `S9xWramReads/S9xWramWrites` null-guarded counters in `getset.h` fast paths, `dma.cpp` (CPU->PPU source), `ppu.cpp` (register $2180).
- Tests: `guard_integration_test.cpp` ("the core counts the game's WRAM reads and writes", "the access counter feeds the memory watch").
- Measure: `--access [dir]` (dir writes `wram.reads.f32` etc.).
- Docs: `access-map-plan`; QA 19.
- Gotchas: off = free, on = about 0.9 ms/frame. Not counted: code fetched from WRAM, HDMA, SA-1.

## Phase 6: ROM corruption (#22)

Plan: `rom-corruption-plan` (six phases, each with "Phase N in detail"). QA 20-25; GUIDE "Corrupting the ROM". Model: a run = clean ROM + the run's edits; off keeps the damage; giving up restores clean.

**ROM target (phase 1)** - `Target::ROM` (up to 8 MB), trigger `at_load`, header and vectors locked.
- Code: `corrupt/rom_keeper.cpp` (RomKeeper: MemoryAccess decorator, clean copy, journal, revert/settle/restore_clean/borrow), `SnesCoreAccess::locked_rom`, `Engine::set_locked`, `RunControl` start order, `CoreAccess::reset_console`. Export ROM (`SnesCoreAccess::rom_image`) fixes the checksum on a copy.
- Tests: `tests/corrupt/rom_keeper_test.cpp`; `guard_integration_test.cpp` (locked header, classic at_load patch, Export ROM).
- Docs: `rom-corruption-plan` Phase 1; QA 20.

**Area ops, Paint, PNG (phase 2, the Photoshop way)** - shift, flip, levels, filter, stamp, fill on a rectangle; paint bytes with a brush; export/import PNG.
- Code: `corrupt/area_ops.cpp` (Area, Rect), `Rule.rect`, `corrupt/patches.cpp` (Patch: runs of hex, `Recipe.patches`, applied at run start), `PixelView` rectangle selection (a drag on the Memory page, Alt-drag elsewhere) and Paint mode, `qt/src/AreaImage.cpp` (PNG text chunk "snes9x-area"), session `setBytes`.
- Tests: `tests/corrupt/{area_ops,patches}_test.cpp`, `tests/qt/area_image_test.cpp`.
- Docs: `rom-corruption-plan` Phase 2; QA 21; starter `rom-region-shift`.

**Time echo (#94)** - a rule sets its whole place back to what it held 1 to 600 frames ago.
- Code: `corrupt/echo.{h,cpp}` (`EchoLog`: the place as each frame starts, before any rule writes, in shared 256-byte pages; `apply_echo`), op `echo` (an area op; `Op::frames_ago`), `RuleRuntime::echo`, so snapshots, rollbacks and tests ahead carry the past along; `Engine::on_frame` observes every echo rule, switched on or not. Rule editor page *Time echo* (seconds), `opWorksOn`. Starter `sprites-late.json`.
- Tests: `tests/corrupt/echo_test.cpp`; `guard_integration_test.cpp` suite "time echo"; `tests/qt/rule_editor_test.cpp`.
- Docs: `new-effects-plan` (2026-12-23); GUIDE "Time echo"; QA 79.
- Gotchas: not the ROM, picture or sound: only corruption changes those. What an echo wrote is part of the past the next one reads. The first `frames_ago` frames of a run do nothing.

**Code map and tracer (phase 3)** - learns which ROM bytes are opcode, operand, data or DMA by watching the game run.
- Code: `corrupt/opcodes.cpp` (256-entry table, disassembler), `corrupt/code_map.cpp` (flags, RLE file `S9XCMAP1`, CodeMapKeeper, Library `codemap.<user>.bin`), `RomTracer` in `core_access.cpp` (wraps all 6x256 opcode entries). Core: `S9xRomFlags`, `S9xRomFetchFrom/To` (`cpuexec.cpp`), `S9xMarkRom` (`getset.h`), `dma.cpp` loop.
- Tests: `tests/corrupt/{opcodes,code_map}_test.cpp`; `guard_integration_test.cpp` (lengths match core tables, marks byte for byte, chains with reset watch).
- Measure: `--codemap [file]` (cost: 4-7% of speed).
- Docs: `rom-corruption-plan` Phase 3; QA 22.
- Gotchas: `S9xMarkRom` uses `uintptr_t` (`pint` is signed and caused an out-of-bounds write). FF6's title runs from WRAM, so use warmup 1 and 18000 frames.

**Blame by execution (phase 4)** - a crash reverts the changed bytes the game actually ran, not guesses.
- Code: `corrupt/rom_blame.cpp` (RomBlame, ByteUse; `codeflag::Touched`), `ByteBlame` in `crash_guard.h`, `RomPolicy` in `policy.cpp` (recipe `rom_policy` revert|reroll), `RomKeeper::settle`, `CrashMapKeeper::learn_rom_by_use`.
- Tests: `tests/corrupt/rom_blame_test.cpp`; `guard_integration_test.cpp` ("blame by execution").
- Measure: `--guard`.
- Docs: `rom-corruption-plan` Phase 4; QA 23.
- Gotchas: viewer Changes overlay (orange) and hover show use counts. macOS bash 3.2 has no `wait -n`.

**Code-aware ops and aim (phase 5)** - opcode swap, branch flip, NOP out, and aim rules at a role (code, operand, data, DMA, used).
- Code: `corrupt/code_aim.cpp` (Aim, Role, swap families, `apply_code_op`), `OpType::OpcodeSwap/BranchFlip/NopOut`, `Engine::set_code_flags`, rule editor Aim group; starters `rom-branch-flips`, `rom-operand-nudge`, `rom-opcode-swap`.
- Tests: `tests/corrupt/{code_aim,code_rules}_test.cpp`; `guard_integration_test.cpp` (NOP-out, branch flip).
- Measure: `CORRUPT_CODEMAP=<file>` loads a saved map for guard runs.
- Docs: `rom-corruption-plan` Phase 5; QA 24.

**Survivors and pins (phase 6)** - changes that proved themselves can be pinned and re-applied at every run.
- Code: `corrupt/survivors.cpp` (`find_survivors`: survived and used >= 100 frames), `Pin` in `corrupt/patches.h` (`Recipe.pins`), `Engine::apply_pins/add_pins/remove_pins`, `RomBlame::set_pinned`, `qt/src/SurvivorsPanel.cpp` (on the Workshop's ROM page), session `pin/unpin`.
- Tests: `tests/corrupt/pins_test.cpp`, `tests/qt/survivors_panel_test.cpp`; `guard_integration_test.cpp` ("survivors and pins").
- Docs: `rom-corruption-plan` Phase 6; QA 25; GUIDE "Survivors and pins".
- Gotchas: a pin made on another ROM version is skipped and counted.

**Export ROM** - writes the corrupted ROM with a fixed checksum.

**Export Patch** (#134) - only what differs from the clean ROM, as a `.bps` anyone with the same game can use: `corrupt/bps.{h,cpp}`, `CorruptionSession::exportPatch`, the ROM page's button. Tests: `tests/corrupt/bps_test.cpp`; `guard_integration_test.cpp` has the core's own patcher apply one. QA 133.
- Code: `SnesCoreAccess::rom_image` in `corrupt/core_access.cpp`; the Workshop's ROM page.
- Tests: `guard_integration_test.cpp` ("Export ROM").
- Docs: `rom-corruption-plan` Phase 1; QA 20.

**Back to normal** - one button: engine off, clean ROM, back to the run's starting moment.
- Code: `CorruptionSession::backToNormal` and the first block of `betweenFrames`; the cockpit's button.
- Docs: `ux-pass-plan`; QA 0; GUIDE "Getting back to normal".

## Phase 3: UX and UI pass (#49)

**UX pass** - rebuilt panel, plain words, in-app guide, starters, Share/Import.
- Code: `qt/src/CorruptionDock.cpp`, `GuideWindow.cpp` (QTextBrowser rendering `GUIDE.md`; `showSection`), `Starters.cpp`.
- Docs: `ux-pass-plan`; QA 0; GUIDE (whole file).

**Visual UI pass** - native style, no app stylesheet, Tabler icons recoloured at paint time, light and dark first-class.
- Code: `qt/src/UiKit.cpp` (tones, `ui::icon`, heading/form helpers, ElidedLabel, StatusLine, `ui::audit`, which since UX-2 also lists every control and combo entry without a tooltip, `ui::itemTips`, and since UX-29 `ui::ownPopup` for lists that hide entries, and `ui::FixedLines` (UX-32) for changing text beside something that must stay put; since UX-6 `ui::numbersOnly` and `ui::numberField`, a validator for what `parse_number` reads and a clamp on leaving, used by the rule editor's address and value fields, the seed and Go to, since UX-5 `ui::rowBin`, the bin at the end of each line of the rules tables (panel and Recipe page), Also in This Recipe, Moments and the Areas list (QA 63); and `ui::leaveFieldsOnClickAway`, one application event filter the dock installs: a click that wouldn't move the focus itself clears it from a field; QA 61), `corrupt::hex_address` (5 digits wram/sram, 6 rom, else 4), icons in `qt/src/resources/corruption-icons`.
- Tests: `tests/qt/ui_kit_test.cpp`; UI tour (below).
- Docs: `ui-pass-plan`; project skill `.claude/skills/qt-widgets-ui`.
- Gotchas: offscreen cannot paint the macOS style (blank controls). A hand-written scratch config needs `[%General]` or `PauseEmulationWhenUnfocused` is ignored and the game pauses when another window takes focus.

**Cockpit and Workshop (#63)** - the panel keeps what you touch while playing (recipe, Corrupt/Stop, Back to Normal, Chaos, seed, Buttons, rules on and strength, one line each about the guard and the ROM, linking to the Workshop); everything else is one Workshop window with pages: Recipe (rules in full, *Also in This Recipe*: kept switches, changes, protects, pins, paint, with Remove), Functions, Memory (paint tools only while painting), ROM (status, what's learned, Export/Restore/Clear Paint, survivors), Safety (guard switches, now with the instant revert, crash status, save backups), Sharing (library, *Who's Here*, conflicts, remote control). The Corruption menu has New/Save As/Share/Import and the ROM and Sharing pages. Since UX-8 (choice A) the panel adds rules too (**+ Rule** by the Rules heading, `add_rule`, with an arrow to the Recipe page, `recipe_page`) and has New/Save As/Share/Import in a menu beside Save (`recipe_menu`), all through `RecipeActions`; its Rules section shows for a blank Untitled recipe too. QA 66. Since UX-18 a **Pause / Play** button (`pause`) under the game's name pauses and plays the game with the emulator's own pause (`EmuMainWindow::setPaused`, the one Emulation > Pause and Run use, through the dock's `Cockpit::setPaused` hook) and names the Pause/Continue key (*Pause (P)*); the panel's keys are read again whenever the shortcuts change (`EmuApplication::updateBindings` → `CorruptionDock::refreshKeys`). The game's name has its own line, shortened in the middle when it must be. QA 72. Since UX-19 each rule row has **Map** (`map_rule_N`), which opens its **Strength Map** (`StrengthMapDialog`, its game pad dialog `PadDialog`), and a mapped rule shows a game pad icon. QA 71.

**Strength maps (UX-19)** - inputs that move a rule's strength while corrupting: a front end key or button, or the game's pad button on P1-P8 or any pad; set while held, set, add, subtract (a press), add or subtract while held (a frame); 0-100 with decimals, the rule's strength a whole percent. Engine: `corrupt/strength_map.{h,cpp}` (`step_strength_map`, `input_down`), `Rule::strength_map` (`"strength_map"` in the recipe, README), `Engine::set_held_inputs` / `set_rule_strength_map`, the state in `RuleRuntime::map` (runs ahead and restores carry it). App: `CorruptionSession::setKeyHeld` (from `EmuApplication::input_observer`, which the main window's key filter and `reportBinding` call for every input, bound or not), pads from `CoreAccess::pads()`; `CorruptionControl::setStrengthMap`. Tests: `tests/corrupt/strength_map_test.cpp`, Cockpit tests. Plan: `2026-12-19-strength-map-plan.md`. QA 71. Since UX-20 an input can count while **not held** (`MapInput::not_held`, `"not": true`, the window's *Not held* column): its press is letting go, and no press is counted when a map starts (it starts from the frame before's inputs). Since UX-21 **Revert** and **Revert while held** put the rule's own changes back, newest first, by firing or by byte (`MapChange::Revert*`, `RevertBy`, `"by"`): `corrupt/revert_log.{h,cpp}` keeps the extent of what the rule changed (each byte once, its value before the rule, the firing that changed it last; a byte changed since is left alone), only while the map has a Revert entry, in `RuleRuntime::revert`; the rule doesn't fire in a frame it reverts. Since UX-22 the Change choices are reworded for a Not held input (*Add every frame not held*, *Set on release*). Since UX-23 a map has a **base strength on reset** (`Rule::strength_reset`, `"strength_reset"`, -1 none): `Engine::reset_strengths()` sets it when a run starts (`set_active` from off, `reroll`), only for rules whose map has entries; a new map in the window gets it at the rule's strength. Offered for rom, picture, vram, cgram and oam (`revert_suits`), greyed on the RAMs. Tests: `tests/corrupt/revert_log_test.cpp`.
- Code: `qt/src/CorruptionControl.hpp` (`PanelStatus`, which `CorruptionSession::Status` now is, and the interface), `SessionControl.cpp`, `Cockpit.cpp`, `Workshop.cpp`, `WorkshopPages.cpp` (RecipePage, RomPage, SafetyPage, SharingPage), `RecipeActions.cpp`, `FunctionsPage.cpp` and `SurvivorsPanel.cpp` (were the Functions and Survivors dialogs), `EmuMainWindow.cpp` (menu); session `setInstantEnabled`, `removeKept`, `playerName`; `Library::players`.
- Tests: `tests/qt/{cockpit,workshop,buttons_bar}_test.cpp` (with `fake_control.h`), `tests/corrupt/{buttons,live_library}_test.cpp`; the UI tour photographs the cockpit and every page.
- Docs: `cockpit-workshop-plan`; QA 38; GUIDE "The panel and the Workshop".
- Always a recipe (#74): a game loads with a blank **Untitled** recipe (`newRecipeLocked({})` at the end of `gameLoaded`); everything lands in it, the made-up names (*Painted*, *Switches*, …) are gone, and the name comes at Save. *Blank* (Untitled with nothing in it, `blankLocked`) counts as no recipe for the Start card, Corrupt, Save and the remote page; `confirmDiscard` asks about any Untitled content. The Workshop names the recipe above its pages and in its title (`recipe_state`, `setWindowModified`); Functions, Memory, ROM, Safety and Sharing each say what of them is the recipe's. Tests: `cockpit_test.cpp`, `workshop_test.cpp`, the tour's *untitled* lines and `02a`–`02c` pictures. Plan: `cockpit-workshop-plan` #74; QA 50.
- The Safety page explains its switches (#76): each switch keeps a Secondary line under it (and as its accessible description) saying what it watches for, what it does, what it costs, what off means, whether it has anything to do for this recipe and what it has done (`guard_note`, `ahead_note`, `instant_note`, `policy_note` in `WorkshopPages.cpp`; `PanelStatus::test_first_seconds`). Two switches renamed: *Test ROM changes before they reach the game*, *Undo a ROM change the moment it derails the game*. Replaces review item 15's Careful/Balanced/Wild preset, rejected: presets hide what a setting does. Tests: `workshop_test.cpp` (#76 cases). Plan: `cockpit-workshop-plan` #76; QA 51.

**Panel quick wins (#64)** - after a look at every window with a real library: a state bar at the top of the cockpit (*Corrupting · 0:13 · 6 changes* in the accent colour, *Stopped · …* tinted, idle and normal plain) instead of the run line; the message line shows a short headline that fades after 12 s (the full text on hover) and keeps its height so Corrupt never moves; the title is the ROM's file name; a frameless seed; the guard and ROM lines are whole links with an icon and a chevron; *(new)* for an unsaved recipe; no Refresh buttons (Functions re-sorts when shown, survivors refresh every 2 s keeping the selection); Sharing hides the remote fields while it's off; the Workshop opens on its last page and size; stub functions no longer count as switched off.
- Code: `Cockpit::showState`/`setLink`/fade timer, `PanelStatus::message_detail` and `rom_name`, `CorruptionSession::note(text, detail)`; `headline` next to `summary` in `GuardOutcome`, `InstantRevertResult` and `AheadResult`; `function_off()` in `corrupt/calls.h`; `Workshop::onClosed` and `CorruptionDock::openWorkshopAgain` with `WorkshopPage/Width/Height` in the `[Corruption]` settings; `SurvivorsPanel::refresh` updates in place when the bytes are the same; `tests/qt/ui_tour.sh` takes `TOUR_LIBRARY=<dir>` (tours with a copy of a library).
- Tests: `calls_test` (stubs), headline checks in `crash_guard_test`, `instant_revert_test`, `test_ahead_test`; `cockpit_test` (state bar words and colour, message fade without moving Corrupt, title, *(new)*, frameless seed, whole-line links), `workshop_test` (remote fields, no Refresh, onClosed, Functions re-sort), `functions_page_test` (growing counts fit).
- Plan: [2026-11-02-cockpit-workshop-plan.md](2026-11-02-cockpit-workshop-plan.md), *Quick wins*. QA: 39.

**Workshop width and sidebar notes (#65)** - Recipe, ROM, Safety and Sharing keep a readable width (about 100 characters, never less than the page needs); Functions and Memory fill the window. The page list is a summary: a note beside each name (*3 rules · unsaved*, *2 off*, *40 painted*, *14 changed*, *1 crash* / *guard off* in the warning colour, *2 here* / *remote on*), updated twice a second whichever page shows.
- Code: `sidebar_notes()` in `qt/src/WorkshopPages.cpp`; `Workshop::readableWidth`, `capped()`/`capPages()` (again on show, after the Mac's polish), `NoteDelegate`, `NoteRole`/`NoteWarningRole`, notes also in `Qt::AccessibleTextRole`; who's here read every 5 s.
- Tests: `tests/qt/workshop_test.cpp` (the notes, the sidebar following the session, widths in a 1,600 px window).
- Plan: same doc, *The Workshop reads like a page*. QA: 40.
- A small Workshop (#68): the Memory page's combo boxes may be shorter than their longest choice, Go to and Clear Hits start its second row, Export/Import PNG are one *Picture* menu, *What's where* goes down to 130 px, and the page scrolls with its picture at least 260 px tall; the Workshop's scroll areas take their page's minimum width (`fitWidth`). Smallest: 869 × 450 (Fusion), 894 × 324 points (Mac). Test: every page at the smallest size gets its minimum width. QA 44.
- What follows Where in the rule editor (#69): the op list is grouped (*Bytes*, *Areas, like a picture*, *Code: the ROM only*; headings are enabled but not selectable), code ops (`rom_only`: code, jump and function ops) and their heading are listed only when the target is the ROM (UX-4: hidden rows of the combo's list, and disabled so the keyboard passes them), a memory the game lacks is left out of Memory and Copy from unless the loaded rule is on it (`hide_missing_targets`: then greyed, with why), and leaving the ROM with one picked selects Random value with a note (`op_note`); pages are found by `page_index`, not the combo row. Every entry and heading has its own tooltip (UX-1: `op_tip`, what it does and which memory; a greyed one adds why). From and To clamp to the memory on leaving the field, and picking a memory by hand (`activated`, not on load) fills its whole range (UX-3: `clamp_address`, also the swap, stamp and copy fields). QA 45.
- Normal, Stay Here (#70): `CorruptionSession::backToNormal(stay_here)` skips loading the run's start; `PanelStatus::normal_here`; `CorruptionControl::normalHere`; the cockpit's `normal_here` button under Back to Normal; remote action `normal_here` and its button. QA 46.
- An area's size, typed (UX-37): `AreasList::resizeTo` (the double-clicked size column; `Tree::edit` keeps it apart from the name), `corrupt::resized`/`can_resize` and `check_library_area` in `recipe_areas`, `Engine::put_area` and, for the game's kept areas, `Engine::move_region` through `CorruptionSession::saveRegion`. Tests: `recipe_areas_test`, `memory_viewer_test` (*typing an area's size*); tour `15d`. QA 98.
- Addresses as RAM maps write them (UX-35): `corrupt/typed_place.{h,cpp}` (`typed_place`: an address or a range, and which memory it says it's in; `typed_address`, the Triggers window's, moved here; `work_ram_address`). Used by `MemoryViewer::goTo` (picks the place) and `RuleEditor`'s address fields (`settle_address` on leaving or a paste, `address` while typing); `ui::addressesOnly` limits the keys. ROM CPU addresses aren't read. Tests: `typed_place_test`, `memory_viewer_test`, `rule_editor_test`; tour `15c`. QA 96.
- A new seed every start (UX-42): the cockpit's `new_seed` box, *Always new*. `Recipe::new_seed`, `"seed": "new"` in the file (the run's own seed isn't written, so a run doesn't mark the recipe as edited); `Engine::set_active(on, fresh)` takes the seed from the session, the engine never rolls one itself. Typing a seed (`setSeed`) takes the box off. A kept moment's recipe gets the run's seed. Don't roll inside a run: rollbacks, tests ahead and moments play frames again and need the same dice. Tests: `engine_test`, `recipe_json_test`, `cockpit_test` (*UX-42*); QA 103.
- Start without a reset (UX-34): the cockpit's `reset_at_start` box, shown when `rom_at_start(recipe)` (`run_control.h`: at_load ROM rules, ROM paint, pins). `Recipe::reset_at_start` (JSON `reset_at_start`, written only when false), read by `RunControl::between_frames`; `Engine::set_reset_at_start` restarts nothing. `corrupt-smoke` follows it, and since then resets its clean run for painted recipes too. Super Mario World with 131 painted bytes, 1800 frames guarded: no crash either way; 2 of the bytes used after a reset (it sits in its intro), 11 without. Tests: `run_control_test`, `recipe_json_test`, `cockpit_test`, `guard_integration_test`. QA 95.
- Reset and keep corrupting (UX-33): the cockpit's `reset_and_continue` button and each rule row's `reset_rule_N`; `CorruptionControl::resetRule/resetAndContinue`, done between frames by `corrupt/live_reset.{h,cpp}` (`LiveReset`): `Engine::reset_rule`, `RomKeeper::clean_now` (journalled, so rollbacks stay exact) and `clear_chips`. The run isn't restarted: a start with ROM paint power-cycles the game. A crash guard rollback to before a reset does it again. What a rule changed: `RuleRuntime::revert` for the small memories (always kept there now; in checkpoints), `RomExtent` in `corrupt/revert_log.h` for the ROM (one table beside the run). Cost at worst, all of VRAM rewritten every frame: 1 ms a frame, 1 ms a checkpoint. Tests: `tests/corrupt/live_reset_test.cpp`, `cockpit_test.cpp`, `guard_integration_test.cpp` (real core: no reboot, a crash after it). QA 94.

**Paint with a draft, a history and a crash watch (#66)** - from a play-test: ROM paint crashed and nothing rolled back (the guard only watches while corrupting, and paint was rollback-proof). ROM strokes are drafted (tinted in the pixel view) and go in together with **Apply Paint**, which takes a restore point and watches ten seconds for a crash, corrupting or not; a crash loads the restore point, takes the batch out and puts its strokes back in the draft. Every stroke undoes and redoes (Cmd+Z / Shift+Cmd+Z), with a Paint History list; other memories paint live with undo. **Corruption > Start Games Paused** opens a game before its first frame. Remote ROM paint is a stroke and an Apply in one.
- Code: `corrupt/paint_history.{h,cpp}` (`PaintHistory` over `PaintStore`: Draft/Live/Applied/Discarded entries, `dab`/`end_stroke`, `undo`/`redo`/`go_to`, `draft`, `apply`, `take_back`, `rows`), `corrupt/paint_store.h` (`RecipePaintStore`: ROM keeper `write_at_start`, engine patches, locked and guarded skipped), `corrupt/paint_watch.{h,cpp}` (`PaintWatch`, 600 frames, the guard's detector config), `patch_byte`, `Engine::remove_patches`; session `paint/endStroke/applyPaint/undoPaint/redoPaint/goToPaint/discardDraft/paintRows/paintNews/setBytesNow`, `watchPaint` first in `betweenFrames`, `is_paused` (Apply at once while paused), `lookNow` (snapshots without a frame), `MemorySnapshot::draft`; `MemoryViewer` paint bar and history, `PixelView::onStrokeEnd` and draft marks; `EmuConfig::corruption_start_paused`; `PanelStatus::paused`. The eraser (2026-12-10): `PaintHistory::erase` and `erasing`, `PaintEntry::erase`/`erasers`, `Written::unpatch`, `PaintStore::unpainted` (the clean ROM's byte), session `erasePaint`/`paintedOffsets`, the viewer's `eraser` button, `PixelView::setErasing`/`setPainted`. QA 65.
- Tests: `tests/corrupt/{paint_history,paint_watch}_test.cpp`; `guard_integration_test.cpp` (a stroke of STP over the main loop taken back with corruption off; a harmless one kept); `memory_viewer_test.cpp` (draft bar, Apply/Throw Away for the ROM only, undo/redo keys, history rows, draft marks, the Eraser); the eraser's cases in `paint_history_test.cpp` and one on the real core in `guard_integration_test.cpp`; `cockpit_test.cpp` (paused). The UI tour paints 1 KB of STP on Pocky & Rocky and photographs it taken back.
- Plan: [2026-11-02-paint-draft-plan.md](2026-11-02-paint-draft-plan.md). QA: 42.

## Phases 8 and 9: game-aware (#25, #26, #32, #34, #35, #58-#61)

**Jump tables (#25)** - finds tables of jump targets from indirect jumps the game ran.
- Code: `corrupt/jump_tables.cpp` (JumpLog noted by `RomTracer` for opcodes 7C/FC/6C/DC; `find_jump_tables`; JumpLogKeeper; Library `jumps.<user>.json`), `SnesCoreAccess::rom_offsets`, viewer Jumps overlay and hover, the ROM page's line.
- Tests: `tests/corrupt/jump_tables_test.cpp`; `guard_integration_test.cpp` (tracer notes both dispatch kinds).
- Measure: `--jumps [file]`.
- Docs: `pointer-swap-plan`; QA 26.
- Gotchas: likely entries must point at code that RAN; a looser rule exploded on HiROM.

**Pointer swap (#32)** - swap a table entry for another real target of the same jump site, so the game runs a wrong but valid routine.
- Code: `corrupt/pointer_swap.cpp` (SwapSlot, donors), `OpType::PointerSwap`, `AimedBytes.swaps` (not `slots`: a Qt macro), `Engine::set_jump_tables`; starters `rom-pointer-swap`, `rom-pointer-roulette`.
- Tests: `tests/corrupt/pointer_swap_test.cpp`; `guard_integration_test.cpp` ("a pointer swap makes the dispatcher run another real routine").
- Measure: `--swaps [seeds] [count]` (swap vs random bytes vs clean).
- Docs: `pointer-swap-plan`; QA 26.

**Call graph (#26)** - the tracer notes every call from ROM into ROM (`JSR` 20, `JSL` 22, `JSR (a,X)` FC) and folds them into functions: entry, near/long/mixed, calls, callers, frames run in all, and *now* (frames of the last 300).
- Code: `corrupt/calls.cpp` (CallLog noted by `RomTracer` via `note_call` and `note_jump`; CallKeeper with `end_frame` each frame, `functions()`, `forget_now` on state load; `busiest`; Library `calls.<user>.json`, merged), session `call_log` (loaded with the code map, saved once a minute and on close), paused with `note_jumps(false)` during runs ahead.
- Tests: `tests/corrupt/calls_test.cpp`; `guard_integration_test.cpp` suite "call graph"; test ROM `build_calls` (near, long, mixed via PHK+JSR, inline data after a JSR).
- Measure: `--calls` (speed with and without, functions found after 10 s, 1 min, 5 min, the busiest).
- Docs: `functions-plan`.
- Gotchas: counts frames, not calls (a loading loop calls one function hundreds of times in a frame). Mixed functions (called both ways) can't be switched off; none turned up in Goof, Pocky, FE4 or FF6. FF6's title screen runs from WRAM, so nothing is learned there (#30).

**Kill switches (#34)** - turn a function off live: a return (RTS/RTL, as it's called) at its entry. The switch's state is the ROM byte, so rollbacks, the crash blame, the instant revert and Back to Normal keep it honest.
- Code: `Switch` in `corrupt/patches.h` and `Recipe::switches` (`"switches"`: entry, return, was, hotkey, start_off, note), `Engine::flip_function` / hotkey flips at the start of `on_frame` (through the ROM keeper, not logged as a rule's write; kept through runs ahead via `pending_flips`), `apply_switches` at run start after the pins, `OpType::Kill` (`"kill"`, `"pick": "any"`; `AimedBytes.functions`, busiest 64 per run, `Engine::set_functions`); `qt/src/FunctionsPage.cpp` + `FunctionSource.hpp`, session `functions/flipFunction/keepSwitch/forgetSwitch`, the Workshop's Functions page and the cockpit's ROM line; rule editor *Turn functions off (ROM)*; starter `rom-function-roulette`. Starter ROM ranges are fitted to the game on load.
- Tests: `tests/corrupt/kill_switch_test.cpp`; `guard_integration_test.cpp` suite "kill switches" (near, long via a recipe hotkey, rollback, inline data caught by the instant revert); `tests/qt/functions_page_test.cpp`.
- Measure: `--kill [seeds] [count]` (busiest functions off vs random opcodes vs clean, unguarded): 6 off in a minute left the game running and moving in 31 of 35 runs (Goof, Pocky, FE4, FF6), against 7 of 35 for random code bytes.
- Docs: `functions-plan`; GUIDE "Turning the game's functions off"; QA 33.
- Gotchas: switches only flip while corruption is on (the engine is the only writer during a run). The Functions page keeps its row order while shown and re-sorts when it's shown again, so nothing moves under the mouse. Off means `function_off()` (calls.h): the first byte is the return and the clean ROM's isn't, so a one-byte stub that only returns isn't counted as switched off.

**Only the ones that show (#107)** - a rule that turns functions off can pick only from those the game was seen or heard to be different without, and went on without. The starter *Skipped beats* does.
- Code: `Op::showing` (`"pick": "showing"`), `Engine::set_showing` (asked until there are some, then with the list every 5 s), `shows_and_goes_on` in `effect_probe.h`; session `effectsForRules` starts the finding by itself while such a rule runs and nobody has found any (again after 20 s). Rule editor: *Pick from* (`kill_from`). `tests/headless/showing.h` for the tools and the explorer's process.
- Tests: `kill_switch_test.cpp` ("showing picks only"); the engine boundary and `ui::audit` cover the rest.
- Measure: `--kill` arms `told` (such a one off for good), `skiptold` (skipped each frame), `skipsafe` (all but the ones that stop it), and the `seen` lines.
- Docs: `2026-12-30-spree-plan`; GUIDE "Turning the game's functions off"; QA 113.
- Gotchas: found out on the ROM as it is, so with other rules' changes in it. The list is the place's where it was made; what is known stays until another game is loaded.

**Surprise Me (#109)** - a button on the Functions page that finds three lines of the running code that do something when changed and that the game survives together, and changes them.
- Code: `corrupt/line_mix.{h,cpp}` (`LineMix`: lines alone until enough do something, then sets of three for 10 s; `LineMixConfig`), `FunctionToTry::also` in the probe. Session `surprise`, `surpriseStep`, `linesThatMayShow`, `endSurprise`; the changes are ordinary recipe changes, `surprise_changes` remembers which to take back for the next.
- Tests: `tests/corrupt/line_mix_test.cpp`; `functions_page_test.cpp` ("Surprise Me"); the tour's `17u` and `17v`.
- Speed: `EffectProbe` plays only the tries whose bytes the game uses in those frames, from just before the first use (`CoreAccess::watch_rom_use`; `CORRUPT_LINES_CHECK=1` with `--lines` plays them all as well and counts answers that differ: 0). `common/video/std_chrono_throttle.cpp` keeps the app at full speed with the Mac's lid closed, when macOS stretches ordinary sleeps. Both: `2026-12-31-spree-plan`.
- Measure: `corrupt-smoke <rom> <recipe> <frames> <warmup> --mix [sets] [lines]` (`CORRUPT_MIX_OUT=<dir>` keeps the chosen sets as recipes).
- Gotchas: a line can show something and go on, and still land where no code is; the instant revert puts it back at once (one in six, `CORRUPT_MIX_LANDS=1` with `--mix` counts). So `EffectProbe::take_derail` watches as it does, `FunctionEffect::lands` says so, and `LineMix` leaves them out.
- Docs: `2026-12-30-spree-plan`; GUIDE "Changing how a function works"; QA 115.

**What does the memory do? (#114)** - bytes of work RAM are changed ahead, unseen, just before the game reads them; the Memory page colours what became of the game, and a rule can pick only those that did something.
- Code: `corrupt/byte_effects.{h,cpp}` (`ByteProbe`: sixteen at a time, by when they're first read, halved where something happens; `ByteEffect::worth_it`), on `EffectProbe` (`FunctionToTry::ram`, `first_read`, `try_next`). `Rule::showing` (`"showing": true`, wram only), `Engine::set_ram_showing`. Session `findBytes`, `tryBytes`, `bytesStep`; `qt/src/BytesState.hpp`. Memory page: *Colour by* Effect, buttons `find_bytes` and `try_bytes`; rule editor `showing`.
- Tests: `tests/corrupt/byte_effects_test.cpp`; `guard_integration_test.cpp` (the text box ROM); `memory_viewer_test.cpp`, `rule_editor_test.cpp`; the tour's `17w` to `17w3`.
- Measure: `corrupt-smoke <rom> <recipe> <tried one at a time> <warmup> --bytes [runs] [bytes at a time]` (`CORRUPT_BYTES_FILM=<dir>` keeps the pictures of clean, any byte and those that did something; `CORRUPT_BYTES_EVERY` frames between pokes).
- Docs: `2026-12-31-spree-plan`; GUIDE "What does each byte do?" and "Picking bytes by what the game does with them"; QA 121.
- Gotchas: answers are for that place in the game, kept until another game is loaded and never shared. A byte the game writes before it reads does nothing, so most of a memory stays uncoloured. With `showing` and nothing known yet, the rule does nothing until the first answers come.

**Another function in its place (#116)** - *Stand In…* on the Functions page: 40 of the game's other functions are tried in this one's place, unseen, and those that do something of their own are shown as pictures to put in.
- Code: `corrupt/stand_in.{h,cpp}` (`stand_ins` picks and orders them, `entry_widths`, `another_way` tells them from the function being off), `ChangeKind::StandIn` (`"kind": "stand_in"`). Session `standIns`, `FunctionRow::stand_in`, tried through `tryEach` (#108; `TriesState::ask` says whose answers they are). `qt/src/StandInWindow.*`.
- Tests: `tests/corrupt/stand_in_test.cpp`, `tests/qt/stand_in_window_test.cpp`; the tour's `17x`.
- Measure: `corrupt-smoke <rom> <recipe> 1 <warmup> --become [each]` (`CORRUPT_STEER_PNG=<dir>`: a picture and a recipe of every one that does something).
- Docs: `2026-12-31-spree-plan`; GUIDE "Another function in its place"; QA 122.
- Gotchas: tried from where you are in the game. While one is in, the function's own lines do nothing: *Change It* says so.

**The game's own knobs (#126)** - *Knobs* on the Functions page: finds the numbers in the code and its tables that are speeds, gravity or places, and gives each a slider that turns it in the running game.
- Code: `corrupt/knobs.{h,cpp}` (`measure_knob`: the sprite table and the backgrounds' scroll, frame by frame, of five runs, as it is, a step less and more, three steps less and more. A knob's two directions move things opposite ways and three steps go on the same way; `grows` tells a speed, which adds up, from a place. `turned`: quarters of its size, signs kept; `turn_together`, `fill_in`: a table's equal numbers are one). `snes9x-explore <rom> <moment> --knobs DIR [--part K/N] [--seconds 8]`. `qt/src/KnobRunner.*` (three niced processes), `qt/src/KnobsWindow.*`, session `justPlayed` (the recorder's last seconds) and `turnTo` (ordinary recipe changes).
- Kept, named and shared (#127): `Library::load_knobs/save_knobs` (`knobs.<you>.json`, pictures in `knobs/`), `known_knobs` merges everyone's, `fits` leaves out those of another ROM; session `knobs`, `foundKnob`, `nameKnob`, `forgetKnob`. The window's rows follow that list.
- **Surprise Me** (#128): `surprise_turns` (a speed at least, places up to eight), one `turnTo` for all. `romSoon`: the ROM with what a paused game still has to do. Eight knobs turned: 58 of 60 minutes go on, eight other numbers 21 of 60 (`SNES9X_KNOBS_LAST`).
- Tests: `tests/corrupt/knobs_test.cpp`, `library_test.cpp`, `tests/qt/knobs_window_test.cpp`; the tour's `17z`.
- Measure: `SNES9X_KNOBS_ALL=1` says what every number did, `SNES9X_KNOBS_CLEAN=1` takes the moment's changes out, `SNES9X_KNOBS_WALK=1` plays it with someone walking and pressing buttons, `SNES9X_KNOBS_SET=<hex offset>:<width>:<steps>,...` writes the moment with those turned (for films). Numbers in the plan.
- Docs: `2026-12-31-spree-plan`; GUIDE "The game's own knobs"; QA 130.
- Gotchas: only what moves: a timer or a count of lives isn't found. Only what moved in those seconds. In a moment full of corruption it finds little.

**What could happen here? (#117)** - *What If…* on the Functions page: pictures of what the game could do from this moment, each with one change to its code and each unlike the others. Pick one and it happens; the next ones are tried on top of it.
- Code: `corrupt/what_if.{h,cpp}` (`WhatIfPicker` picks what to try, a third of the tries on data the game reads in those seconds (#118, `data_bytes`, `ChangeKind::Data`, recipe kind `data`), the rest lines and stand-ins half each, oftener in functions that gave something new; `WhatIfs` says whether a picture is new, by blocks of 4 x 4 pixels that differ from the clean game; small ones in the same spot are one, `same_spot`). Session `whatIf`, `stopWhatIf`, `pickWhatIf`, `undoWhatIf`, `whatIfStep`; `qt/src/WhatIfWindow.*`. What you pick is an ordinary recipe change.
- Tests: `tests/corrupt/what_if_test.cpp`, `tests/qt/what_if_window_test.cpp`; the tour's `17y` and `17y2`.
- Measure: `corrupt-smoke <rom> <recipe> 1 <warmup> --what-if [most]` (pictures found, by the share of data), `--what-data [most]` (random, nudged, near and zero bytes against code), `--what-if-on-top [picks] [runs]` (does the game go on with one after another in). `CORRUPT_STEER_PNG=<dir>` keeps pictures and recipes, or the film.
- Docs: `2026-12-31-spree-plan`; GUIDE "What could happen here?"; QA 123.
- Gotchas: a look ends with 18 new pictures or 400 tries. A picture is of the 2.5 s after the moment it was tried from, so in a changed scene it may do something else. While the game is paused a pick waits for the next frame, so the look that follows gets it from `what_queued`.

**Slow Rot (#113)** - Surprise Me that goes on: one more line every so often, tried on top of those before; with ten in, the oldest is mended for each new one.
- Code: `corrupt/rot.h` (`Rot`: the time and the lines), `LineMixConfig::most` and `gentle_only`. Session `rot`, `mendRot`, `rotStep`, `putBack`; it finds a line through `surpriseStep`. The menu button on the Functions page (`addRotMenu`).
- Tests: `tests/corrupt/rot_test.cpp`, `line_mix_test.cpp`; `functions_page_test.cpp` ("Slow Rot"); the tour's `17v2` and `17v3`.
- Measure: `corrupt-smoke <rom> <recipe> <frames per line> <warmup> --rot [lines] [runs]` (`CORRUPT_ROT_GENTLE=1 CORRUPT_ROT_DROWNED=0.4` as in the app; `CORRUPT_ROT_LIST=1` names the lines, `CORRUPT_ROT_FILM=<dir>` keeps every picture of the first run and the clean one).
- Docs: `2026-12-31-spree-plan`; GUIDE "Changing how a function works"; QA 120.
- Gotchas: it plays ahead from where you are, so a menu gives menu surprises. The random order isn't from the recipe's seed: the recipe keeps the changes, not the choice.

**What does each line do? (#108)** - in *Change It*, every line of the function is tried ahead changed, unseen, and a column says what became of the game; the line picked shows two pictures and has the choice that did it ready to apply.
- Code: `corrupt/line_tries.{h,cpp}` (`line_tries`: a number at a quarter and three times its size, a decision the other way, the other half of a pair, a call skipped; `tells_more` picks the answer to show), `EffectProbe` (`FunctionToTry::bytes`). Session `tryEach`, `triedEach`, `stopTrying`, `linesStep` (after *What Do They Do?* when both are asked). `FunctionEditor` button `try_lines`, column *Tried*; `qt/src/EffectView.*` is the picture pair, shared with the Functions page.
- Tests: `tests/corrupt/line_tries_test.cpp`, `effect_probe_test.cpp`; `function_editor_test.cpp` ("What Does Each Line Do?"); the tour's `17t`.
- Measure: `corrupt-smoke <rom> <recipe> <frames> <warmup> --lines [most]` (the functions that show; `CORRUPT_STEER_PNG=<dir>` for the pictures).
- Docs: `2026-12-30-spree-plan`; GUIDE "Changing how a function works"; QA 114.
- Gotchas: a line that is changed now isn't tried. The answers go when the window closes.

**What do they do? (#106)** - each function that runs is tried ahead with it off, unseen, and the Functions page shows what became of the game, with a picture of before and after.
- Code: `corrupt/effect_probe.{h,cpp}` (`EffectProbe`: from one instant and with the same buttons, 150 frames with everything on and 150 for each function with the return at its entry; the picture every tenth frame, the notes, reboots and halts; in slices, each leaving the core and ROM as they were, and all on the ROM as it was at the start). `differing_box` and `cut` in `corrupt/picture.cpp`. Session `findEffects`, `effectsStep` (9 ms of each frame, the frames in a step fitted to that; 80 ms slices while paused), `FunctionRow::effect`; `FunctionsPage` button `effects`, column *Without it*, filter *Does something*.
- Tests: `tests/corrupt/effect_probe_test.cpp`; `functions_page_test.cpp` ("What Do They Do?"); the tour's `17p` and `17q` (needs `SNES9X_UI_TOUR_STATE`, and the tour is slow, so it's still looking there).
- Measure: `corrupt-smoke <rom> <recipe> <frames> <warmup> --effects [count]` (`CORRUPT_STEER_PNG=<dir>` for the pictures, `CORRUPT_EFFECT_SLICE`).
- Docs: `2026-12-30-spree-plan`; GUIDE "Turning the game's functions off"; QA 112.
- Gotchas: answers are for that moment and those buttons, kept until another game is loaded, not shared. Notes are compared as a list, so a tune a frame late isn't another tune.

**Skipped beats (#105)** - a function that is skipped in a share of the frames, others each time; the Skip slider on the Functions page, or a few random busy ones each frame.
- Code: no new op. `corrupt/skip_rule.{h,cpp}` (`skip_rule`: a `kill` rule on one entry, `pick: any`, `put_back` 1, every frame, count 1, so below one function strength is the chance it fires; `skips_function` tells one; `leave_to_skips` lets it in through the guard on its own function). Session `skipFunction` (adds the rule, moves its strength, 0 removes it), `FunctionRow::skips`; `FunctionsPage` slider `skip`. Starter `rom-skipped-beats`.
- Tests: `tests/corrupt/skip_rule_test.cpp`; `functions_page_test.cpp` ("the skip slider"); the tour's `13`.
- Measure: `--repeat` has the arms `1in2`, `1in4` and `coin`; `--kill` has `skips`; `--guard` learns the functions first and keeps a crash map, for rules on functions.
- Docs: `2026-12-30-spree-plan`; GUIDE "Turning the game's functions off"; QA 111.
- Gotchas: `test_first` must be false, or a test ahead of every frame holds it for ever. A regular every-other-frame pattern can miss a game that works in every second frame anyway, so it's a coin toss.

**Function audition (#95)** - on the Functions page, hold H (or *Hold to Turn Off*) and the selected function is off; let go and it's back; the arrow down goes on to the next.
- Code: `corrupt/function_audition.{h,cpp}` (`FunctionAudition`: a kill switch's flip on, and `RomKeeper::settle` to put it back, which takes the byte out of the ROM's journal so no rollback turns it off again), session `holdFunctionOff`, `FunctionSource::holdOff`, `FunctionsPage::eventFilter`.
- Tests: `tests/corrupt/function_audition_test.cpp`; `guard_integration_test.cpp` suite "kill switches"; `tests/qt/functions_page_test.cpp`.
- Docs: `new-effects-plan`; GUIDE "Turning the game's functions off"; QA 80.
- Gotchas: focus leaving the table, hiding the page and closing it all let go: a key's release goes to whoever has the focus. A paused game shows nothing, and the page says so.

**Function bodies and guards (#58)** - where each function's code ends, walked from its entry over the code map (no tracer cost), and guards: the bodies of functions in play (a switch, a protect, or switched off from the window) are skipped by every rule and by paint.
- Code: `corrupt/function_body.cpp` (`function_body`/`function_bodies`: opcodes the map knows only, branches both ways, `BRA`/`BRL`, `JMP $abs` in its bank via `RomAddresses`, past calls when what follows ran, stops at returns, indirect and long jumps, 4 KB cap); `corrupt/function_guard.cpp` (`functions_in_play`, `guard_mask` with deep = callees through the call log, `guard_cleanup`, `own_bytes`, overlay `function_marks`/`function_at`); `Protect` and `Recipe::protects` (`"protect"`: entry, deep); `Engine::set_guarded` (rules and patches skip it via `rules_locked`; switches, pins don't); `HotMask::add`/`count`. Session: `findBodies` (every 5 s when the call log or map grew, on the clean ROM), `rebuildGuard` (when dirty and every 5 s; cleans guarded bytes with `rom.settle`), paint's "Kept N bytes as they were: guarded by …", `window_off`; Functions window *Size* column, *Protect* / *And what it calls*, *Show in ROM*; viewer overlay *Functions* (`MemoryPane::Overlay::Functions`, `snap.functions`, `snap.function_list`) and hover "in function …"; `MemoryViewer::showRange`; the ROM line's "(N off, M guarded)".
- Tests: `tests/corrupt/function_body_test.cpp`, `tests/corrupt/function_guard_test.cpp`; `guard_integration_test.cpp` suite "function bodies and guards" (test ROM `build_bodies`: the body exact; guarded with what it calls, a random rule over all of it leaves it alone and it keeps counting); `tests/qt/functions_page_test.cpp`.
- Measure: `--bodies` (functions with a body, sizes, how much of the code they cover, time, guard sizes): median body 35-54 B, 58-85% of known code in a body (Goof/Pocky/FE4/FF6).
- Docs: `function-changes-plan`; GUIDE "Turning the game's functions off"; QA 34.
- Gotchas: bodies are walked on the clean ROM, so corruption doesn't move them. Kill-rule offs aren't guarded (chaos, not a choice). Data tables a function reads aren't in its body.

**Shared names (#59)** - name a function once and everyone sharing the library sees it: `names.<user>.json` per game, everyone's loaded, only yours written.
- Code: `corrupt/function_names.cpp` (`encode_names`/`decode_names`, `FunctionNames::label`: "gravity · jump (erik)"), Library `names_path/load_names/save_names`; session `setFunctionName`, `loadNames` (with the code map); the window's *Name* field and *Name* column (a kept switch takes the name as its note).
- Tests: `tests/corrupt/function_names_test.cpp`; `tests/qt/functions_page_test.cpp`.
- Docs: `function-changes-plan`; QA 34.

**Game dossier and map-game (#42, first try)** - `game-dossier` turns everyone's tracer files for a game (calls, jump tables, code map, names) into one Markdown file: the busiest functions with callers, callees, the jump tables they dispatch through or are reached through, the RAM, registers and ROM data their instructions name, and a listing; every jump table with its entries; a RAM index. The app's own, no model. On top, optional: the `map-game` skill has Claude read the dossier and write `names.claude.json` (shown in Functions as *name (claude)*, never instead of a person's) and `mapping.claude.md` (each name's level, evidence and how to check it by turning it off). Zelda, named blind: of 81 sure/likely names, 65 match the fan disassembly, 14 close, 2 wrong.
- Code: `corrupt/dossier.cpp` (`make_dossier`, `operand_access`, `register_name`), `tests/headless/game_dossier.cpp` (the command); `.claude/skills/map-game/SKILL.md`.
- Tests: `tests/corrupt/dossier_test.cpp`.
- Run: `build/tests/game-dossier <rom> <library>/<GAME [hash]> --out dossier.md`.
- Docs: `game-mapping-plan`; QA 52.
- Since #67 names are typed in the table: the Name cell is editable (double-click or Return; `NameDelegate` starts from your own name, `FunctionsPage::rename` is shared with the field), and what you did with a function has its own *In play* column. QA 43.
- Filters and a Guard column (#72): *Show* (All, Running now, Off, In play, Guarded, Named, Not named yet; `shows()` in `FunctionsPage.cpp`) with the search, and a *12 of 545* count while rows are hidden; the *Guard* column is a box for the recipe's protect (*+ calls* when deep, *auto* when guarded anyway, no box without a body), so *In play* no longer says protected. A tick on a paused game stays ticked: `Engine::queued_state` gives what the queued flips make an entry, and the session's `functions()` (`FunctionRow::pending`) and the ROM line's *N off* count use it. Tests: `functions_page_test.cpp`, `kill_switch_test.cpp`. Plan: `cockpit-workshop-plan` #72; QA 48.
- What the instructions mean (#71): `corrupt/instruction_help.cpp` (`explain_mnemonic` for all 92 mnemonics, `explain_instruction` adds the operand by addressing mode, `explain_change` per kind); Change It…'s Instruction and Can Become cells carry them as tooltips. Tests: `tests/corrupt/instruction_help_test.cpp`, `function_editor_test.cpp`. QA 47.

**Change a function (#60, with #35 redirection)** - change how a function works instead of turning it off: a number (`LDA/ADC/CMP… #`), a branch (opposite, always, never), a math pair (ADC/SBC, INC/DEC, INX/DEX, INY/DEY, ASL/LSR, ROL/ROR, CLC/SEC, AND/ORA), a call skipped or sent to another function of the same kind (near: same bank). Live, on hotkeys, kept in the recipe. Code rules can aim *inside busy functions*.
- Code: `corrupt/function_change.cpp` (`change_options` over a body on the clean ROM, `math_partner`, `number_bytes`/`branch_bytes`/`math_bytes`/`skip_bytes`/`redirect_bytes`, `make_change`, `change_on`); `Change`/`ChangeKind` in `patches.h`, `Recipe::changes` (`"changes"`: function, at, kind, value, was, hotkey, start_on, note); `Engine::Flip` is general (`at`, `on`/`off` bytes, Toggle/On/Off; a switch is a one-byte flip), `flip_bytes`, `add_change`/`remove_change`, `apply_changes` at run start after the switches (`RunControl`), changes on hotkeys; a change puts its function in play (guarded, its bytes your own, `own_bytes(recipe, window_off, window_changes)`). `Aim::in_busy_functions` (`"within": "busy_functions"`), `aim_rule(..., busy)`, `Engine::set_busy_code` (the 64 busiest bodies, once a run). App: `qt/src/FunctionEditor.cpp` (*Change It…* from the Functions window: lines, what each can become, Apply / Put Back / Keep in Recipe / Remove, hotkey, starts on), session `changeOptions/romBytes/redirectBytes/applyChange/keepChange/forgetChange`, rule editor *Only inside the busiest functions*.
- Tests: `tests/corrupt/function_change_test.cpp`; `guard_integration_test.cpp` suite "function changes" (test ROM `build_bodies`: a number adds 3, SBC counts down, a skipped call, a redirected call, a branch always/never, a kept change on a hotkey and a rollback); `tests/qt/function_editor_test.cpp`.
- Measure: `--change [seeds] [count]` (changes inside the 64 busiest functions vs the same kinds anywhere in code vs clean, unguarded; `CORRUPT_CHANGE_KIND=number|branch|math` for one kind): inside, the game keeps running (29 of 30 on Goof/Pocky/FE4) but stalls more often (17 of 30 still moving, against 24 anywhere); no kind is reliably gentle.
- Docs: `function-changes-plan`; GUIDE "Changing how a function works"; QA 35.
- Gotchas: changes, like switches, happen while corruption is on. An immediate the map saw at both widths isn't offered (its length isn't fixed). Put Back writes the whole instruction's clean bytes.

**Run a function twice (#97)** - the opposite of a kill switch: the whole function runs 2, 3 or 4 times at each call, with the registers its caller gave it each time. Goof Troop's walk is twice as fast, FE4's story scrolls at double speed.
- Code: `corrupt/function_repeat.cpp` (`plan_repeat`: a `JMP` over the first instructions to a stub in unused `$FF`/`$00` bytes of the same half bank, or a reason in words; `repeat_times`; `kMaxRepeats` 4). A change of `ChangeKind::Repeat` with `Change::stub_at`/`stub`: written before the entry, left there when it's put back (the CPU may be in it). `Engine::flip_of`, `stub_fits`; `own_bytes` guards the stub; `RomBlame::set_changes` puts a blamed change back as a whole. App: first line of *Change It…* (*the whole function*), or under the note why it can't; session `repeatChange`, `runsNow`, `changeInTheWay` (a change on the bytes the jump took is refused).
- Tests: `tests/corrupt/function_repeat_test.cpp`; `guard_integration_test.cpp` suite "run a function twice" (test ROM `build_repeat`); `function_editor_test.cpp` (#97 cases).
- Measure: `--repeat [count] [dir]` (twice against off against clean, one function at a time; `dir` gets a recipe per one that showed): of 77 on four games 72 still moved, against 64 switched off; 14 changed the picture visibly, against 28.
- Docs: `2026-12-30-spree-plan`; GUIDE "Changing how a function works"; QA 104.
- Gotchas: a kill switch on a repeated function does nothing (its first byte is the jump). Banks with no unused bytes can't take a stub: 32 of Goof Troop's 64 busiest.

**Which changes don't crash (#77)** - each line of Change It… says how risky a change there is, from where the changed value goes next, and why, in words, with the measured share; rules can aim at low-risk changes only; a crash blamed on your own change goes back to before the game first ran it.
- Code: `corrupt/change_risk.cpp` (`feed_of`: variable, scratch, hardware, index, loop count/bound, condition, pointer, argument, overwritten; branches: loop, forward, unseen path, wait loop, width path, stack path; skipped calls: result used/unused; `risk_of`, `measured_failures`, `low_risk_mask`). `Aim::low_risk` (`"risk": "low"`), `aim_rule(..., busy, low_risk)`, `Engine::set_low_risk_code` (every known body's low-risk bytes, once a run). `ByteBlame::own_first_use`, `RomBlame::set_changes` (the recipe's and the window's changes), `CrashGuard::handle` going back before it. App: `FunctionEditor` *Risk* column (sortable; `KeyedItem`, rows map to options through `Qt::UserRole`) and `risk_note`; session `changeFeeds`; rule editor *Only where a change is low risk* with its note.
- Tests: `tests/corrupt/change_risk_test.cpp`; `crash_guard_test.cpp` ("a crash blamed on your own change…"); `function_editor_test.cpp`, `rule_editor_test.cpp` (#77 cases).
- Measure: `--risk [count] [trial] [kind]` (single changes from the 64 busiest functions, 30 s each, unguarded, per feed; TSV with the function each is in), `--change` has a *low risk* arm; `--guard` takes `CORRUPT_PRESS=<hotkey>@<frame>` and `CORRUPT_OWN_OFF`.
- Docs: `function-changes-plan` (#77 sections); GUIDE "Changing how a function works"; QA 53.

**Try a change before it lands (#78)** - *Try 5 s Ahead* in Change It… plays the chosen change 5 s ahead, unseen, and once without it, and says under the risk whether the game kept running, froze, crashed, or didn't run that code.
- Code: `corrupt/try_change.cpp` (`froze_at`: the window's last second one picture while the run without the change moved 3+ times; `judge_try`; `try_change`: both runs as queued flips through `RunAhead::play`, pending flips put back; `kTryFrames` 300). `RunSpec::pictures` / `RunVerdict::pictures`; `CoreAccess::run_unseen_frame(bool draw)` (a drawn unseen frame; Qt's `S9xDeinitUpdate` shows nothing while `unseen()`). Session `tryChange` (queued), `tryPending` (last in `betweenFrames`, after `testAhead`), `lastTry` (`TriedChange` with a growing id); `FunctionSource::tryChange/lastTry`. App: `FunctionEditor` `try` button and `try_line` (shown only for the choice it answers; red froze/crashed, green running).
- Tests: `tests/corrupt/try_change_test.cpp`; `guard_integration_test.cpp` suite "try a change before it lands (#78)" (test ROM `build_freeze`: the backdrop colour counts frames unless a flag is set); `function_editor_test.cpp` (#78 case); the UI tour tries the first line (`try.txt`, `14a-function-editor-tried.png`).
- Measure: `--foresee [count] [trial] [kind]` (each single change recorded frame by frame beside a clean run; candidate checks scored at 3, 5, 10 s against the 30 s outcome), `--try [count] [trial] [kind]` (`try_change` itself at 5 s; `CORRUPT_TRY_VERBOSE=1`).
- Docs: `function-changes-plan` (#78 sections); GUIDE "Changing how a function works"; QA 54.
- Gotchas: needs corruption on (flips need the engine) and a running game (it runs between frames). Drawing the unseen frames costs time: about 0.75-1 s per try (both runs). The answer is for this moment; code that doesn't run in 5 s gets no answer.

**Timed switches (#61)** - a switch off for a while every so often, a change on for a while; a kill rule that puts its functions back; the kill rule keeps learning.
- Code: `Switch::every/for_frames`, `Change::every/for_frames` (`"every"`, `"for"`, in frames), timer flips at the start of `on_frame` from `(frame - 1) % every`; `Op::put_back` (`"put_back"`, frames) with `RuleRuntime::put_backs` (in the snapshot, so rollbacks keep them; not logged as writes); the kill list taken again every 300 frames while it has fewer than 64. App: the Functions window's *Timer* row, Change It…'s *Kept with a timer*, the rule editor's *Back on after*.
- Tests: `tests/corrupt/timed_switch_test.cpp`; `guard_integration_test.cpp` ("a switch on a timer").
- Docs: `function-changes-plan`; GUIDE; QA 36.

**Who sets it? (#112)** - watch a place in work RAM and see the lines of code that write it, with what ran just before; any of them opens in Change It.
- Code: `corrupt/write_watch.{h,cpp}`; `run_watched` in `core_access.cpp` (`RomTracer::watch_writes`); `run_start` in `function_body`; session `watchWrites`, `writes`, `functionAt`, `strays` (code in no known function). App: `qt/src/WritersWindow.{hpp,cpp}`, opened by *Who Sets It?* on the Find page; `FunctionEditor::pick`.
- Tests: `tests/corrupt/write_watch_test.cpp`; `guard_integration_test.cpp` ("who sets the counter"); `tests/qt/writers_window_test.cpp`; the tour's `17h3` and `17h4`.
- Measure: `corrupt-smoke ... --writers [places]` (`CORRUPT_WRITERS_LIST=1` lists them, `=7E0F12` tells that byte's story).
- Docs: `2026-12-31-spree-plan`; GUIDE "From a value to the code that sets it"; QA 119.
- Gotchas: one watch at a time, only while the code map records, and only while the window is open (it looks at every instruction).

**A write to memory, changed (#111)** - a line that stores (or counts in memory) left out, or storing a zero or another register.
- Code: `ChangeKind::Store`, `writes_memory`, `no_write_bytes`, `store_partners`, `store_bytes`, `ChangeOption::operand` (`corrupt/function_change.{h,cpp}`); `Feed::Write` in `change_risk`; tried by `line_tries`, so also by Surprise Me. App: *Instead* (`write`) in `FunctionEditor`.
- Tests: `tests/corrupt/{function_change,line_tries}_test.cpp`; `guard_integration_test.cpp` ("its write left out"); `function_editor_test.cpp`.
- Measure: `corrupt-smoke ... --lines` and `--risk <count> <frames> store`.
- Docs: `2026-12-31-spree-plan`; GUIDE "Changing how a function works"; QA 118.
- Gotchas: rules aimed at low-risk places leave stores alone (`low_risk_mask`): they change single bytes.

**Following a trigger (#110)** - a kill switch or a changed line that turns with a memory trigger (#90): on while it is true, or while it isn't.
- Code: `Gate` on `Switch` and `Change` (`corrupt/patches.h`; `"while"` / `"while_not"` in the recipe, not beside a timer), `follow` in `Engine::on_frame` with `FrameMemory::gated` (what was last sent, so rollbacks keep it). App: `qt/src/TriggerChoices.{hpp,cpp}` (`TriggerList`, shared with the rule editor), *Follows* on the Functions page and in Change It.
- Tests: `tests/corrupt/timed_switch_test.cpp`; `functions_page_test.cpp`, `function_editor_test.cpp`; the tour's `17q` and `17t`.
- Measure: `CORRUPT_CLIP_TRIGGERS=<triggers.json> corrupt-smoke ... --clip <dir>`; `CORRUPT_CLIP_BUTTONS=1` lists the work RAM bits that are the buttons.
- Docs: `2026-12-31-spree-plan`; GUIDE "Turning the game's functions off"; QA 116.
- Gotchas: it acts when the trigger turns, so a click in between stands until the next turn. It puts the code back, not what the code did.

### Script engines (#43)

The tracer finds the game's bytecode interpreters while you play: at every indirect jump, is
the index a ROM byte just read (times 1-4, plus a table base)? Plan
`2026-11-23-script-engines-plan.md`; QA 58.

- Core: `S9xRomReads`/`S9xRomReadCount` in `getset.h`/`cpuexec.cpp`, the last 16 ROM data
  reads, written inside `S9xMarkRom` only while the code map records.
- `corrupt/script_engines.{h,cpp}`: `ScriptLog` (candidate rules per site, places and their
  steps, merge, file `scripts.<user>.json` with the clean ROM's CRC), `find_script_engines`
  (rules: 90% of an indexed site, 60% read forwards, places per command, 5 commands through
  RAM), lengths per place, branchy commands, `usable_places`, `script_marks`/`script_at`
  for the viewer, `ScriptLogKeeper`.
- `RomTracer::note_scripts(log, clean)` in `core_access.cpp`; paused by `note_jumps(false)`.
- App: `CorruptionSession` (load, feed, save, `findScriptEngines`), the ROM page's line, the
  Memory page's *Scripts* overlay with hover, the dossier's *Script engines*.
- Tests: `tests/corrupt/script_engines_test.cpp` (a fake interpreter), the real-core
  `build_script` ROM with two interpreters in `guard_integration_test.cpp`; smoke
  `--scripts` (FF6 2 engines, FE4 5, Goof and Pocky 0).

### Script ops (#44)

Corrupt scripts in their own vocabulary. Plan `2026-11-23-script-engines-plan.md`; QA 58.

- `corrupt/script_swap.{h,cpp}`: `script_slots` (usable places in range, of one engine or all;
  for a swap those with another command of the same length, for a nudge those with
  arguments), `apply_script_swap`, `apply_script_nudge` (a delta in [min, max], never 0).
- Ops `script_swap` and `script_nudge` (`ops.h`, `is_script_op`; `Op::engine`, JSON
  `"engine": "0x009A8E"`); the engine asks `set_script_engines` when a run starts, like the
  jump tables (`script_aims` per rule). `fit_aimed_ranges` (`rule.h`) trims aimed ROM rules
  past a small ROM's end when a recipe loads, so starters for any game load anywhere.
- App: the rule editor's *Swap script commands* and *Nudge script arguments* with an
  *Engine* choice (`PanelStatus::script_choices`); starter `rom-script-swap.json`.
- Tests: `tests/corrupt/script_swap_test.cpp`, `tests/qt/rule_editor_test.cpp`; smoke
  `--script-swaps [seeds] [count]` (swap, nudge, any command, random byte and clean on the
  same upcoming places); `--clip` learns scripts too (the docs page's FF6 clip).

### The game's own words (#133)

The text found without being told how the game writes its letters, and an op that changes its
words. Plan `2026-12-31-spree-plan.md`, #133; GUIDE "Words"; QA 132.

- `corrupt/words.{h,cpp}`: `find_words` tries every byte as `a` and keeps the one from which
  the ROM reads as English (`GameLetters`: `a`, `A`, the space), then the words of whole texts,
  without control codes that look like letters; `about_words` for a window; `aim_words` (in the
  range, never bytes seen running); `apply_word_swap` (another word, `scramble`, `say`).
- Op `word_swap` (`is_word_op`, ROM only; `Op::scramble`, `Op::say`). The engine asks `set_words`
  once a run. A count past the number of words is all of them, so strength is a share.
- App: the session searches as the game loads, on its own thread (`game_words`); a rule that
  fires earlier waits for it. The rule editor's *Change words of the game's text*, the ROM page's
  line (`PanelStatus::words`); starters `rom-wrong-words.json`, `rom-frog-cheese.json`.
- Tests: `tests/corrupt/words_test.cpp`, `rule_editor_test.cpp`. Smoke: `--words [shown] [seconds]`
  (the letters, some words; with seconds, whether the game goes on with every one changed).

### State variables (#28) and state jump (#33)

The work RAM bytes that pick which routine a dispatcher runs (game mode, an enemy's
behaviour, a menu's screen), every value each has held, and an op that gives one another of
them. Plan and numbers `2026-12-23-game-data-plan.md`; GUIDE "States"; QA 78.

- The core (`getset.h`, `cpuexec.cpp`): `S9xWramRecent` (the last 32 work RAM reads and what
  they read, from `S9xMarkRom`) and `S9xWramWritten` (what the game wrote since the frame
  began). Only filled while the tracer records.
- `corrupt/state_vars.{h,cpp}`: `StateLog` (per jump: how often each place, value and index
  came together; logs add up), `find_site_variables`/`find_state_variables` (`index = stride x
  value + bias`; slots that share a rule are one variable; a place the game itself writes
  before the jump is a copy and is out), `state_marks`/`states_at` for the viewer,
  `StateLogKeeper` (`look()` finds one jump's a frame, 1 ms at most; a whole log takes several),
  `encode_state_log` (`states.<user>.json`, tens of KB: only places that follow a rule).
- `corrupt/state_jump.{h,cpp}`: `state_targets`, `pick_states` (a variable first, then a slot,
  so sixteen enemies don't drown the game mode; only slots in play), `apply_state_jump` (never
  the value it has, nor one picking the same routine; both bytes or neither).
- Op `state_jump` (`is_state_op`, work RAM only; `Op::engine`, JSON `"engine"`, is the jump's
  ROM offset). The engine asks `set_state_variables` when a run starts, and again while none
  are known.
- `RomTracer::note_states`, `learn_states(false)` (corruption must not teach it values),
  `state_in_play` (read before a jump in the last 120 frames), `forget_state_reads()` at every
  jump in time, so the same run aims the same.
- App: `CorruptionSession::watchTouched` (after the frame hook's writes: work RAM written
  through `RecordedMemory`, a changed ROM or a playback stops the learning until a reset, a
  loaded state or Back to Normal), the ROM page's line, the Memory page's *States* overlay and
  hover, the rule editor's *Jump to another state* with *Variable*
  (`PanelStatus::state_choices`), the dossier's *State variables*; starter `state-jump.json`.
- Tests: `tests/corrupt/state_vars_test.cpp`, `state_jump_test.cpp`; the real core
  (`build_dispatch`) in `guard_integration_test.cpp`; `rule_editor_test.cpp`. Smoke: `--states`,
  `--state-jumps [seeds] [moments]` (a held value against a random byte, plus one and nothing),
  `--state-rules [seeds] [moments]` (the op through the engine with the guard on).
- Not seen: states tested with compares (`CMP`/`BEQ`), `RTS` through a pushed address, states
  in save RAM.

### Work RAM by behaviour (#96)

A rule on work RAM can pick only bytes of some kinds, by what the game does with them: still,
flag, counter, smooth, jumpy. Plan and numbers `2026-12-23-new-effects-plan.md`; GUIDE "Picking
bytes by what the game does with them"; QA 81.
- `corrupt/ram_behaviour.{h,cpp}`: `RamBehaviour` compares work RAM as a frame starts (`look`)
  with how the frame hook left it (`wrote`), so it sees the game's changes and not a rule's; two
  windows of 300 frames, judged together; about 20 us a frame. `skip()` wherever RAM jumps (a
  state loaded, a rollback, an instant revert). Always on in the app, never saved.
- `Rule::behaviour` (`RamKindSet`; JSON `"behaviour"`), `Engine::set_ram_kinds`; the list is taken
  when the rule first fires and again in each 300 frames of the run, only ever forwards (a test
  ahead takes the one the game then uses). Sticky picks stay.
- App: `CorruptionSession::ramKinds`, the rule editor's *Aim (work RAM, by what the game does)*
  with counts for the rule's place.
- Tests: `tests/corrupt/ram_behaviour_test.cpp`, `tests/qt/rule_editor_test.cpp`. Smoke:
  `--ram-kinds [seeds] [moments]` (each kind against any byte, from the same moments and seeds).
- Measured (96 runs a kind, four games): not a safety option. Rollbacks: any byte 9, still 6,
  counter 3, smooth 73, jumpy 75, flag 91; the picture differs in 44% of frames for any byte, 78
  to 89% for the kinds in use.
- Not repeatable from the seed alone: which bytes are of a kind depends on the seconds played
  before. A kept moment is (it keeps the writes).

### The picture chip as a memory (#88)

An eighth memory, **picture**: 51 one-byte settings of what the game tells the picture chip
(0 = as the game set it), written by rules like any memory and held until written again.
Whole picture shifted, slabs, lean, wave, mirror, upside down, stretch, wrong mode, layers
shown, colour maths, mosaic, layers reading other maps and tiles, sprite sizes, mode 7.
Used only while a frame is drawn, so the game never differs (the last four are #137's: they change
what is sent to video memory, which the game doesn't read either). Plan
`2026-12-15-picture-chip-plan.md`; GUIDE "Bending the picture"; QA 69.

- `corrupt/memory.h`: `Target::PICTURE`, `can_crash(Target)` (false for it:
  `crash_learner.cpp` and `CrashGuard::suspects_between` skip it).
- `corrupt/picture_chip.{h,cpp}` (no core): the offsets (`namespace picture`, fixed; new ones
  at the end), `picture_settings()` (name, what a value does, values worth trying),
  `picture_regions()` (each setting and the groups, as places a recipe names;
  `parse_recipe` falls back to them), and the arithmetic: `row_slide`, `picture_roll`,
  `mirrored` (the drawn lines), `layer_slide`, `line_rise`, `sprite_place`, `warp7`,
  `picture_mode`, `layer_source`, `tiles_base`, `map_base`, …
  `fixed_map(PICTURE)` names each byte for *What's where*.
- `corrupt/core_picture.{h,cpp}` (the third glue file): the bytes, and `draw_hook`: before
  a run of lines is drawn `apply()` changes the core's per-line scroll, mode 7 matrix and
  PPU fields; after, `put_back()` restores them and `move_drawn_lines()` rolls and mirrors
  the lines in `GFX.Screen` (the roll down after the frame's last line).
- Core: `S9xCorruptDrawHook` (`gfx.cpp`, null elsewhere), called twice in `S9xUpdateScreen`;
  `SetupOBJ()` runs before the first call so `$213E` comes from the game's own sprites.
- State: the trailer (#86) carries the bytes since `SXT2` (`freeze_state`/`thaw_state`;
  an `SXT1` state clears the lens). Cleared at a run's start (`run_control.cpp`), Back to
  Normal, game load and close (`CorruptionSession`).
- Also fixed: `CoreMemory::write(OAM)` now updates the core's decoded sprites
  (`decode_sprite_byte`); before, `oam` rules didn't show.
- App: `RuleEditor` (`targetLabel`/`targetTip`; the settings under *Area* only while Memory
  is that chip, `kChipRole`; `place_note`; picking one sets Random's range),
  `MemoryViewer` (picture opens as Hex; one-byte places listed with one address). Starters
  `picture-*.json` (six).
- Tests: `tests/corrupt/picture_chip_test.cpp`; `crash_learner_test`, `crash_guard_test`,
  `run_control_test`; real core `guard_integration_test.cpp` suite *picture chip (#88)*
  with `build_picture` (every setting changes the picture and never the game; a roll loses
  no pixel; 300 random frames; the state trailer; a guarded recipe); `rule_editor_test`,
  `memory_viewer_test`; the tour's `06d`–`06g`.
- Smoke: `--picture [seeds] [dir]`: all settings re-rolled every frame against a clean run
  (0 state differences in 1,800 frames on each of Goof Troop, Pocky & Rocky, FE4, FF6,
  Lufia II); with a folder, a PNG per effect (the `m7-*` ones need a mode 7 scene: `CORRUPT_PICTURE_SCAN=20` prints the mode every 20 frames of the lead-in, `CORRUPT_PICTURE_MENUS=1` keeps the menu buttons going; Zelda's overworld map is at `CORRUPT_CLIP_LEAD=7300` with menus).
- Gotchas: the picture isn't the game, so anything that judges by the picture (*Try 5 s
  Ahead*, the explorer) can be fooled by a lens that keeps moving. A new setting goes at
  the end and bumps nothing else; `nominal_size(PICTURE)` in `memory.cpp` repeats the count.

### Which sound plays for which (#136)
- The Sound page lists the numbers the game asks its sound chip for, and lets any play for another: chosen one by one, or *Mix Up*. Kept in the recipe (`sounds`: port, asked, plays). `corrupt/sound_orders.*` (learning, swapping, the mix), one tiny hook in `ppu.cpp` (`S9xSoundPortHook`: what goes to and comes from `$2140-$2143`), `sound_orders()` in `core_sound.*`; the swaps ride in the save state's trailer, so kept moments, rollbacks and unseen runs have them. App: `CorruptionSession::setSoundSwaps`/`mixSounds`/`soundsAsKept`, `SoundPage::orders`. Tests: `tests/corrupt/sound_orders_test.cpp`, `tests/headless/guard_integration_test.cpp`, `tests/qt/sound_page_test.cpp`; tour `06m`. Smoke: `--sounds` (what a game writes to each port), `--sound-swaps [seeds]`. Plan `2026-12-31-spree-plan.md`; QA 135.

### The sound chip as a memory, and the Sound page (#93, UX-24)

A ninth memory, **sound**: 41 one-byte settings of what you hear (0 = as the game set it). Pitch,
out of tune, wobble, muffled, coarse, robot, stutter, backwards; each voice's pitch and
instrument, silent, as noise, bent by the one before; notes; echo. Played by a second sound chip
beside the game's own, so the game never differs. The Workshop's **Sound** page is a mixing desk
for them. Plan `2026-12-22-sound-chip-plan.md`; GUIDE "Bending the sound"; QA 76.

- `corrupt/chips.{h,cpp}`: what both chips share: `ChipSetting` (name, about, values worth trying,
  `both_ways`, `most`), `chip_settings/headings/regions(Target)`, `find_chip_region` (recipes),
  `chip_value_text` (a value in words), `clear_chips` (run start, Back to Normal, load, close).
  `is_chip(Target)` in `memory.h`.
- `corrupt/sound_chip.{h,cpp}` (no core): offsets (`namespace sound`, fixed), the table,
  `instruments()` (the real entries of the game's sample directory), `sound_registers()` (the
  game's 128 registers with the settings on them; feedback kept below growing), `FinishedSound`
  (sides, stutter, backwards, robot, coarse, muffled, thin, quieter, sample by sample).
- `corrupt/core_sound.{h,cpp}` (the fourth glue file): `SNES::SecondChip`, an exact copy of the core's
  `SPC_DSP` run on the same clock; `sound_hook`; an 8 ms fade in and out; it starts over from the
  game's chip when their counters disagree (a loaded state), and waits out unseen frames (#52).
  `sound_now()`, `instruments_loaded()` for the page.
- Core: `S9xCorruptSoundHook` (`apu.cpp`, null elsewhere), called in `sdsp.hpp` before the chip runs
  and in `SPC_DSP.cpp` as a sample leaves it; `friend struct SecondChip` in `SPC_DSP.h`.
- State: the trailer is `SXT3` (picture, then sound); `SXT1` and `SXT2` states still load.
  `chips_in_state()`: how many bytes at the end aren't the game.
- `random` takes -128..255 (a both-ways setting's other way). `describe_op` says a setting's values
  in words. Settings kept in the recipe are patches; 0 is no patch (`paint_store.h`); they are
  `KeptItem::Kind::Chip`, not painted bytes.
- App: `qt/src/SoundPage.*` (`CorruptionControl::sound/setSound/soundBack/soundUndo`; meters from
  `CorruptionSession::betweenFrames` while the page looks; a rollback puts back what was set since
  the checkpoint, `sound_sets`). `RuleEditor`: *Setting* with headings for both chips, no address
  rows, values in words; `PageStack` (a page is as tall as itself, no gap). Starters `sound-*.json`.
- Tests: `tests/corrupt/sound_chip_test.cpp`; real core suite *sound chip (#93)* with `build_sound`
  (a ROM that plays and reads the chip back); `tests/qt/sound_page_test.cpp`; the tour's `06h`-`06l`.
- Smoke: `--sound [seeds] [dir]`: a neutral second chip against the game's own samples, all settings
  re-rolled every frame against a clean run, the cost, and a WAV a setting.

## Phase 7: safety (#50-#52, #57; #55 and #56 tried and removed)

Plan for all: `safety-plan` (one section per item, each with "How it went").

**ROM live heat (#50)** - a fading overlay of ROM bytes the game ran or read, per frame.
- Code: `corrupt/rom_heat.cpp` (RomHeat, 180-frame fade), viewer "Live" overlay; scans `Touched` bits after `rom_blame.collect`; paused unless the viewer shows ROM.
- Tests: `tests/corrupt/rom_heat_test.cpp`; `guard_integration_test.cpp` ("live heat").
- Docs: `safety-plan` #50; QA 27.

**Instant revert + derail watch (#51)** - when the CPU lands in non-code right after a changed byte ran, put the byte back at once and replay the frame.
- Code: `corrupt/derail.cpp` (DerailWatch: landing table, 64-instruction window, ring of 8 culprits), `corrupt/instant_revert.cpp` (frame-start checkpoint via `CoreAccess::save_state_into`), `codeflag::Changed 0x40`, `RomBlame::fix`, `RomTracer::watch_derails/take_derail`, `CrashMapKeeper::rom_crashed`, journal event `instant_revert`, recipe `instant_revert` (default on), `CorruptionSession::stateLoaded` (from `EmuApplication::loadState`); starter `rom-code-drip`.
- Tests: `tests/corrupt/{derail,instant_revert}_test.cpp`.
- Measure: `--derail-fp [learn]` (false alarms on a clean game; target 0), `--instant [seeds]` (guard alone vs with instant revert; `CORRUPT_INSTANT_VERBOSE=1`).
- Docs: `safety-plan` #51; QA 28.
- Gotchas: the watch costs 5-10% on top of tracing, so it is on only while a ROM run is active. DMA-only landings were dropped (FE4 runs code it DMAs). Use a reused state buffer: a fresh 800 KB vector costs 3.7 ms.

**Test before applying (#52)** - plays a live ROM change a second ahead, unseen, and keeps it only if it survives. The change is held back meanwhile and the game plays on (3 test frames per real frame).
- Code: `corrupt/change_tester.h` (`ChangeTester`, the interface; `RunJudge` and `ChangeTrial`, the verdict rules both ways share; `ahead_config`, who is tested), `corrupt/spread_test.cpp` (`SpreadTester`, what the app uses), `corrupt/test_ahead.cpp` (`InFrameTester`, the whole test inside one frame: not used by the app, injectable through `CorruptionSession`'s constructor; `RunAhead` is also #78's). Held changes: `Engine` (`CodeWrites::Hold`, `HeldFiring`, `land_held`, `repick_stale`, `fork`/`swap_timeline`), `RomKeeper`'s side timeline (`open_side`, `swap_side`). Unseen frames: `CoreAccess::begin_unseen/run_unseen_frame/end_unseen`, `S9xSetSoundUnheard` in `apu/apu.cpp`. Session: `testAhead`, `running_ahead`, `ahead->accept/cancel/stop`.
- Choices: Safety switch "Test ROM changes before they reach the game" (`setTestFirstEnabled`) beats a rule's *Test before it lands* (`Rule::test_first`, rule editor) beats the recipe's `test_first` (seconds, default `kTestFirstSeconds` = 1, 3 until 2026-12-21, 0 off; *Look ahead* on the Safety page, `setTestFirstSeconds`; in the recipe because it decides the frame a change lands on). A change lands after a third of the look-ahead.
- Tests: `tests/corrupt/change_tester_test.cpp` (both ways), `spread_test_test.cpp`, `test_ahead_test.cpp`; `guard_integration_test.cpp` (picture, memory and sound the same with and without a test; a kept moment across a late landing); `rule_editor_test.cpp`, `workshop_test.cpp` (the note).
- Measure: `--ahead-spread [seeds]` (as the app), `--ahead [seeds]` (in-frame): crashes, the longest frame, the wait before landing; `--swap-cost`. `CORRUPT_INSTANT_VERBOSE=1` lists every changed byte, test and crash.
- Docs: `spread-test-plan` (how it works now, numbers), `safety-plan` #52 (why it exists); QA 29.
- Gotchas: the pace is a constant on purpose: a time budget would land the same change on different frames on different machines, and the same seed must play the same. A pass vouches for the moment the test began, not the one the change lands in. Neither way lowers rollbacks much: 75-97% of written bytes aren't used within 3 s. Anything that loads and restores a state between frames must call `ahead->accept`; anything that goes elsewhere, `ahead->cancel`.

**Test at first use (#55) and proven blame (#56): removed.** Both were built, measured and taken out on 2026-11-01; see *Tried and removed* below before building anything like them.

**Eyes open after a landing (#57)** - after the derail watch notes a landing, the tracer still marks the changed bytes the game runs (Touched only), so the crash blame sees them.
- Code: `corrupt/core_access.cpp` (`traced()`'s derailed branch, `see_changed`, `see_changed_slow`), `RomTracer::set_blind_after_landing` (measuring only) and `seen_after_landing()`.
- Tests: `guard_integration_test.cpp` ("after a landing, changed bytes run later in the frame still count as used", "blind after a landing"); `test_rom.cpp` `build_landing`.
- Measure: `--eyes [seeds]` (the guard, #51 and #52 in both arms, the first blind as before).
- Docs: `safety-plan` #57.
- Gotchas: the map still learns nothing after a landing (no Opcode/Operand/width, no jumps), and the core's data/DMA marks stay off, so a changed byte *read as data* after a landing is still unseen. The slow opcode table's half isn't reached by a test ROM (the core runs it only for an instruction crossing a bank's end).

**Torture test of the core (#115)** - random hits on everything a corrupted game can reach, to find what breaks the emulator itself and not only the game.
- Code: `run_torture` in `tests/headless/corrupt_smoke.cpp`; `./build-mac.sh torture <rom> [seeds] [first]` builds `build/tests-torture` with address and bounds checks. A crash names its seed: run that one alone with `1 <seed>`.
- Found: mode 7 with mosaic in double width drew past the picture buffer, and a mosaic set just below the top began above the screen (`tileimpl.h` `DrawTileMosaic`; test in `guard_integration_test.cpp`, "mode 7 with mosaic in double width").
- Docs: `2026-12-31-spree-plan`.
- Gotchas: run it after any change to the core's drawing or DMA. It doesn't see writes that go wrong inside the core's own memory.

**Core VBlank freeze fix** - corrupted `INC $2133,X` flipped overscan so V never equalled the VBlank line and `S9xMainLoop` never returned.
- Code: `cpuexec.cpp` static `VBlankStarted` (VBlank at 225/240, or at the latest 240, once a frame).
- Tests: `guard_integration_test.cpp` ("a game flipping overscan around VBlank can't freeze the emulator"), `tests/headless/test_rom.cpp` (`build_overscan_flip`, watchdog).
- Docs: `safety-plan` #52 "How it went".
- Gotchas: lldb and `sample` cannot attach here; use a watchdog thread printing `Registers.PBPC` and `CPU.V_Counter`.

**SIGTERM quit handler** - upstream `quit_handler` can deadlock on SIGTERM if it lands on the emulation thread.
- Code: `qt/src/QuitSignals.cpp` (self-pipe), wired in `qt/src/main.cpp`.
- Tests: `tests/qt/quit_signals_test.cpp`.
- Gotchas: use `timeout -s KILL` for launch checks.

## Phase 11: golden moments (#47, #79) and the explorer (#45, #46)

**On a note (#99)** - a rule fires as the game's sound chip starts a note: every so many, of one voice or instrument or any. *On a note* under When.
- Code: core hook `S9xCorruptNoteHook` (`apu/apu.cpp`; called at key-on in `SPC_DSP.cpp`, listens only); `take_notes()` in `corrupt/core_sound.cpp`; `TriggerType::Note` and `NoteFilter` in `corrupt/trigger.h`; `Engine::on_frame` counts them per rule (`RuleRuntime::notes`, so going back counts the same again); the rule editor's When page. JSON: `"when": { "every_notes": 4, "voice": 3, "instrument": 12 }`. Starter *Picture: dance*.
- Tests: `trigger_test.cpp`, `engine_test.cpp`, `recipe_json_test.cpp`, `rule_editor_test.cpp`; real core with `testrom::build_notes()` in `guard_integration_test.cpp`.
- Measure: `corrupt-smoke --notes`: how many notes a second, which voices and instruments, and that a second run fires in the same frames (it did on four games). `CORRUPT_CLIP_SOUND=1` with `--clip` writes the sound too.
- Docs: `2026-12-30-spree-plan`; GUIDE "On the beat"; QA 106.
- Gotchas: a note is heard by the rule at the next frame's start, up to 17 ms later. No save state holds the notes waiting for that frame: a run ahead takes them along (`notes_go_unseen`, `CoreAccess::notes_waiting`), a rollback may miss or repeat one frame's. A game that restarts a held note all the time counts each.

**Characters (#104)** - who is on the screen, with a picture of each and the places in work RAM that hold their position; one press makes one of them copy you, hold still or tremble. Workshop page *Characters*.
- Code: `corrupt/cast_probe.cpp` (`CastProbe`: every byte the game reads (`SnesCoreAccess::reads_ahead`) nudged by 5 pixels from one instant, unseen, sixteen at a time and halved; a place counts when some sprites are exactly that much further 4 frames later and the rest stayed; then the other way by 3 (`sure`); words too, in sixteenths; `cut_out` for the pictures). `corrupt/cast_rules.cpp` (`cast_rules`: ordinary rules, `follow` (#102), freeze, add). Session: `castLook`, `castStep` (9 ms of each frame; while paused from the page's own asking), `castDo`. `RomTracer::rest` while playing unseen. Page: `qt/src/CastPage.*`.
- Tests: `cast_probe_test.cpp` ("cast probe", "cast rules"), `cast_page_test.cpp`, `guard_integration_test.cpp` ("a resting tracer"); the tour's `17n` and `17o` (`SNES9X_UI_TOUR_STATE=<saved state>` for a scene with somebody in it).
- **Taken in hand (#129)**: `corrupt/cast_hold.*` (`take_hold`, `moved_bytes`, `spot_of`: where one stands now, `Flight`), `qt/src/CastStage.*` (the live picture; `CastPage` polls `castScene` 30 times a second while it's shown), session `castGrab/castDrag/castDrop`, `handStep` right before each frame. Tests: `cast_hold_test.cpp`, `cast_page_test.cpp`; the tour's `17o2`.
- **What else could it be (#130)**: `corrupt/selves.*` (`fields_of`: the bytes read around a position that are nobody else's; `SelvesPicker`: what the others have, a step, then chance), session `castSelves`, `selvesStep` (9 ms of each frame, `EffectProbe` + `WhatIfs`), `castBecome` (once, or an ordinary freeze rule), `castWasBefore`; `qt/src/FindsWindow.*`. Tests: `selves_test.cpp`, `finds_window_test.cpp`; the tour's `17o3`, `17o4`. Measure: `--cast` with `CORRUPT_SELVES=<dir>` (pictures), `CORRUPT_SELVES_LAST=1` (does the game go on), `CORRUPT_SELVES_FILM=<moment>:<one>`.
- **What could it do (#131)**: `happens_at`, `WhatIfs::spots` in `corrupt/what_if.*`; session `whatIfAbout`, `happensToIt`; `FunctionsPage::openWhatIf`, the same `WhatIfWindow`. Tests: `what_if_test.cpp`, `what_if_window_test.cpp`; the tour's `17o5`. Measure: `--cast` with `CORRUPT_DOES=<dir>` (`CORRUPT_DOES_FILM=<moment>:<one>`). Trying first the functions that touch its bytes was measured and gave nothing.
- Measure: `--cast` also holds each one found a little way off and says how many of its sprites are exactly there (`CORRUPT_HOLD_VERBOSE=1`; `CORRUPT_HOLD_FILM=<dir>`, `CORRUPT_HOLD_WHO=<moment>:<one>`: pictures of it carried around). `corrupt-smoke <rom> <recipe> <frames> <warmup> --cast [moments]` (`CORRUPT_STEER_PNG`, `CORRUPT_STATE_OUT` folders).
- Docs: `2026-12-30-spree-plan`; GUIDE "Characters"; QA 110.
- Gotchas: a scrolling camera follows the player, so nudging the player moves everything and it may not be listed. Nobody is found where characters aren't sprites. Slots are reused by the game.

**Where am I? (#103)** - one press finds where the game keeps the player's position. *Moves Left and Right* and *Moves Up and Down* on the Find page, and *Follow It…* to make a rule of it.
- Code: `corrupt/steer_probe.cpp` (`SteerProbe::press`: each way of the d-pad held 24 frames, unseen, from one instant, against nothing pressed; what goes on and on one way with one button and back with the other; then each place nudged, and how many others follow). `ValueSearch::only` takes the answer. Session: `findSteered` posts to the emulation thread (`on_emulation`, also while paused), `steer`, `aside` (shared with the still-screen check).
- Tests: `steer_probe_test.cpp`, `value_search_test.cpp` ("only"), `find_page_test.cpp`; the tour's `17h2`.
- Measure: `corrupt-smoke <rom> <recipe> <frames> <warmup> --steer [moments]` (`CORRUPT_STEER_PNG=<dir>` for the scenes). About 45 ms.
- Docs: `2026-12-30-spree-plan`; GUIDE "Where you are"; QA 109.
- Gotchas: against a wall only one way counts, which is weaker. Finer than a pixel is found as two bytes. Cursor games that move in steps with a delay may show nothing.

**Follow a value (#102)** - a rule's place follows a number the game keeps: the picture leans as you run, a character mirrors your steps. *Follow a value of the game* under What.
- Code: `OpType::Follow` and `FollowHow` in `corrupt/ops.h`, `apply_op` in `ops.cpp` (its state, `OpState::followed`, goes back with the rule); `scaled_op` in `rule.cpp` (Strength brings the far end nearer, or the steps shorter); the rule editor's page (`follow_*`). JSON: `"op": { "type": "follow", "from": { "target": "wram", "range": ["0x111", "0x111"] }, "width": 1, "how": "scaled", "min": -40, "max": 40 }`.
- Tests: `ops_test.cpp` ("follow"), `rule_text_test.cpp`, `rule_editor_test.cpp` (round trips and the page).
- Docs: `2026-12-30-spree-plan`; README `follow`; GUIDE "Follow a value"; QA 108.
- Gotchas: *Scaled* writes nothing until the value has moved, unless its ends are given. The learned range is forgotten slowly, only while the value moves. *Moves* adds to what is there, so where the game writes the place itself each frame it only nudges it. Tying random bytes together was measured and is no better than random values, so there is no roulette of it.

**Save as GIF (#100)** - a kept moment as an animated GIF, alone or beside itself without its changes. *Save as GIF* on the Moments page.
- Code: `corrupt/gif.cpp` (`GifWriter`: a palette per frame, only what changed, exact up to 255 new colours a frame, else median cut; time rounding carried on; `side_by_side`), no library needed. `snes9x-explore <rom> <moment> --gif FILE` / `--gif-beside FILE`: every other frame, twice the size; over 9.5 MB at its own size, then half the pictures. App: `qt/src/GifRunner.cpp` (its process), `MomentsPage`.
- Tests: `tests/corrupt/gif_test.cpp` (reads the file back and compares every pixel), `workshop_test.cpp` ("Save as GIF").
- Measure: 44 moments of 10 s: median 0.3 MB (0.5 beside), largest 9.4; at most 2 s each.
- Docs: `2026-12-30-spree-plan`; GUIDE "Send it to someone"; QA 107.
- Gotchas: what flickers every frame shows as steady or not at all (every other frame). *Without the changes* starts from the same saved state, so what was corrupted in RAM before the moment stays.

**The GIF is the moment (#120)** - *Save as GIF* puts the kept moment inside the file, and the Moments page opens such a GIF: a button, or dropped on it.
- Code: `GifWriter::attach`, `gif_attachment` (an application extension, `S9XMOMENT10`, before the end: viewers skip it). Session `importMoment` (a GIF or a `.s9xmoment`; another game's is refused, one you have is found again); `MomentsPage::open`.
- Tests: `gif_test.cpp` ("something can travel inside"), `workshop_test.cpp` ("a GIF a friend sent"); the tour deletes its moment and gets the same bytes back from the GIF (`17b2`, `flows.txt`).
- Docs: `2026-12-31-spree-plan`; GUIDE "Send it to someone"; QA 124.
- Gotchas: a moment is about 120 KB. Apps that re-encode pictures drop it. It holds a save state and the name of who kept it, never the ROM.

**The one that got away (#125)** - what Back to Normal, a new run, a loaded state, a rewind, a reset or a playback cuts off is set aside, if corruption wrote something in it and it's 2 s or longer. The panel's *Keep What You Left* (three minutes of play) keeps it; *Keep This Moment* within 2 s of the jump does too. Checked against the game as it was, when it was still there to copy.
- Code: `corrupt/moment.*` (`MomentRecorder::set_aside`, `LeftMoment`, `CheckHooks::as_it_was`), `CorruptionSession::leaving/keepLeft/keepThis`, `Cockpit` (`keep_left`)
- Tests: `tests/corrupt/moment_test.cpp`, `tests/qt/cockpit_test.cpp`; the tour's part 2 leaves one behind and keeps it
- Plan: `2026-12-31-spree-plan.md`. QA 129

**Kept things do it again (#124)** - *Keep as Recipe* on a kept moment, on an Explorer's candidate and on What Did That?'s answer makes a recipe that changes the same bytes of the ROM at the same times. A rule on the ROM rolls dice over what is known (code, busy functions, jump tables), and more is known each minute.
- Code: `corrupt/exact_recipe.*` (from the moment's writes: whole lines of code as `ChangeKind::Bytes`, else data; the ROM's rules off; more than 64 bytes there from the start become a painting), `Change::after` (recipe key `after`, frames; not with a timer or a trigger) in `Engine::on_frame`; session `keepMomentAsRecipe`, `keepFromMoment`; button `keep_moment_recipe` on the Moments page.
- Tests: `tests/corrupt/exact_recipe_test.cpp`; `workshop_test.cpp`; the tour logs *kept as a recipe*.
- Measure: `snes9x-explore <rom> <moment> --again <exploration's folder> [--out DIR]`, with `SNES9X_EXPLORE_PLAYED_ON=6` after six more plays: 250 of 252 finds do it again, 137 by their dice.
- Gotchas: only the ROM. Rules on other memories stay as they are: they don't look at what is known, and in a run from the same start they fell the same in 32 of 32. A byte changed more than once goes in as it ended, at that time. A moment kept in the middle of a run starts those rules' dice anew.
- Docs: `2026-12-31-spree-plan.md`; GUIDE "Kept moments"; QA 128.

**Pictures of kept moments (#122)** - six pictures across the picked moment on the Moments page, and in the list how each one ended (the last picture that isn't one colour).
- Code: `snes9x-explore <rom> <moment> --strip FILE` (about 1 s for a 10 s moment); `qt/src/MomentPictures.*` (one at a time, niced, the picked moment first, only while the page shows); kept in `corruption-moment-pictures` beside the app's config, not in the library, and thrown away when unused for 60 days.
- Tests: `workshop_test.cpp` (what is made and in which order, nothing twice, one that can't be made); the tour's `17c2`.
- Docs: `2026-12-31-spree-plan.md`; GUIDE "Kept moments"; QA 126.

**Everything drawn as something else (#137)** - *Draw Them as Others…* on the Characters page: pictures of the game with its own pictures read from further on in the ROM or work RAM; one goes into the recipe.
- Code: four settings at the end of the picture chip's (`SpriteNear`, `SpriteFar`, `LayerNear`, `LayerFar`), used by `picture_hook` in `core_picture.cpp` through one hook in `dma.cpp` (`S9xPictureHook`: where a transfer to video memory reads from; null while all four are 0). `corrupt/looks.*` (`LookPicker`), `FunctionToTry::settings` in `EffectProbe`, session `findLooks`, `looksStep`, `lookLike`, `lookBack`, window `qt/src/FindsWindow.*`. Which tile goes where (the maps) is never touched. Starter `picture-somebody-else.json`.
- Tests: `tests/corrupt/looks_test.cpp`, `tests/headless/guard_integration_test.cpp`, `tests/qt/cast_page_test.cpp`; tour `17o4b`. Measure: `--pictures` (what a game sends, by size), `--looks [tries]`. Plan `2026-12-31-spree-plan.md`; QA 136.

**A processor that gets things wrong (#138)** - the game's bytes stay as they are, but in some places the CPU's sums, comparisons, counting or products are off, always in the same ones. *Worn CPU, Many at Once…* on the Functions page shows pictures to pick from.
- Code: `Target::CPU`, a third set of chip settings (`corrupt/cpu_chip.*`: 41 with the single places of #140, `cpu_slip` says how far off an instruction is from its address and *Wrong places*); `S9xSlipHook` in `cpumacro.h` and at the calculator in `ppu.cpp`, null while nothing is wrong; `cpu_wrongs` in `core_memory.*`; the save state's trailer has them (`SXCQ`) while any isn't 0. `can_crash` is true for this one. The crash guard asks `set_else_wrong` whether something no rule stands for was wrong; after a rollback `cpu_after_crash` says what the settings become (other places, or the last single one out). Picking: `WearPicker` in `corrupt/looks.*`, `Lens::Worn` in the session (shared with #137), `wrecked()` in `what_if.*` leaves out static, `wornWindow` in `FindsWindow.cpp`. Starter `cpu-worn-processor.json`.
- Tests: `cpu_chip_test.cpp`, `looks_test.cpp`, `what_if_test.cpp`, `guard_integration_test.cpp`, `cast_page_test.cpp`; tour `17o4c`. Measure: `--worn [arrangements] [kind]`. Plan `2026-12-31-spree-plan.md`; QA 137.

**One sum at a time (#140)** - every single place that adds, compares or counts in the next four seconds, alone wrong by one or by eight: pictures to pick from, up to eight on top of each other. Mostly one thing goes wrong, and hardly any stops the game. *How far off* turns the last one picked while the game plays (#141).
- Code: `cpu::OnePlaces` in `corrupt/cpu_chip.*` (8 places of four settings: how far off, and the address after the instruction), `note_cpu_places` in `core_memory.*`, `PlacePicker` and `beside` in `corrupt/looks.*`, `Lens::OneSum`, `placeWords` and `turnSum` in the session, `oneSumWindow` in `FindsWindow.cpp`, the *Worn CPU* menu on `FunctionsPage`.
- Tests: `cpu_chip_test.cpp`, `looks_test.cpp`, `guard_integration_test.cpp`, `cast_page_test.cpp`; tour `17o4d`. Measure: `--one-sum`. Plan `2026-12-31-spree-plan.md`; QA 138.

**A kept moment mixed in (#132)** - pictures of the running game with pieces of a kept moment's work RAM in it; pick one and it happens. *Mix Into Now…* on the Moments page.
- Code: `corrupt/moment_mix.*` (`MixPicker`), session `mixMoment`, `mixStep`, `mixIn`, `mixOut`; the window is `qt/src/FindsWindow.*`, shared with *What else could it be* (#130).
- Tests: `moment_mix_test.cpp`, `finds_window_test.cpp`; the tour's `17o6`, `17o7`.
- Measure: `corrupt-smoke <rom> <recipe> <frames> <warmup> --from-then [frames between] [moments] [pieces]` (`CORRUPT_THEN_LAST=1` plays them on, `CORRUPT_STEER_PNG=<dir>` pictures, `CORRUPT_THEN_FILM=<moment>`).
- Docs: `2026-12-31-spree-plan`; GUIDE "Mix a moment into another"; QA 131.
- Gotchas: it's the memory at the *start* of the kept moment. Written once, so the game may write over it at once.

**What did that? (#98)** - names which of a kept moment's changes made its end look as it does, by playing it with fewer and fewer of them. *What Did That?* on the Moments page, with *Play Just That* and *Keep as Recipe*.
- Code: `corrupt/cause.cpp` (`cause_units`: neighbouring bytes first written together; `only_units`; `reduce`: delta debugging over a yes/no question; `find_cause`: the last 2 s' pictures against the moment's, *the same* within a quarter of the effect, ROM bytes the game never used dropped first and that checked; `cause_lines`, `cause_recipe`, `encode_cause`). `snes9x-explore <rom> <moment> --why DIR` writes `why.json`, `what-did-it.s9xmoment` and `what-did-it.json`. App: `qt/src/CauseRunner.cpp` (its process; answers live until the app closes), `MomentsPage::showCause`, session `keepCause`/`keepFromMoment`.
- Tests: `tests/corrupt/cause_test.cpp`; `workshop_test.cpp` ("What Did That?"); the UI tour asks about its own moment (`17c2-workshop-moments-cause.png`).
- Measure: `corrupt-smoke --why [seeds]` (`CORRUPT_WHY_DIR` keeps the moments), `--film <moment> <dir>` (its frames): of 24 moments with live code or data changes on four games 23 came down to three changes or fewer, most in 1 to 8 s. VRAM noise doesn't reduce (hundreds of small ones), and random WRAM bytes mostly change nothing to see.
- Docs: `2026-12-30-spree-plan`; GUIDE "What did that?"; QA 105.
- Gotchas: it judges the picture at the end only. Not crash blame (#56 stays removed): the guard doesn't use it.

**Keep a golden moment (#47)** - *Keep This Moment* (F8, and a button in the cockpit) keeps the last 10-20 s: a keyframe (a saved state and the ROM's changed bytes) and every frame since (the pads, the corruption writes before it and in its hook), so it plays back exactly, here or on a friend's machine. Outcomes, not causes: the engine, the guard and Paint don't have to replay. It's checked as it's kept. The Workshop's **Moments** page lists everyone's, and **Play** plays one with corruption off; any button takes over.
- Code: `corrupt/moment.cpp` (`MomentRecorder`: keyframes every 600 frames, 3 kept, `take()` from the newest 600+ back; a load it wasn't told about cuts, `hold`/`accept` around runs ahead, `redo_frame` for the instant revert keeps the frame's ROM writes; `RecordedMemory`; `MomentPlayer`: `start` loads the keyframe and puts the ROM as it was, `taken_over` when the pads differ from what it set; `check_moment`: unseen playback compared with every memory, everything put back, played again drawn when not drawing drifts (#86, `CheckHooks::redraw`, `MomentCheck::drawn`); the `.s9xmoment` file, zlib-packed where the build has it, `read_moment_info` reads only the header). `Library::moments_dir` (`<game>/moments/`), `save_moment`, `list_moments`, `rename_moment`, `delete_moment`. `CoreAccess::pads/set_pads/timeline` (`SnesCoreAccess`: `MovieGetJoypad`, loads and resets counted). Session: `beforeFrame`, `timeJumped` (rewind, reset), `keepMoment` (between frames, at once while paused), `keepPending` (the `checker` player; the frame hook plays only its writes while `checking`), `playMoment`/`startPending`, `stopMoment`, cuts named at each load (rollback, run start, Back to Normal, Paint's watch, a save state). Core: `S9xVBlankStartedFromState` (a load sets `VBlankStarted` from the frame). States: `corrupt::freeze_state`/`thaw_state` (#86: a save state plus a 7-byte trailer with the sprite overflow flags `PPU.RangeTimeOver` and `GFX.EndY`, which a save state doesn't hold; used by `SnesCoreAccess` and `headless::save_state`). App: EmuConfig `eCorruptionKeep` (`CorruptionKeep`, F8), the cockpit's `keep_moment` (Stop Playing while one plays; the state bar counts), `MomentsPage` (Workshop page 7), the Corruption menu's *Kept Moments…*.
- Across a rollback (#79): between frames, when the guard has taken a checkpoint (`CrashGuard::took_checkpoint()`), the session calls `MomentRecorder::mark(engine frame)`. On a rollback it calls `back_to(restored frame)` instead of cutting. The frames since the mark go, and so does any keyframe at or after it. The writes waiting at the mark stay, and every ROM write since stands. It falls back to a cut when the mark is gone. Measured with `corrupt-smoke --keep` (CORRUPT_KEEP_CUT=1 cuts, as before): 102 of 102 moments that span a rollback are exact, and moments under 10 s went from 84 to 14.
- Tests: `tests/corrupt/moment_test.cpp` (a fake game whose every frame depends on its pads, its ROM and writes before and inside its hook); `guard_integration_test.cpp` suite "keep a golden moment (#47)" (test ROM `build_pads`; `build_overflow` reads `$213E`, #86) and "a state loaded after the core stopped mid-frame plays its next frame whole (#47)"; `workshop_test.cpp` (Moments), `cockpit_test.cpp` (Keep This Moment); the UI tour keeps and plays one (`keep.txt`, `17a-workshop-moments.png`, `17b-cockpit-moment-playing.png`).
- Measure: `--keep [seeds]` (played guarded with a pseudo-player; every 7 s a moment kept and checked, drawn and not, plus the controls without its buttons and without its writes; `CORRUPT_KEEP_VERBOSE=1`; `CORRUPT_KEEP_DIAG=1` finds the first frame that drifts and diffs the core's state and globals).
- Docs: `golden-moments-plan`; GUIDE "Kept moments"; QA 55.
- Gotchas: since #79 a crash-guard rollback keeps the history before its checkpoint; Back to Normal, Paint's crash watch, a rewind or a loaded save still start it again. A save state doesn't hold everything the core runs on: `VBlankStarted` is set on load; the sprite overflow flags and `GFX.EndY` ride in the engine's state trailer since #86 (a moment kept before it loads them clear). A corrupted game can read what only drawing sets: the check then answers from a drawn replay (#86: 3 of 72 explorer candidates). Plain pads only (no mouse or Super Scope).

**The headless explorer (#45) and the Explored page (#46)** - from a kept moment, `snes9x-explore` plays thousands of variants unseen (4,000-6,000 an hour), each a recipe from one family (reroll, nudge, ram, code, swap, kill, data, change, grow, worn (#139)), pressing the moment's own buttons, and scores each against the moment played without corruption: alive × visible × looks like a game × moving, with a bonus for code never run before. The best (score 0.3 or more) are kept, unless they end in static or black (`ends_wrecked`; static is contrast that doesn't repeat from tile to tile, #142), with a picture strip, the recipe and their run as a kept moment that plays back exactly. **Explore** on the Moments page runs it in the background; the Workshop's **Explored** page plays a candidate, keeps it as a recipe, opens the gallery.
- Code: `corrupt/explore.cpp` (`make_variants`, `busy_wram`, `start_from`, `play_variant`: unseen, drawn, definite crashes only (`definite_crashes()`), thumbnails, new code against the map, everything put back; `score_run`), `corrupt/picture.cpp` (`differing_share`, `detail_of`), `corrupt/exploration.cpp` (`candidates.json`, `gallery_html`), `CoreAccess::picture` (`SnesCoreAccess`: `GFX.Screen`, a 64 × 56 thumbnail or the full picture), `WramAccessCounter::read_counts`. `Library::explored_dir` (`<game>/explored/<name>/`), `list_explorations`, `new_exploration_dir`, `delete_exploration`. `tests/headless/snes9x_explore.cpp` (the command; built optimized beside the app by `build-mac.sh qt`). App: `ExploreRunner` (QProcess, `nice -n 10`, reads `progress`/`folder`/`done` lines, Stop = SIGTERM, which keeps what was found), `ExploredPage` (Workshop page 8), Explore on `MomentsPage`, `CorruptionControl::explorations/keepExplored/deleteExploration`, `PanelStatus::rom_file`.
- Tests: `tests/corrupt/explore_test.cpp` (a fake game whose picture comes from its WRAM: pictures, the score's cases (the same, tinted, black, frozen, crashed, cut short, garbage, a little change, new code), the families, the WRAM picker, playing and putting back, the file, the gallery, the library); `workshop_test.cpp` (Explored, with a fake explorer script; Explore on Moments); the UI tour explores its kept moment for 15 s (`17c`, `17d`, `flows.txt`).
- Measure: `corrupt-smoke --explore [variants] [moments]` (`CORRUPT_EXPLORE_AT=frames,...`, `CORRUPT_EXPLORE_SEED`, `CORRUPT_EXPLORE_OUT=<dir>`: per scene the control strip, `scene.s9xmoment`, and for a blind test the 12 best and 12 random visible survivors under letters with `key.txt`; `CORRUPT_EXPLORE_VERBOSE=1`).
- Does the score mean anything (#81): `corrupt-smoke --placebo [variants] [moments]` plays per scene 15 natural runs (the same buttons with one press shifted, dropped or added: `perturb`) plus the control, 20 placebos that set each signal's bar and 30 held-out ones, then the variants, and counts who passes each bar; with `CORRUPT_EXPLORE_OUT`, 24 strips of 12 frames per scene (placebos, top by score, top by behaviour, random) and `key.txt`. `corrupt/envelope.cpp` (`StateTrace`, `Envelope`: apart, new colours, steady bytes broken, out of range, new functions, silenced, sprite jumps; `sprite_jump_rate`). Tests: `tests/corrupt/envelope_test.cpp`. Found: in real play 30% of placebos pass today's keep line against 11% of corruptions; the code signals (new and silenced functions, new code) separate cleanly, memory and sprite signals don't. In the explorer since #82; plan `2026-11-06-placebo-plan`.
- Against normal play (#82): before the variants, `snes9x-explore` plays the control again and 36 placebos (`perturb`): 16 natural runs build an `Envelope` (calls, pictures, code they run), 20 bar-setters give `NormalBest` (their most: score, new functions, silenced, new code). Every run has a calls tracer (`CallLog`). `judge` keeps a variant that's alive and scores over normal play's best (at least 0.3) or, visibly changed, has a code signal past its bar; candidates rank by find (score ÷ keep line + 1 per code signal). Prints `normal <done> <of>` and `normal best ...`; `candidates.json` gains `normal`, each candidate's `find`/`looks`/`acts`/signals, `tried`'s 4th number. App: `ExploreRunner` reads the normal lines (the running line says so), the Explored page's Find column, summary and why-kept text (`normal_text`, `why_kept`, `acts_text`), the charts' keep line at normal play's best and finds by strength. `corrupt-smoke --placebo` counts the rule beside the 0.3 line and picks top-find strips. Tests: `explore_test.cpp` (best, verdict, file, charts, gallery), `workshop_test.cpp` (the page, the running line). Plan `2026-11-06-normal-play-plan`.
- People's ratings (#83): **Good Find** / **Not a Find** on the Explored page rate the selected candidate (again takes it back); a **Rated** column, everyone's in its tooltip and the details. `corrupt/ratings.cpp` (`Rating` by the candidate's id with its find and score as rated, `set_rating`, `ratings_text`, `ratings_report`); `Library::ratings_path/load_ratings/save_ratings`: `ratings.<user>.json` in the exploration's folder, one per person, listed with it (`ExplorationEntry::ratings`, `explorations_in`). `CorruptionControl::rateExplored`, `rater`. `explore-ratings <library or game folder>`: counts, agreement between two people, AUC per measure (find, score, picture parts, code signals, apart, new colours), good finds by kind and by why kept. Tests: `tests/corrupt/ratings_test.cpp`, `workshop_test.cpp` (Explored #83). Plan `2026-11-07-ground-truth-plan`, QA.md 56 step 12.
- Steadier bars (#84): after the 20 bar-setting placebos, `snes9x-explore` plays one more every 20 tries, judges it against `NormalBest` so far (`later`, `later_kept`), then adds it (`add` says when a bar rose): candidates are judged again and those no longer past normal play leave; every try's find is judged against the final bars when saved. Prints `placebo <later> <kept>`; `ExploreRunner` reads it for the running line, `normal_text` says it. `corrupt-smoke --placebo` with `CORRUPT_PLACEBO_BAR=120` draws bars from sets of 10-120 placebos and a 95th-percentile bar. Tests: `explore_test.cpp` (#84), `workshop_test.cpp`. Plan `2026-11-07-ground-truth-plan`, QA.md 56 step 13.
- Every candidate replays (#86): the check at the end plays each candidate's moment not drawn, and drawn when that drifts, and prints `check N of M ... (K drawn; T s)`. Finding drifts: `SNES9X_EXPLORE_ONLY=567,399` plays only those tries (the numbers in the file names) and keeps them whatever their verdict; `SNES9X_EXPLORE_DIAG=1` checks each moment not drawn too (`diag <file>: exact drawn, not drawn drifts`), and with `ONLY` remembers every frame and prints where a replay first leaves its run (`tests/headless/state_diag.cpp`, shared with `corrupt-smoke --keep`). Plan `golden-moments-plan` (#86).
- Real moments (#85): `tools/explore_moments.sh <library> <rom> [minutes] [--user NAME]` explores every kept moment of that ROM, three at a time, niced; GUIDE.md says which moments to keep. Waiting for moments kept with F8. QA.md 56 step 14.
- What it did (#80): `candidates.json` keeps every try (`tried`: family, outcome, score); `stats_of` works out three charts, drawn by `ExploreCharts` on the Explored page (QPainter, palette colours, a tooltip per bar and dot) and as inline SVG in the gallery (theme tokens, a `<title>` per mark, the first chart also as a table): what each kind did (stopped / nothing showed / visibly changed), how the visible changes' scores spread around the keep line, when the good finds turned up. Older files get the first chart from their family totals. Tests: `explore_test.cpp` (stats, the file, the SVG), `workshop_test.cpp` (the charts and their tooltips).
- Changes, and growing (#121): *change* puts in one to three changes as What If… tries them (`WhatIfPicker`: lines, stand-ins, data the moment reads), *grow* takes one of the best twelve so far and adds one more, or takes one away (`kMostGrown` 8 in a recipe). `ExploreKnows::change`, `change_text`, `best`, set by `snes9x_explore.cpp`. Of finds that look alike only the best stays (`RunSign`, `looks_like` in `what_if.*`: the pictures of the second half), and a function a change itself calls or silences doesn't count as acting different (`Envelope::measure`'s `own_functions`). To measure: `SNES9X_EXPLORE_NO_CHANGES=1` leaves both families out, `SNES9X_EXPLORE_SAME_AGAIN=1` keeps look-alikes. Numbers: `2026-12-31-spree-plan.md`; QA 125.
- More Like This (#123): the Explored page's button (3 or 10 minutes, or an hour) explores from one candidate on: `snes9x-explore <rom> <moment> --grow <recipe.json>` sets `ExploreKnows::parent`, so every try grows from it or from what grew from it (one change more, or one of the added ones fewer). `<moment>` is the candidate's own: `ExploreStart::replay` makes its writes, each at its frame, in every run, the control and normal play too, and only the added changes come from the engine. So what's kept is unlike the find. (Its recipe isn't enough: rules rolled dice over what was known then.) `Exploration::like`; `workshop_test.cpp`, `explore_test.cpp`; QA 127.
- The show (#135): *Watch the Show…* plays the finds one after another, to rate while watching; short of finds it starts the explorer itself. `corrupt/show.*` (`ShowOrder`: which is next; `moment_to_explore`), `qt/src/ShowWindow.*`, `ExploredPage::openShow`, `PanelStatus::takeovers`. Tests: `tests/corrupt/show_test.cpp`, `tests/qt/show_window_test.cpp`; tour `17d2`. Plan `2026-12-31-spree-plan.md`; QA 134.
- Docs: `2026-11-05-explorer-plan`; GUIDE "Exploring a moment"; QA 56, 125, 127.
- Gotchas: the detector's guesses misread unseen frames (every control "crashed" at 480 frames); a pseudo-player's Start pauses the game for the whole window. The score was tuned on blind ratings and confirmed on held-out ones (top 12 rated 2.57 against 1.62 for random visible changes; scores of 1 and up 3.4 of 5); in a quiet scene few variants change anything, and the floor keeps a short list. Keep as Recipe doesn't carry ROM changes the starting moment already had. Unseen frames don't count WRAM reads (by design), so `snes9x-explore` plays the moment once in plain view to aim the ram family (a first version counted during the unseen control and aimed nowhere).

## Phase 12: remote control (#53)

**Remote control** - a phone or browser page that drives the live run. Only the owner and one friend connect; no game picture (they stream). The public hostname lives in the owner's tunnel setup, never in this repo.
- Code: `corrupt/remote_api.cpp` (Control interface, Gate lock-out 5/min, Connection hello+token, actions active/back_to_normal/reroll/mark_crash/chaos/rule_enabled/rule_strength/hotkey/watch/paint/starter, `status_json`, binary `S9XM` memory messages), `qt/src/RemoteServer.cpp` (QHttpServer + QWebSocket, 127.0.0.1 only), `qt/src/RemoteControl.cpp` (SessionRemote), page `qt/src/resources/remote/{index.html,remote.css,remote.js}` (`remote.qrc`), the Workshop's Sharing page (EmuConfig `RemoteEnabled`, `RemotePort` 8095, `RemoteAddress`, `RemoteToken`). The page remembers the key in localStorage; a wrong key forgets it. Starter picker shares `Starters.cpp`.
- Tests: `tests/corrupt/remote_api_test.cpp`, `tests/qt/remote_server_test.cpp`, `tests/remote/remote_e2e.sh` + `remote_e2e.mjs`.
- Docs: `remote-plan`; QA 31; GUIDE "Remote control from a browser".
- Gotchas: `http->bind(tcp)` owns the QTcpServer; do not delete it. Never put the hostname, a token or an email in the repo.

**Surprise Me (UX-27)** - on the start card and in the menu beside Save: a random starter, started at once.
- Code: `RecipeActions::surprise`, `shows_by_itself` (`Starters.hpp`): every rule on a timer, on the graphics, colours, sprites, picture or sound chip. Measured on Super Mario World and F-Zero (2026-12-28, 10 s each): all 12 of those showed or set the sound within 5 s; of the 3 on work RAM or sound memory, one showed anything, on one game, so they are left out. Tests: `tests/qt/cockpit_test.cpp`. QA 88.

**Try (UX-28)** - in the rule editor: the rule fires once in the running game; the next try or closing puts it back.
- Code: `corrupt/rule_trial.{h,cpp}` (`RuleTrial`: a throwaway copy of the engine fires it, so the run, its log and its dice never hear of it), session `tryRule`/`endTry`/`tryNews` with a `PaintWatch` of its own, `RuleTryer.hpp` (what the editor sees), `EmuMainWindow::runUnfocused`. Tests: `tests/corrupt/rule_trial_test.cpp`, `tests/qt/rule_editor_test.cpp`, the UI tour (`17k2`). QA 89.
- Gotcha: the engine's event log keeps 10,000 writes, so `RuleTrial` notes the writes itself.

**Viewers (#54)** - people watching a stream run the corruption: Twitch chat, or any backend over a WebSocket. An optional extra, off by default; nothing depends on it.
- Code: `crowd/` (no Qt, no engine, no network): `types.h`, `commands` (chat line to `Action`), `Director` (who may, waits, one at a time or a vote), `Protocol` with `TwitchChat` (IRC, anonymous and read-only) and `Backend` (JSON), `settings`. `qt/src/crowd/`: `CrowdLine` (one WebSocket: retries, silence), `CrowdGame` (`crowd::Game` on #53's `remote::Control`), `CrowdHub` (all of it together), `ViewersPage`. The rest of the app: made in `CorruptionDock`, `CorruptionControl::viewers()`, a Workshop page, EmuConfig `Viewers` (one JSON line).
- A new service is one `crowd::Protocol` and a line in `CrowdHub::apply`.
- Tests: `tests/crowd/crowd_test.cpp` (its own program, `crowd-tests`), `tests/qt/viewers_test.cpp` (a local WebSocket server); the UI tour runs `tools/viewers_backend.py` against the real session (`flows.txt`, `viewers.txt`).
- Docs: `2026-12-28-viewers-plan.md` (research, protocol); QA 87; GUIDE "Viewers: your chat runs the corruption".
- Gotchas: `engine_boundary_check.sh crowd` fails an include from outside the folder. The anonymous Twitch login isn't in Twitch's documentation. Viewers' names are strangers' text: through `clean_name`, never into the library.

**Privacy check** - a pre-commit check that rejects private words and secret-shaped strings.
- Code: `tools/privacy_check.sh [--staged]`, `tools/install-hooks.sh`; word list is the git-ignored `.private-words` (or `SNES9X_PRIVATE_WORDS`).
- Tests: `tests/remote/privacy_check_test.sh`.
- Docs: `remote-plan`.

**Live shared library (#62)** - the library syncs while you play (Syncthing, through an always-on computer that holds the git clone); git gets it when someone runs `push`.
- Code: `is_sync_leftover` (conflict copies, `.syncthing.*` / `~syncthing~` temp files, `.stfolder`) skipped by every per-person scan and `list_recipes`; `Library::conflict_copies`, `others_stamp` (everyone else's learned files: name, size, time), `recipes_stamp`; session `checkLibrary` every 30 s between frames (others changed: save ours, `loadCrashMap`, `code_map_reload`; recipes changed: `Status::library_generation` and the cockpit's `refreshRecipes`; conflicts: a note); `SNES9X_PLAYER` overrides the user name; `tools/library/stignore`, `tools/library/push.sh` (copied into the library repo as `tools/push.sh`).
- Tests: `tests/corrupt/live_library_test.cpp`; `tests/library/push_test.sh` (in `./build-mac.sh test`).
- Docs: `live-library-plan`; README "Playing together live"; QA 37.
- Gotchas: a reload reads everyone's code maps again (a few MB): at most once per 30 s, when someone else saved. Device ids and where the server keeps the folder belong in the private homelab repo.

## Tools and scripts

- `build-mac.sh qt` builds `build/qt/snes9x-qt` (prints compiler errors) and `build/qt/snes9x-explore` (optimized, from `build/explore`). `app` builds the Cocoa Snes9x.app, `libretro` the core, `all` all three.
- `build-mac.sh test [args]` builds and runs `corrupt-tests` (args pass to doctest), `corrupt-headless-tests` and `corrupt-qt-tests` (offscreen; PNGs in `build/tests/shots`). It reports crashing test binaries.
- `build-mac.sh asan` runs the same suites under AddressSanitizer (`build/tests-asan`).
- `tests/qt/ui_tour.sh <out> [rom] [--dark] [--scale N]` screenshots every window using the app's `SNES9X_UI_TOUR=<dir>`, with a scratch config and a ROM copy. `TOUR_PLATFORM=cocoa SNES9X_COLOR_SCHEME=light|dark` gives the real Mac look (windows show for about 30 s).
  It runs as three parts side by side, about 45 s (`TOUR_PARTS="3"` for one; a new step goes in one of the `part(n)` blocks in `CorruptionDock.cpp`, and may not count on another part's).
- `tests/qt/ui_tour_matrix.sh <out> [--mac]` runs the tour in Fusion light/dark at scale 1 and 2 (and Mac light/dark); `audit.txt` lists anything a screen reader would miss, and any control without a tooltip.
- `tests/remote/remote_e2e.sh <out> <rom>` runs the real app offscreen with remote control on and a headless Chromium (via `~/scripts/kh-browser.mjs` or `BROWSER_HELPER`) at phone width, light and dark.
- `tools/privacy_check.sh [--staged]`, `tools/install-hooks.sh` as above.
- `tools/make-mac-launcher.sh`: *Snes9x Corruptions.app* in `~/Applications`, which rebuilds when HEAD is newer than `build/qt/built-from` and then starts the app.
- `tools/site/build.sh [--no-clips] [--no-shots]`: the docs page (#87, plan `2026-11-23-docs-site-plan.md`) into `build/site`: the page from `docs/site/`, clips per `docs/site/media.txt` (`corrupt-smoke --clip` with `docs/site/recipes/`, then ffmpeg), screenshots from the UI tour at 2x on a copy of the library. Nothing it makes is committed (game art). Hosting lives in the private homelab repo. QA 57.
- Run GUI tests on a ROM copy with a scratch `XDG_CONFIG_HOME` (`snes9x/snes9x-qt.conf` with `Mute=true`); the `.srm` is written next to the ROM.
- Run at most 3 `corrupt-smoke` processes at once, with `nice`.

`build/tests/corrupt-smoke <rom> <recipe.json> [frames=600] [warmup=600] [mode]`. Modes (from the usage comment at the top of `tests/headless/corrupt_smoke.cpp`):

- (none): run `frames` clean and with the recipe from a saved state; report changes; check every logged write reads back.
- `--guard [noblame]`: one guarded run like the app; reports crashes, rollbacks, liveness. `noblame` blames rules only.
- `--replay`: start at a frame boundary via RunControl, play on, restart from the saved moment, check the same memory and picture.
- `--copies`: list WRAM copies of the sprite table and palette.
- `--map`: print the VRAM and ARAM map with nonzero counts.
- `--access [dir]`: count WRAM reads and writes; busiest blocks; optional raw dumps.
- `--codemap [file]`: record the code map; speed with and without tracing; coverage; optional map file.
- `--jumps [file]`: record jumps; cost; jump tables found; optional jump log file.
- `--swaps [seeds=10] [count=3]`: pointer swap vs random bytes vs clean, unguarded.
- `--calls`: call noting's cost; functions found over time; the busiest (#26).
- `--repeat [count=24] [dir]`: single functions run twice vs off vs clean, from `--clip`'s moment (#97).
- `--kill [seeds=10] [count=6]`: turning busy functions off vs random opcodes vs clean, unguarded (#34).
- `--derail-fp [learn]`: false alarms of the derail watch on a clean game.
- `--instant [seeds=5]`: guard alone vs with instant revert.
- `--ahead [seeds=5]`: instant revert in both arms; the second tests each live ROM firing first.
- `--nmi`: clean NMI-off stretches per game.
- `CORRUPT_STATE=<file>` (any mode): load an uncompressed save state after the warmup (gunzip a Snes9x `.000`), to measure real play instead of the attract mode.
- `--eyes [seeds]`: the guard, #51 and #52 in both arms; the first blind after a landing, as before #57.
- `--learn [held=3] [from=0]`: crash-map learning, then held-out seeds plain vs avoid vs random control.
- `--dump <dir>`: write raw `.bin` per target (needs a recipe and frames; used for viewer pictures).
- `--states`: state variables (#28): the same with the work RAM reads before each jump; prints the variables, their places and values, and what finding costs (`CORRUPT_STATES_OUT=<file>` writes the library's file). `--state-jumps [seeds] [moments]` and `--state-rules [seeds] [moments]` measure state jumps (#33): see the plan.
- `--ram-kinds [seeds=6] [moments=4]`: does aiming at work RAM by behaviour (#96) help? Rollbacks and changed pictures per kind against any byte, with a sign test, and the watch's cost.
- `--tables`: ROM tables (#27): columns, records and stride, from indexed reads. `--records [seeds] [moments]` measures record ops (#36, not built); `CORRUPT_ARMS=shuffle,scatter` plays only those arms.
- `--scripts`: script engines (#43): the pseudo-player plays `frames` frames while the tracer notes every indirect jump with the ROM reads before it; prints the engines found (rule, commands with lengths, places, how much is read forwards), the candidates kept, and what the log costs against the tracer alone. Plan `2026-11-23-script-engines-plan.md`.
- `--clip <dir> [seeds=3]`: pictures for the docs page (#87). The pseudo-player plays `CORRUPT_CLIP_LEAD` frames (learning the code map, jump tables and functions), then the same buttons clean and per seed with the recipe; writes `frames` PNGs each, from a second before the first visible difference. Prints how far each seed goes from clean. `CORRUPT_CLIP_MENUS`, `CORRUPT_CLIP_SKIP`, `CORRUPT_CLIP_ONLY`.
- Env: `CORRUPT_CODEMAP`, `CORRUPT_LEARN_VERBOSE`, `CORRUPT_INSTANT_VERBOSE`, `CORRUPT_KILL_VERBOSE`, `CORRUPT_WATCH_BYTE` (one ROM byte's flags, value and PC each frame, the first 400), `CORRUPT_DUMP_DIR`, `CORRUPT_SHOTS_DIR`.

## Tried and removed (read before building a new safety feature)

Ideas that were built, measured on real games and taken out because they didn't pay. The
code is in git history at the commits named; the plan doc's section has the full numbers.
Don't build these again without a new reason that answers why they failed.

**Test at first use (#55)**, removed 2026-11-01 (built in `b3d3b997`). When the game first
ran a changed ROM byte, it played a second ahead from the frame's start with and without the
byte and put it back if only the run with it crashed.
- Result: it put back 0-2 bytes per game in 10 minutes, and rollbacks didn't go down (FE4
  Code roulette 36 -> 42, Goof 3 -> 4, Pocky unchanged; 5 seeds each).
- Why it fails: a corrupted byte rarely crashes the game within a second of its first use.
  The crashes come seconds later (NMI off, a fuse lit earlier), or from several bytes
  together, or from damage already in RAM. A short run from the first use can't see them.

**Record ops (#36)**, measured and never built, 2026-12-23: swapping two records of a ROM table
(#27), shuffling one field across its records, or nudging it.
- Result: against random bytes in the same places, swap 18 pairs to 19, shuffle 14 to 14, nudge
  13 to 23 (200 runs an arm, four games). A first run had shuffle far ahead, only because it
  changed more bytes than the random arm did: give each arm a control of its own size.
- Why it fails: random bytes in data seldom stop a game, so a gentler change saves nothing. The
  finder (`corrupt/tables.{h,cpp}`) and `corrupt-smoke --tables`, `--records` remain; the app
  doesn't use them.

**Bounded RAM (#37)**, measured and never built, 2026-12-23: RAM rules that give a state variable
(#28) only values it has held.
- Result: no pair of 96 differed in rollbacks (*Low WRAM roulette*, four games, guard on).
- Why it fails: a game's states are a few dozen bytes, so a random byte seldom lands on one, and
  what crashes is the stack and pointers. `corrupt-smoke --state-rules` measures it.

**Proven blame (#56)**, removed 2026-11-01 (built in `fd33b13b`, `2b256adb`; narrowing fixed
in `1f8b1bd6`). A crash that came back after a rollback was replayed unseen from the guard's
checkpoints, with and without the changed bytes, narrowed by halves to the few bytes that
cause it, and only those were fixed.
- Result: no gain over guessing that holds up. After the narrowing fix, FE4 Code roulette 42
  -> 39 rollbacks and Pocky Code drip 9 -> 8, but FE4 Code drip 15 -> 20 (worse). Gaps that
  small are inside seed-to-seed noise, which was never measured. Only 7 of 17 replayed
  crashes could be proven at all. Each proof stalls the game 1-2 s.
- Why it fails: it assumes a crash comes from a few ROM bytes a replay can find. Many come
  from state already corrupted in RAM, from bytes read as data (unseen after a landing), or
  from combinations; and a corrupted game is chaotic, so a replay without some bytes goes
  somewhere else entirely. The cheap guess (the changed bytes the game ran last) already
  gets most of what there is.
- Trap worth remembering: its first version narrowed by "the half that crashes on its own"
  and reported 42 of 43 crashes proven. That proved bytes the game *could* crash on if it
  got further, not the ones that did. A proof has to test that cleaning a byte *prevents*
  the crash. Self-reported success rates are not evidence; rollbacks and frames lost are.

**Lessons for the next safety idea**
- The guard's real gains came from #51 (instant revert: rollbacks roughly halved on all
  three games) and, for opcode changes, #52 (test before applying). Both act on something
  seen *right away* (a landing, a crash in the next 3 s of one change). Ideas that try to
  explain a crash after the fact did not pay.
- Measure the noise first: run the baseline arm over enough seeds (say 20) to see its
  spread before trusting a gap of a few rollbacks.
- Count what the player feels (rollbacks, frames lost, corruption kept, stalls), not what
  the feature reports about itself.

