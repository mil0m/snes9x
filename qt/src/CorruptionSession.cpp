#include "CorruptionSession.hpp"
#include "corrupt/bps.h"
#include "corrupt/gif.h"
#include "corrupt/exact_recipe.h"
#include "corrupt/instruction_help.h"
#include <span>
#include "corrupt/change_risk.h"
#include "corrupt/function_repeat.h"
#include "corrupt/skip_rule.h"
#include "EmuConfig.hpp"
#include "corrupt/hook.h"
#include "corrupt/chips.h"
#include "corrupt/core_sound.h"
#include "corrupt/journal.h"
#include "corrupt/recipe_json.h"

#include "snes9x.h"
#include "memmap.h"
#include "fscompat.h"
#include "display.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>

namespace fs = std::filesystem;
using namespace corrupt;

namespace
{

constexpr uint64_t kBackupCheckFrames = 60; // about once a second
constexpr const char *kUntitled = "Untitled"; // the recipe a game starts with (#74)

std::string hex_bytes(const unsigned char *data, size_t size)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; i++)
    {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 0xF];
    }
    return out;
}

GameId current_game()
{
    GameId id;
    id.title = clean_title(Memory.ROMName);
    id.sha256 = hex_bytes(Memory.ROMSHA256, sizeof(Memory.ROMSHA256));
    char crc[16];
    snprintf(crc, sizeof(crc), "%08x", Memory.ROMCRC32);
    id.crc32 = crc;
    return id;
}

// Whose journal this is: one file per person in a shared library. SNES9X_PLAYER overrides it
// (two copies of the app on one computer, sharing a folder, for trying #62).
std::string user_name()
{
    for (auto var : { "SNES9X_PLAYER", "USER", "USERNAME" })
        if (auto v = getenv(var); v && *v)
            return v;
    return "player";
}

uint64_t random_seed()
{
    std::random_device rd;
    return (uint64_t(rd()) << 32) ^ rd();
}

} // namespace

CorruptionSession &CorruptionSession::get()
{
    static CorruptionSession session(std::make_unique<SpreadTester>()); // the way that never stops the game
    return session;
}

void CorruptionSession::frameHook()
{
    auto &s = get();
    if (s.checking)
    {
        // A kept moment checked unseen (#47): its own writes, nothing else's.
        s.checker.in_hook(s.memory);
        s.access.note_frame_start();
        return;
    }
    if (s.probing)
    {
        s.access.note_frame_start();
        return;
    }
    if (s.running_ahead)
    {
        // A frame of a run ahead (#52): betweenFrames already holds the lock, and only the
        // engine belongs in it (no backups of a future that may not happen).
        s.engine.set_held_inputs({ s.held_keys, s.access.pads(), {}, take_notes() });
        s.engine.on_frame(s.rom);
        s.access.note_frame_start();
        return;
    }
    s.onFrame();
}

void CorruptionSession::configureGuard()
{
    const auto &recipe = engine.recipe();
    guard.set_policy(policy_override.value_or(recipe.crash_policy.value_or(PolicyKind::Reroll)));
    DetectorConfig cfg = recipe.crash_detection.value_or(DetectorConfig{});
    cfg.enabled = cfg.enabled && detection_enabled;
    guard.set_detector_config(cfg);
    guard.on_journal = [this](const JournalEntry &e) { writeJournal(e); };
    guard.set_byte_blame(&rom_blame);
    guard.set_still_check([this] { return stillScreenAnswers(); });
    guard.set_else_wrong([] { return cpu_slips(cpu_wrongs()); });
    paint_watch.set_still_check([this] { return stillScreenAnswers(); });
    try_watch.set_still_check([this] { return stillScreenAnswers(); });
    rom_blame.set_policy(recipe.rom_policy.value_or(RomPolicy::Revert), recipe.seed);
    instant.set_enabled(recipe.instant_revert.value_or(true) && instant_enabled);
    ahead->set_config(ahead_config(recipe, test_first_enabled));
}

void CorruptionSession::writeJournal(const JournalEntry &entry)
{
    fs::path path = library_root.empty()
                        ? fs::path(EmuConfig::findConfigDir()) / "corruption-journal" /
                              (game_folder_name(game.title, game.sha256) + ".jsonl")
                        : Library(library_root).journal_path(game, user_name());
    auto err = append_journal(path, journal_line(entry, BackupClock::now()));
    if (!err.empty())
        note("Journal: " + err);
}

void CorruptionSession::betweenFrames()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    sound_orders().end_frame();
    if (back_to_normal)
    {
        back_to_normal = false;
        if (surprise_state.looking || rotting.on())
            endSurprise("Stopped: you went back to normal."); // it would start corrupting by itself
        if (what_state.looking)
            whatIfLooked("Stopped: you went back to normal.");
        if (!stay_here && control.has_anchor())
            leaving("you went back to normal", true); // before anything is put back (#125)
        engine.set_active(false);
        rom.restore_clean();
        bool moment = !stay_here && control.has_anchor() && access.load_state(control.anchor());
        clear_chips(recorded); // normal has no lens (#88), also when it stays here or nothing loaded
        if (!sound_orders().swaps().empty())
        {
            sound_orders().set_swaps({});
            recorder.cut("you went back to normal"); // the history before has them
        }
        if (moment)
        {
            recorder.cut("you went back to normal");
            RomTracer::forget_state_reads();
            ram_watch.skip();
            ram_touched = touched_at_start;
            ram_writes_seen = recorded.work_ram_writes();
        }
        player.stop();
        castJumped();
        guard.reset();
        instant.drop();
        live_reset.forget();
        at_normal = true;
        // The panel's state bar says it's back to normal; only a half-way return needs words.
        note(moment || stay_here ? std::string() : "Only the ROM went back: there was no run start to go back to");
        S9xSetInfoString("Corruption: back to normal");
    }
    // Paint's own crash watch (#66), corrupting or not; a rollback here ends this frame's work.
    if (watchPaint())
    {
        tracer.take_derail(); // from the frame that crashed, which never happened now
        return;
    }
    if (watchTry())
    {
        tracer.take_derail();
        return;
    }
    // The instant revert first, before anything reads the frame that ran: a changed ROM byte
    // that sent the CPU into non-code is fixed and the frame played again (#51). The note is
    // taken every frame, which also lets the tracer mark the map again.
    auto caught = instant.after_frame(tracer.take_derail(), engine.current_frame(), access, rom_blame);
    if (caught)
    {
        recorder.redo_frame(access.timeline()); // the frame is played again: recorded again (#47)
        hand = hand_before;
        ram_watch.skip();
        auto entry = journal_entry(*caught);
        entry.recipe = engine.recipe().name;
        entry.seed = engine.recipe().seed;
        entry.policy = rom_policy_name(rom_blame.policy());
        writeJournal(entry);
        if (crash_map.rom_crashed(caught->offsets))
            engine.set_hot_mask(crash_map.hot_mask());
        note(caught->headline, caught->summary);
        std::string shown = "Corruption: caught a bad jump, " + caught->rom_action;
        S9xSetInfoString(shown.c_str());
    }
    if (engine.waiting())
        leaving("the run started", true);
    auto started = control.between_frames(engine, access, &rom);
    if (started != RunControl::Started::Nothing)
    {
        recorder.cut("the run started");
        live_reset.forget(); // the run starts from normal
        audition.forget(); // the ROM is as this run starts it
        RomTracer::forget_state_reads(); // the same run aims its state jumps the same (#33)
        ram_watch.skip();
        touched_at_start = ram_touched && started != RunControl::Started::FromAnchor;
        sound_sets.clear(); // frames count from here again, and the recipe's own are in
        at_normal = false;
        moment_on_disk = started == RunControl::Started::FromAnchor;
        pinChanged();
        if (auto skipped = control.last_pins().mismatched)
            note(std::to_string(skipped) + (skipped == 1 ? " pin was" : " pins were") +
                 " made on another version of this ROM and left out");
    }
    switch (started)
    {
    case RunControl::Started::FromAnchor:
        guard.reset(); // its checkpoints belong to the timeline we just left
        castJumped();
        instant.drop();
        note("Started from the recipe's saved moment");
        S9xSetInfoString("Corruption: back to the saved moment");
        break;
    case RunControl::Started::AnchorFailed:
        note("The saved moment didn't load; started from here instead");
        break;
    default:
        break;
    }
    resetNow(); // before the guard: its checkpoint has it in
    soundsAsKept(); // so do the sounds that play for others (#136)
    // Which changed ROM bytes the game used this frame, for the guard to blame.
    rom_blame.collect(engine.current_frame());
    // The crash map collects this frame's writes before the guard can roll them back.
    crash_map.observe(engine.event_log(), engine.current_frame());
    const CpuBytes wore = cpu_wrongs();
    auto out = guard.between_frames(engine, access);
    what_queued.clear();
    // A kept moment keeps the history before the guard's checkpoint (#79): marked here, where
    // the guard takes them, and gone back to on a rollback (before the ROM's undo writes, which
    // it records).
    if (guard.took_checkpoint())
        recorder.mark(engine.current_frame());
    if (out.kind != GuardOutcome::Nothing)
    {
        recorder.back_to(out.restored_frame, access.timeline(), "the crash guard rolled back");
        // What was picked of the processor goes on after a rollback (#140), so it can still be taken back.
        const bool gave_up = out.kind == GuardOutcome::GaveUp;
        auto &sums = lenses[size_t(Lens::OneSum)].picked, &wears = lenses[size_t(Lens::Worn)].picked;
        std::vector<LensSearch::Picked> sums_picked, wears_picked;
        if (!gave_up)
            sums_picked.swap(sums), wears_picked.swap(wears);
        takeBacksGone();
        sums.swap(sums_picked), wears.swap(wears_picked);
        RomTracer::forget_state_reads();
        ram_watch.skip();
        for (auto &[at, set] : sound_sets) // a slider moved since isn't what crashed the game (#93)
            if (set.first >= out.restored_frame)
                recorded.write(Target::SOUND, at, set.second);
        // The processor's doing (#138), unless another rule or a byte of the ROM was there to blame, the first time.
        const bool others = !out.rom_blamed.empty() || std::any_of(out.suspects.begin(), out.suspects.end(), [&](uint32_t r) {
            return r < engine.recipe().rules.size() && engine.recipe().rules[r].range.target != Target::CPU;
        });
        auto now = wore;
        const char *says = "";
        if (gave_up || (cpu_slips(wore) && (!others || guard.consecutive_crashes() > 1)))
        {
            now = cpu_after_crash(wore, gave_up, sums.empty() ? std::nullopt : std::optional(sums.back().put.set.front().first));
            if (cpu_slips(wore))
                says = gave_up                                             ? ", the processor right again"
                       : now[cpu::Arrangement] != wore[cpu::Arrangement] ? ", the processor goes wrong in other places"
                                                                          : ", one of the processor's wrong places is out";
        }
        std::erase_if(sums, [&](auto &p) { // the one taken out can't be taken back
            auto at = p.put.set.front().first;
            return wore[at] && !now[at];
        });
        for (uint32_t i = 0; i < now.size(); i++)
            if (now[i] != cpu_wrongs()[i])
                recorded.write(Target::CPU, i, now[i]);
        out.headline += says;
        out.summary += says;
    }
    effectsForRules();
    bytesForRules();
    if (rotting.on() && !surprise_state.looking) // its clock runs while something else is being tried
        rotStep();
    if (cast_asked)
        castStep(std::chrono::milliseconds(9)); // of a frame's 16
    else if (effects_asked)
        effectsStep(std::chrono::milliseconds(9));
    else if (lines_state.looking)
        linesStep(std::chrono::milliseconds(9));
    else if (surprise_state.looking)
        surpriseStep(std::chrono::milliseconds(9));
    else if (what_state.looking)
        whatIfStep(std::chrono::milliseconds(9));
    else if (selves_state.looking)
        selvesStep(std::chrono::milliseconds(9));
    else if (mix_state.looking)
        mixStep(std::chrono::milliseconds(9));
    else if (looksLooking())
        looksStep(std::chrono::milliseconds(9));
    else if (bytes_state.trying)
        tryBytesStep(std::chrono::milliseconds(9));
    else if (bytes_state.looking)
        bytesStep(std::chrono::milliseconds(9));
    if (sound_looks > 0)
    {
        auto now = sound_now();
        for (size_t v = 0; v < now.voices.size(); v++)
            now.voices[v].level = std::max(now.voices[v].level, sound_seen.voices[v].level);
        sound_seen = now;
        if (sound_looks % 30 == 0)
            sound_instruments = instruments_loaded();
        sound_looks--;
    }
    soundsAsKept(); // the player may have changed them since the checkpoint
    live_reset.after_guard(out);
    rom.after_guard(out); // save states don't hold the ROM: undo its edits after the checkpoint
    // The instant revert watches while a run could change the ROM (the watch costs a little on
    // every instruction), and keeps the state the next frame starts from meanwhile.
    bool rom_run = engine.active() && (rom.changed() > 0 || std::any_of(engine.recipe().rules.begin(),
                                                                        engine.recipe().rules.end(), [](const Rule &r) {
                                                                            return r.enabled && r.range.target == Target::ROM;
                                                                        }));
    bool watch_now = (instant.is_enabled() || ahead->config().tests_any(engine.recipe())) && rom_run && tracer.tracing();
    if (watch_now != watching_derails)
    {
        watching_derails = watch_now;
        tracer.watch_derails(watch_now ? &derails : nullptr);
    }
    instant.keep(access, engine.current_frame(), watch_now && instant.is_enabled());
    if (auto survivors = rom_blame.take_survivals(); !survivors.empty())
        crash_map.rom_survived(survivors);
    if (crash_map.crashed(out))
        engine.set_hot_mask(crash_map.hot_mask());
    if (crash_map.save_due())
        saveCrashMap();
    watch.observe(memory, engine.event_log(), engine.current_frame());
    if (watch.watching() && watch.target() == Target::WRAM)
    {
        wram_access.start();
        wram_access.take(watch);
    }
    else
        wram_access.stop();
    // The Live overlay: what the game used this frame. After the blame has collected, since
    // both read the touched bits; the blame passes on the changed bytes it cleared.
    if (watch.watching() && watch.target() == Target::ROM)
        rom_heat.observe(code_map.mine().data(), code_map.mine().size(), rom_blame.used_this_frame());
    else
        rom_heat.pause();
    if (code_map_reload)
    {
        if (code_map.unsaved())
            saveCodeMap(); // to the library it came from
        if (jump_log.unsaved())
            saveJumpLog();
        if (script_log.unsaved())
            saveScriptLog();
        if (state_log.unsaved())
            saveStateLog();
        if (call_log.unsaved())
            saveCallLog();
        loadCodeMap(true);
    }
    code_map.tick();
    if (code_map.save_due())
        saveCodeMap();
    jump_log.tick();
    if (jump_log.save_due())
        saveJumpLog();
    script_log.tick();
    if (script_log.save_due())
        saveScriptLog();
    state_log.tick();
    if (state_log.save_due())
        saveStateLog();
    if (state_log.look()) // a jump a frame
        state_shown = state_marks(state_log.variables(), memory.size(Target::WRAM));
    call_log.end_frame(); // the frame's calls count towards each function's frames (#26)
    if (call_log.save_due())
        saveCallLog();
    if (++code_frames % 30 == 0) // twice a second: copying a 6 MB map isn't free
    {
        if (watch.watching() && watch.target() == Target::ROM)
        {
            code_shown = code_map.combined().flags();
            for (auto &f : code_shown)
                f &= codeflag::All; // the viewer tells known bytes by any flag at all
        }
        else
            code_shown = {};
    }
    if (code_frames % 1800 == 900) // every 30 s
        checkLibrary();
    if (code_frames % 300 == 1)
    {
        auto all = code_map.combined();
        code_coverage = all.coverage();
        findJumpTables(all);
        findBodies(all);
        findScriptEngines();
        guard_dirty = true; // rollbacks may have undone flips; cheap enough every 5 s
    }
    if (guard_dirty)
        rebuildGuard();
    if (watch.watching())
        live_map = watch.target() == Target::VRAM   ? video_map(SnesCoreAccess::video_layout())
                   : watch.target() == Target::ARAM ? sound_map(SnesCoreAccess::sound_layout())
                                                    : std::vector<MapArea>{};
    if (out.kind != GuardOutcome::Nothing)
    {
        last_crash = out.summary;
        note(out.headline.empty() ? out.summary : out.headline, out.summary);
        S9xSetInfoString(out.summary.c_str());
    }
    testAhead(); // last: it plays the next frame's ROM changes ahead from exactly here
    tryPending(); // and a change asked for in Change It (#78), from the same place
    if (keep_pending || keep_left)
        keepPending(); // a moment kept (#47), checked from here
    startPending();    // and one to play back, from the next frame
}

void CorruptionSession::tryPending()
{
    if (!pending_try)
        return;
    Change c = std::move(*pending_try);
    pending_try.reset();
    AheadHooks hooks;
    bool tracing = tracer.tracing();
    if (watching_derails && tracing)
        hooks.take_derail = [this] { return tracer.take_derail(); };
    if (tracing)
    {
        hooks.begin = [this] { tracer.note_jumps(false); };
        hooks.end = [this] { tracer.note_jumps(true); };
    }
    running_ahead = true;
    recorder.hold(true);
    auto result = try_change(try_runner, engine, rom, access, { code_map.mine().data(), code_map.mine().size() }, hooks,
                             c, kTryFrames, tracing);
    running_ahead = false;
    recorder.hold(false);
    recorder.accept(access.timeline()); // the try put everything back
    ahead->accept(access.timeline());
    last_try = TriedChange{ ++tries_made, std::move(c), std::move(result) };
}

bool CorruptionSession::stillScreenAnswers()
{
    ProbeResult answer;
    aside([&] { answer = button_probe.press(access, { code_map.mine().data(), code_map.mine().size() }); });
    return answer.reacted;
}

void CorruptionSession::aside(const std::function<void()> &play, bool landings)
{
    bool tracing = tracer.tracing();
    if (tracing)
        tracer.note_jumps(false);
    if (!landings)
        tracer.rest(true);
    probing = true;
    recorder.hold(true);
    play();
    tracer.rest(false);
    probing = false;
    recorder.hold(false);
    recorder.accept(access.timeline()); // everything is as it was
    ahead->accept(access.timeline());
    if (tracing)
        tracer.note_jumps(true);
    tracer.take_derail(); // one from the frames played ahead never happened
}

void CorruptionSession::testAhead()
{
    if (!watching_derails || !tracer.tracing())
    {
        ahead->stop(engine, rom); // the watch is on exactly while a run could change the ROM
        return;
    }
    AheadHooks hooks;
    hooks.take_derail = [this] { return tracer.take_derail(); };
    hooks.watch = &derails;
    hooks.begin = [this] { tracer.note_jumps(false); };
    hooks.end = [this] { tracer.note_jumps(true); };
    running_ahead = true;
    recorder.hold(true);
    auto tested = ahead->before_frame(engine, rom, access, { code_map.mine().data(), code_map.mine().size() }, hooks);
    running_ahead = false;
    recorder.hold(false);
    recorder.accept(access.timeline()); // the runs ahead put everything back
    if (tested.summary.empty())
        return;
    note(tested.headline.empty() ? tested.summary : tested.headline, tested.summary);
    std::string shown = tested.kind == AheadResult::Skipped ? "Corruption: tested ahead, a change skipped"
                                                            : "Corruption: tested ahead, a change re-rolled";
    S9xSetInfoString(shown.c_str());
}

void CorruptionSession::stateLoaded()
{
    std::lock_guard lock(mutex);
    leaving("a saved state was loaded", false);
    recorder.cut("a saved state was loaded");
    live_reset.forget(); // the state may be from before one: it's what the player wanted back
    ahead->cancel(rom); // a test of the moment before; what it held is tested from here
    player.stop();
    guard.reset();
    instant.drop();
    access.set_notes_waiting({}); // of the moment before
    call_log.forget_now(); // what ran a moment ago is from another moment of the game
    castJumped();
    RomTracer::forget_state_reads();
    ram_watch.skip();
    ram_touched = false; // the game's own again, as far as anyone can tell
    ram_writes_seen = recorded.work_ram_writes();
}

void CorruptionSession::markCrash()
{
    std::lock_guard lock(mutex);
    guard.mark_crash();
}

void CorruptionSession::markSoftLock()
{
    std::lock_guard lock(mutex);
    guard.mark_soft_lock();
}

void CorruptionSession::setPolicyOverride(std::optional<PolicyKind> policy)
{
    std::lock_guard lock(mutex);
    policy_override = policy;
    configureGuard();
}

void CorruptionSession::setTestFirstEnabled(bool enabled)
{
    std::lock_guard lock(mutex);
    test_first_enabled = enabled;
    configureGuard();
}

void CorruptionSession::setTestFirstSeconds(double seconds)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return;
    engine.set_test_first(seconds);
    configureGuard();
}

void CorruptionSession::setResetAtStart(bool on)
{
    std::lock_guard lock(mutex);
    if (has_recipe)
        engine.set_reset_at_start(on);
}

void CorruptionSession::setInstantEnabled(bool enabled)
{
    std::lock_guard lock(mutex);
    instant_enabled = enabled;
    configureGuard();
}

std::string CorruptionSession::playerName()
{
    return user_name();
}

std::string CorruptionSession::removeKept(const KeptItem &item)
{
    switch (item.kind)
    {
    case KeptItem::Kind::Switch: forgetSwitch(item.at); return {};
    case KeptItem::Kind::Change: forgetChange(item.at); return {};
    case KeptItem::Kind::Protect: return protectFunction(item.at, false, false);
    case KeptItem::Kind::Pins:
    {
        std::vector<uint32_t> offsets;
        for (auto &p : pins())
            offsets.push_back(p.offset);
        unpin(offsets);
        return {};
    }
    case KeptItem::Kind::Paint: clearPatches(); return {};
    case KeptItem::Kind::Script: setScript({}); return {};
    case KeptItem::Kind::Chip: chipBack(Target(item.at)); return {};
    }
    return {};
}

void CorruptionSession::setDetectionEnabled(bool enabled)
{
    std::lock_guard lock(mutex);
    detection_enabled = enabled;
    configureGuard();
}

void CorruptionSession::gameLoaded()
{
    std::lock_guard lock(mutex);
    game_loaded = true;
    ahead->cancel(rom);
    game = current_game();
    clear_chips(memory); // the lens of the game before (#88)
    sound_orders().forget();
    watch_sound_orders();
    finder.clear();        // and the search in it (#89)
    effect_probe.stop(); // and what its functions do (#106)
    line_probe.stop();
    lines_asked.clear();
    lines_state = { .looks = lines_state.looks + 1 };
    line_mix.stop();
    surprise_state = { .looks = surprise_state.looks + 1 };
    surprise_changes.clear();
    rotting = {};
    what_probe.stop();
    what_state = { .gallery = what_state.gallery + 1 };
    what_about.reset();
    what_in.clear();
    what_queued.clear();
    what_seen.clear();
    what_picker = WhatIfPicker(random_seed());
    forgetBytes(); // (#114)
    effects_asked = false;
    effects_known.clear();
    effects_wait = 0;
    effects_state = { .looks = effects_state.looks + 1 };
    cast_probe.stop();     // and who was on its screen (#104)
    cast_asked = false;
    cast.clear();
    cast_state = { .looks = cast_state.looks + 1 };
    hand.reset();
    selves_probe.stop();
    selves_state = { .gallery = selves_state.gallery + 1 };
    selves_found.clear();
    mix_probe.stop();
    mix_state = { .gallery = mix_state.gallery + 1 };
    mix_found.clear(), mixed.clear(), mix_from.clear(), mix_then.clear(), mix_seen.clear(), mix_path.clear();
    became.clear();
    note_cpu_places(nullptr); // a first run may have been going (#140)
    for (auto &l : lenses)
    {
        l.probe.stop();
        l.state = { .gallery = l.state.gallery + 1 };
        l.found.clear(), l.picked.clear(), l.seen.clear();
    }
    sound_sets.clear();
    recorder.reset();
    dressed.clear();
    keep_left = false;
    player.stop();
    play_pending.reset();
    pending_try.reset(); // asked for in the game before, as this is
    last_try.reset();
    audition.forget(); // a function of the game before (#95)
    ram_watch.forget();
    back_to_normal = at_normal = stay_here = false;
    live_reset.forget();
    keep_pending = false;
    keep_news.clear();
    rom_name = std::filesystem::path(Memory.ROMFilename).stem().string();
    rom_file = std::filesystem::path(Memory.ROMFilename);
    engine.hold_starts(true);
    engine.set_active(false);
    control = RunControl{};
    moment_on_disk = false;
    has_recipe = false;
    engine.set_recipe({});
    recipe_generation++;
    rules_generation++;
    recipe_path.clear();
    saved_json.clear();
    window_off.clear();
    window_changes.clear();
    guard_dirty = true;
    forgetPaint();
    forgetTry();
    guard.reset();
    instant.drop();
    instant.reset_counts();
    ahead->reset_counts();
    last_crash.clear();
    configureGuard();
    last_backup_time.reset();
    last_backup_hash.reset();
    frames_since_check = 0;
    S9xCorruptFrameHook = &CorruptionSession::frameHook;
    SnesCoreAccess::watch_resets(); // for this ROM's reset code
    rom.set_clock([this] { return engine.current_frame(); });
    rom.game_loaded(SnesCoreAccess::locked_rom()); // still clean: nothing has run yet
    engine.set_locked(rom.locked_mask());
    // Aimed ROM rules pick from everyone's code map, as it is when their run starts.
    engine.set_code_flags([this] {
        code_for_aim = code_map.combined().flags();
        for (auto &f : code_for_aim)
            f &= codeflag::All;
        return std::span<const uint8_t>(code_for_aim);
    });
    // Pointer swaps pick from the jump tables found so far (everyone's), as a run starts.
    engine.set_jump_tables([this] { return jump_tables; });
    engine.set_script_engines([this] { return script_engines; }); // script ops pick from them (#44)
    // The game's own words, for word ops (#133). It takes up to a second, so it's done beside the
    // game; a rule that fires before that waits, so a recipe does the same every time.
    game_words = std::async(std::launch::async, [clean = rom.clean()] {
                     return std::shared_ptr<const GameWords>(std::make_shared<GameWords>(find_words(clean)));
                 }).share();
    engine.set_words([this] { return game_words.get(); });
    engine.set_state_variables([this] { return state_log.variables(); }, &RomTracer::state_in_play); // state jumps (#33)
    engine.set_ram_kinds([this] { return ram_watch.kinds(); }); // rules aimed by behaviour (#96)
    engine.set_functions([this] { return call_log.functions(); }); // what kill ops pick from (#34)
    engine.set_ram_showing([this] { return showingNow(); }); // or by what they do (#114)
    engine.set_showing([this] {                                    // or only those that show something (#107)
        std::vector<uint32_t> entries;
        // Not the first few of a look that goes on: the rule would keep to those.
        for (auto &[entry, e] : effects_known)
            if (!effects_asked && shows_and_goes_on(*e))
                entries.push_back(entry);
        return entries;
    });
    // What rules aimed inside busy functions pick from (#60): the busiest functions' bodies.
    engine.set_busy_code([this] {
        std::vector<InPlay> busy;
        for (auto &f : busiest(call_log.functions(), Engine::kBusiestFunctions))
            busy.push_back({ f.entry, false });
        return guard_mask(busy, bodies, nullptr);
    });
    // What rules aimed at low-risk changes pick from (#77): every known body's low-risk bytes.
    engine.set_low_risk_code([this] { return low_risk_mask(bodies, rom.clean(), code_map.combined().flags(), rom_where); });

    backupNow("load"); // before the first frame runs
    note({}); // the panel's title names the game
    loadCrashMap();
    rom_where = SnesCoreAccess::rom_addresses();
    rom_offsets = SnesCoreAccess::rom_offsets();
    ram_touched = touched_at_start = false;
    loadCodeMap(); // after the reset watch: the tracer goes on top of it
    newRecipeLocked({}); // always a recipe (#74): Untitled until it's saved
}

void CorruptionSession::loadCodeMap(bool same_game)
{
    rom_blame.attach(nullptr, 0); // the map it reads is about to be replaced
    tracer.stop();
    strays.clear();
    if (!same_game)
        write_watch.reset();
    bool unkept = same_game && code_map_root.empty(); // a library was picked mid-game: it gets all of this
    auto learned_map = unkept ? code_map.mine() : CodeMap{};
    auto learned_jumps = unkept ? jump_log.mine() : JumpLog{};
    auto learned_scripts = unkept ? script_log.mine() : ScriptLog{};
    auto learned_states = unkept ? state_log.mine() : StateLog{};
    auto learned_calls = unkept ? call_log.mine() : CallLog{};
    auto learned_names = unkept ? names.mine : NameList{};
    code_map_reload = false;
    code_map_root = library_root;
    if (what_state.looking) // its functions are of the maps before
        whatIfLooked("Stopped: another library is open now.");
    size_t size = memory.size(Target::ROM);
    CodeMaps maps;
    if (!library_root.empty())
        maps = Library(library_root).load_code_maps(game, user_name(), size);
    for (auto &e : maps.errors)
        note("Code map skipped: " + e);
    code_map.reset(size, std::move(maps));
    rom_heat.reset(size);
    JumpLogs jumps;
    if (!library_root.empty())
        jumps = Library(library_root).load_jump_logs(game, user_name(), size);
    for (auto &e : jumps.errors)
        note("Jump log skipped: " + e);
    jump_log.reset(std::move(jumps));
    ScriptLogs scripts;
    if (!library_root.empty())
        scripts = Library(library_root).load_script_logs(game, user_name(), size, romCrc());
    for (auto &e : scripts.errors)
        note("Script log skipped: " + e);
    script_log.reset(std::move(scripts));
    scripts_found_print = ~uint64_t(0);
    StateLogs states;
    if (!library_root.empty())
        states = Library(library_root).load_state_logs(game, user_name(), size, romCrc());
    for (auto &e : states.errors)
        note("State log skipped: " + e);
    state_log.reset(std::move(states));
    CallLogs calls;
    if (!library_root.empty())
        calls = Library(library_root).load_call_logs(game, user_name(), size);
    for (auto &e : calls.errors)
        note("Call log skipped: " + e);
    call_log.reset(std::move(calls));
    if (unkept) // after the resets, so they count as not saved yet
    {
        code_map.mine().merge(learned_map);
        jump_log.mine().merge(learned_jumps);
        script_log.mine().merge(learned_scripts);
        state_log.mine().merge(learned_states);
        call_log.mine().merge(learned_calls);
    }
    auto all = code_map.combined();
    code_coverage = all.coverage();
    code_shown = {};
    jumps_found_print = ~uint64_t(0);
    findJumpTables(all);
    bodies_print = ~uint64_t(0);
    findBodies(all);
    findScriptEngines();
    state_shown = state_marks(state_log.variables(), memory.size(Target::WRAM));
    loadNames();
    loadKnobs();
    names.mine.insert(learned_names.begin(), learned_names.end()); // saved with the next name
    loadTriggers();
    if (!library_root.empty())
        others_seen = Library(library_root).others_stamp(game, user_name());
    if (!tracer.start(code_map.mine(), &jump_log.mine(), &call_log.mine()))
        note("The code map isn't recording (no ROM?)");
    else
    {
        tracer.note_scripts(&script_log.mine(), rom.clean());
        tracer.note_states(&state_log.mine(), rom.clean());
        tracer.learn_states(!ram_touched);
        tracer.watch_writes(write_watch.get());
        rom_blame.attach(code_map.mine().data(), code_map.mine().size());
        if (watching_derails)
            tracer.watch_derails(&derails); // a new tracer: watch again
    }
    // With uses to go by, ROM crashes are learned from them, not from the writes.
    crash_map.learn_rom_by_use(rom_blame.active());
}

void CorruptionSession::saveCodeMap()
{
    if (code_map_root.empty())
        return; // nowhere shared to keep it; it still shows in the viewer
    if (auto err = Library(code_map_root).save_code_map(game, user_name(), code_map.mine()); !err.empty())
        note("Couldn't save the code map: " + err);
    else
        code_map.saved();
}

void CorruptionSession::saveJumpLog()
{
    if (code_map_root.empty())
        return;
    if (auto err = Library(code_map_root).save_jump_log(game, user_name(), jump_log.mine(), memory.size(Target::ROM));
        !err.empty())
        note("Couldn't save the jump log: " + err);
    else
        jump_log.saved();
}

std::optional<uint32_t> CorruptionSession::firstScriptPlace()
{
    std::lock_guard lock(mutex);
    if (script_engines.empty() || script_engines.front().places.empty())
        return std::nullopt;
    return script_engines.front().first;
}

uint32_t CorruptionSession::romCrc() const
{
    return game.crc32.empty() ? 0 : uint32_t(std::stoul(game.crc32, nullptr, 16));
}

void CorruptionSession::saveScriptLog()
{
    if (code_map_root.empty())
        return;
    if (auto err = Library(code_map_root)
                       .save_script_log(game, user_name(), script_log.mine(), memory.size(Target::ROM), romCrc());
        !err.empty())
        note("Couldn't save the script log: " + err);
    else
        script_log.saved();
}

void CorruptionSession::saveStateLog()
{
    if (code_map_root.empty())
        return;
    if (auto err = Library(code_map_root)
                       .save_state_log(game, user_name(), state_log.mine(), memory.size(Target::ROM), romCrc());
        !err.empty())
        note("Couldn't save the state log: " + err);
    else
        state_log.saved();
}

std::vector<uint8_t> CorruptionSession::ramKinds()
{
    std::lock_guard lock(mutex);
    return game_loaded ? ram_watch.kinds() : std::vector<uint8_t>{};
}

std::optional<uint32_t> CorruptionSession::firstStatePlace()
{
    std::lock_guard lock(mutex);
    if (state_log.variables().empty())
        return std::nullopt;
    return state_log.variables().front().places.front().address;
}

// After the frame hook's writes, before the game runs on them.
void CorruptionSession::watchTouched()
{
    ram_touched |= recorded.work_ram_writes() != ram_writes_seen || rom.changed() > 0 || player.playing();
    ram_writes_seen = recorded.work_ram_writes();
    tracer.learn_states(!ram_touched);
}

void CorruptionSession::findScriptEngines()
{
    uint64_t print = script_log.fingerprint();
    if (print == scripts_found_print)
        return;
    scripts_found_print = print;
    script_engines = find_script_engines(script_log.combined());
    script_shown = script_marks(script_engines, memory.size(Target::ROM));
}

void CorruptionSession::saveCallLog()
{
    if (code_map_root.empty())
        return;
    if (auto err = Library(code_map_root).save_call_log(game, user_name(), call_log.mine(), memory.size(Target::ROM));
        !err.empty())
        note("Couldn't save the call log: " + err);
    else
        call_log.saved();
}

void CorruptionSession::findJumpTables(const CodeMap &all)
{
    auto log = jump_log.combined();
    uint64_t print = log.fingerprint() * 0x9E3779B97F4A7C15ULL ^ all.fingerprint();
    if (print == jumps_found_print)
        return;
    jumps_found_print = print;
    jump_tables = find_jump_tables(log, rom.clean(), all.flags(), rom_offsets).tables;
    jump_shown = jump_marks(jump_tables, all.size());
}

void CorruptionSession::loadCrashMap()
{
    CrashMaps maps;
    if (!library_root.empty())
        maps = Library(library_root).load_crash_maps(game, user_name());
    for (auto &e : maps.errors)
        note("Crash map skipped: " + e);
    crash_map.reset(std::move(maps));
    engine.set_hot_mask(crash_map.hot_mask());
}

void CorruptionSession::saveCrashMap()
{
    if (library_root.empty())
        return; // nowhere shared to keep it; it still steers this session
    if (auto err = Library(library_root).save_crash_map(game, user_name(), crash_map.mine()); !err.empty())
        note("Couldn't save the crash map: " + err);
    if (crash_map.saved())
        engine.set_hot_mask(crash_map.hot_mask());
}

void CorruptionSession::gameClosing()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    backupNow("close");
    if (crash_map.unsaved())
        saveCrashMap();
    engine.set_active(false);
    wram_access.stop();
    if (code_map.unsaved())
        saveCodeMap();
    if (jump_log.unsaved())
        saveJumpLog();
    if (script_log.unsaved())
        saveScriptLog();
    if (state_log.unsaved())
        saveStateLog();
    if (call_log.unsaved())
        saveCallLog();
    rom_blame.attach(nullptr, 0);
    tracer.stop(); // before the reset watch goes
    write_watch.reset();
    strays.clear();
    watching_derails = false;
    instant.drop();
    rom.game_closed();
    SnesCoreAccess::unwatch_resets();
    forgetPaint();
    forgetTry();
    clear_chips(memory);
    sound_orders().forget();
    finder.clear();
    recorder.reset();
    player.stop();
    game_loaded = false;
}

void CorruptionSession::setLibraryRoot(const fs::path &root)
{
    std::lock_guard lock(mutex);
    if (game_loaded && crash_map.unsaved())
        saveCrashMap(); // to the old library, before switching
    bool same = library_root == root;
    auto named = library_root.empty() ? names.mine : NameList{};
    library_root = root;
    if (game_loaded && !same) // at once: the next one kept writes the whole file
    {
        moveKnobs();
        loadNames();
        names.mine.insert(named.begin(), named.end());
    }
    if (game_loaded)
    {
        loadCrashMap();
        code_map_reload = true; // the tracer writes into the map while frames run
    }
}

fs::path CorruptionSession::libraryRoot()
{
    std::lock_guard lock(mutex);
    return library_root;
}

Library CorruptionSession::library()
{
    std::lock_guard lock(mutex);
    return Library(library_root);
}

std::vector<std::string> CorruptionSession::loadRecipe(const Recipe &given, const fs::path &path)
{
    std::lock_guard lock(mutex);
    std::vector<std::string> problems;
    if (!game_loaded)
    {
        problems.push_back("load a game first");
        return problems;
    }
    Recipe recipe = given;
    fit_aimed_ranges(recipe.rules, memory.size(Target::ROM)); // a starter for any game, on a smaller one
    for (size_t i = 0; i < recipe.rules.size(); i++)
        if (auto err = validate_rule(recipe.rules[i], memory))
            problems.push_back("rules[" + std::to_string(i) + "] " + recipe.rules[i].name + ": " + *err);
    if (!problems.empty())
        return problems;

    if (recipe.new_seed)
        recipe.seed = random_seed(); // loaded while corrupting: that is a start too
    bool was_active = engine.active();
    dressBefore();
    engine.set_recipe(recipe);
    engine.set_active(was_active);
    live_reset.forget();
    has_recipe = true;
    untitled = false;
    recipe_generation++;
    rules_generation++;
    looksOver();
    sounds_over = true;
    recipe_path = path;
    saved_json = path.empty() ? std::string() : recipeJson(recipe);
    guard.reset();
    instant.drop();
    forgetPaint(); // another recipe: its paint history isn't this one's
    instant.reset_counts();
    ahead->reset_counts();
    last_crash.clear();
    configureGuard();
    window_off.clear();
    window_changes.clear();
    guard_dirty = true;
    note({}); // the recipe list shows it; only a saved moment has more to say

    // Its saved moment: jump there and start, if the switch is on and it's this ROM.
    control.forget_anchor();
    moment_on_disk = false;
    if (saved_moments && !recipe.anchor_state.empty() && !path.empty())
    {
        std::string error;
        if (!recipe.game.sha256.empty() && recipe.game.sha256 != game.sha256)
            note("Its saved moment is from another version of this ROM, so it starts here");
        else if (auto state = load_anchor(path.parent_path() / recipe.anchor_state, error))
        {
            control.request_start_from(std::move(*state));
            engine.set_active(true, random_seed());
            player.stop(); // as when corruption is turned on: a kept moment playing ends here
            play_pending.reset();
            note("Starting from its saved moment");
        }
        else
            note("Its saved moment didn't load, so it starts here", "Its saved moment didn't load (" + error +
                 "), so it starts here");
    }
    return problems;
}

void CorruptionSession::watchMemory(Target target)
{
    std::lock_guard lock(mutex);
    if (!watch.watching() || watch.target() != target)
    {
        watch.watch(target, game_loaded ? memory.size(target) : 0);
        if (game_loaded)
            lookNow(); // the bytes now, not at the next frame: a paused game has none coming
    }
}

void CorruptionSession::stopWatching()
{
    std::lock_guard lock(mutex);
    watch.stop();
}

void CorruptionSession::clearHits()
{
    std::lock_guard lock(mutex);
    watch.clear_hits();
}

MemorySnapshot CorruptionSession::memorySnapshot()
{
    std::lock_guard lock(mutex);
    auto snap = watch.snapshot();
    snap.danger = crash_map.danger(snap.target, snap.bytes.size());
    snap.crash_blocks = crash_map.counts_per_block(snap.target, snap.bytes.size());
    snap.hot_blocks = crash_map.hot_per_block(snap.target, snap.bytes.size());
    if (snap.target == Target::WRAM)
    {
        snap.state_variables = state_log.variables();
        snap.states = state_shown;
        snap.effects = byte_effects;
        snap.rom_where = rom_where; // for where their jumps are
    }
    if (snap.target == Target::ROM)
    {
        snap.code = code_shown;
        snap.rom_where = rom_where;
        snap.jump_tables = jump_tables;
        snap.jumps = jump_shown;
        snap.script_engines = script_engines;
        snap.scripts = script_shown;
        snap.live = rom_heat.levels();
        snap.functions = function_shown;
        snap.function_list = function_list;
        if (game_loaded)
            for (uint32_t o : rom_blame.changed_offsets())
            {
                auto *use = rom_blame.use(o);
                snap.rom_changes.push_back({ o, rom.clean()[o], use ? use->frames_used : 0 });
            }
        std::sort(snap.rom_changes.begin(), snap.rom_changes.end(),
                  [](const RomChange &a, const RomChange &b) { return a.offset < b.offset; });
        // The paint draft (#66), shown as it would be, and marked.
        for (auto [o, v] : paint_history.draft())
            if (o < snap.bytes.size())
            {
                snap.bytes[o] = v;
                snap.draft.push_back(o);
            }
        // Drafted erasing: the clean byte, as Apply will leave it.
        for (auto o : paint_history.erasing())
            if (o < snap.bytes.size() && o < rom.clean().size())
            {
                snap.bytes[o] = rom.clean()[o];
                snap.draft.push_back(o);
            }
        std::sort(snap.draft.begin(), snap.draft.end());
    }
    return snap;
}

namespace
{
std::vector<uint8_t> read_all(MemoryAccess &memory, Target t)
{
    std::vector<uint8_t> bytes(memory.size(t));
    for (uint32_t i = 0; i < bytes.size(); i++)
        bytes[i] = memory.read(t, i);
    return bytes;
}
} // namespace

std::vector<CopyRun> CorruptionSession::findCopies(Target of)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    return find_copies(read_all(memory, Target::WRAM), read_all(memory, of));
}

std::vector<uint8_t> CorruptionSession::palette()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    return read_all(memory, Target::CGRAM);
}

std::vector<MapArea> CorruptionSession::memoryMap(Target target)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    auto map = fixed_map(target, memory.size(target));
    std::vector<MapArea> live; // right after a switch it can still hold the last target's areas
    for (auto &area : live_map)
        if (area.range.target == target)
            live.push_back(area);
    return merge_maps(std::move(map), live);
}

Regions CorruptionSession::regions()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    std::vector<std::string> errors;
    return Library(library_root).load_regions(game, errors);
}

std::vector<AreaRow> CorruptionSession::areaRows(Target target)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    Regions shared;
    if (!library_root.empty())
    {
        std::vector<std::string> errors;
        shared = Library(library_root).load_regions(game, errors);
    }
    return area_rows(has_recipe ? engine.recipe() : Recipe{}, shared, target, memory.size(target));
}

std::string CorruptionSession::freeAreaName()
{
    std::lock_guard lock(mutex);
    Regions shared;
    if (game_loaded && !library_root.empty())
    {
        std::vector<std::string> errors;
        shared = Library(library_root).load_regions(game, errors);
    }
    return free_area_name(has_recipe ? engine.recipe() : Recipe{}, shared);
}

std::string CorruptionSession::saveArea(const RecipeArea &area)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "load a game first";
    if (!has_recipe)
        newRecipeLocked({});
    if (auto err = check_area(engine.recipe(), area, memory))
        return *err;
    engine.put_area(area);
    rules_generation++;
    return {};
}

std::string CorruptionSession::renameArea(const std::string &from, const std::string &to)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || !find_area(engine.recipe(), from))
        return "there's no area called '" + from + "' in this recipe";
    if (from == to)
        return {};
    if (find_area(engine.recipe(), to))
        return "there's already an area called '" + to + "'";
    if (auto err = check_area(engine.recipe(), { to, find_area(engine.recipe(), from)->where }, memory))
        return *err;
    engine.rename_area(from, to);
    rules_generation++;
    return {};
}

std::string CorruptionSession::moveRule(size_t from, size_t to)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || from >= engine.recipe().rules.size())
        return "no such rule";
    engine.move_rule(from, to);
    rules_generation++;
    return {};
}

std::string CorruptionSession::moveArea(const std::string &name, size_t to)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || !find_area(engine.recipe(), name))
        return "there's no area called '" + name + "' in this recipe";
    engine.move_area(name, to);
    rules_generation++;
    return {};
}

std::string CorruptionSession::deleteArea(const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || !find_area(engine.recipe(), name))
        return "there's no area called '" + name + "' in this recipe";
    engine.remove_area(name);
    rules_generation++;
    return {};
}

std::string CorruptionSession::nameRulesPlace(const std::vector<size_t> &rules, const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || rules.empty())
        return "no such rule";
    auto &all = engine.recipe().rules;
    for (auto i : rules)
        if (i >= all.size() || !place_of(all[i]).same_place(place_of(all[rules[0]])))
            return "those rules aren't in one place";
    if (find_area(engine.recipe(), name))
        return "there's already an area called '" + name + "'";
    RecipeArea area{ name, place_of(all[rules[0]]) };
    if (auto err = check_area(engine.recipe(), area, memory))
        return *err;
    engine.put_area(area);
    for (auto i : rules)
        engine.set_rule_area(i, name);
    rules_generation++;
    return {};
}

std::string CorruptionSession::keepArea(const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    auto *area = has_recipe ? find_area(engine.recipe(), name) : nullptr;
    if (!area)
        return "there's no area called '" + name + "' in this recipe";
    Library library(library_root);
    std::vector<std::string> errors;
    if (library.load_regions(game, errors).count(name))
        return "this game already has an area called '" + name + "': rename one of them first";
    if (auto err = library.set_region(game, name, area->where); !err.empty())
        return err;
    engine.area_to_region(name);
    rules_generation++;
    note("Kept " + name + " for this game: every recipe can use it");
    return {};
}

std::string CorruptionSession::removePaintIn(const Region &where)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return "nothing is painted";
    auto offsets = painted_offsets_in(engine.recipe().patches, where);
    if (offsets.empty())
        return "nothing is painted there";
    forgetPaint(); // its undo would put the patches back
    engine.remove_patches(where.target, offsets);
    rules_generation++;
    return {};
}

std::string CorruptionSession::removeLoosePaint(Target target)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return "nothing is painted";
    Regions shared;
    if (game_loaded && !library_root.empty())
    {
        std::vector<std::string> errors;
        shared = Library(library_root).load_regions(game, errors);
    }
    auto offsets = loose_paint(engine.recipe(), shared, target);
    if (offsets.empty())
        return "nothing is painted outside the areas";
    forgetPaint();
    engine.remove_patches(target, offsets);
    rules_generation++;
    return {};
}

std::vector<RecipeArea> CorruptionSession::recipeAreas()
{
    std::lock_guard lock(mutex);
    return has_recipe ? engine.recipe().areas : std::vector<RecipeArea>{};
}

std::string CorruptionSession::saveRegion(const std::string &name, const Region &where)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    Library library(library_root);
    loadTriggers();
    if (auto err = check_library_area(engine.recipe(), engine.game_triggers(), name, where, memory))
        return *err;
    if (auto err = library.set_region(game, name, where); !err.empty())
        return err;
    engine.move_region(name, where); // the running recipe follows; the others get it when they're loaded
    loadTriggers();
    rules_generation++;
    if (!recipe_path.empty())
        recipesRewritten(library, { recipe_path }); // its file now means the new place too
    note("Named " + name + ". Recipes using it get its range when they're loaded.");
    return {};
}

std::string CorruptionSession::renameRegion(const std::string &from, const std::string &to)
{
    std::lock_guard lock(mutex);
    return changeRegion(from, to);
}

std::string CorruptionSession::deleteRegion(const std::string &name)
{
    std::lock_guard lock(mutex);
    return changeRegion(name, {});
}

std::vector<std::string> CorruptionSession::regionUsers(const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return {};
    return Library(library_root).recipes_using_region(game, name);
}

// Rename (or, with an empty `to`, delete) a region in the library, and let the running
// recipe follow. If its file was rewritten, the file is what Save compares against now.
std::string CorruptionSession::changeRegion(const std::string &from, const std::string &to)
{
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    Library library(library_root);
    auto change = to.empty() ? library.delete_region(game, from) : library.rename_region(game, from, to);
    if (!change.error.empty())
        return change.error;
    engine.rename_region(from, to);
    rules_generation++;
    recipesRewritten(library, change.recipes);
    note((to.empty() ? "Deleted region " + from : "Renamed " + from + " to " + to) + ", updating " +
         std::to_string(change.recipes.size()) + " recipe(s)");
    return {};
}

// Files the library rewrote for a rename. If the running recipe's is one, that is what Save
// compares against now.
void CorruptionSession::recipesRewritten(const Library &library, const std::vector<fs::path> &files)
{
    if (std::find(files.begin(), files.end(), recipe_path) == files.end())
        return;
    std::ifstream in(recipe_path, std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    std::vector<std::string> region_errors;
    if (auto parsed = parse_recipe(text.str(), library.load_regions(game, region_errors)); parsed.recipe)
        saved_json = recipeJson(*parsed.recipe);
}

void CorruptionSession::setSavedMoments(bool on)
{
    std::lock_guard lock(mutex);
    saved_moments = on;
}

// The current run began from a state that isn't the recipe's moment on disk.
bool CorruptionSession::newMoment() const
{
    return saved_moments && control.has_anchor() && !moment_on_disk && !engine.waiting();
}

std::string CorruptionSession::writeMoment(Recipe &recipe, const fs::path &path)
{
    if (!newMoment())
        return {};
    auto moment = anchor_path(path);
    if (auto err = save_anchor(moment, control.anchor()); !err.empty())
        return err;
    recipe.anchor_state = moment.filename().string();
    engine.set_anchor_state(recipe.anchor_state);
    moment_on_disk = true;
    return {};
}

// What Save writes. A recipe without a game (an example, a new one) gets the loaded game's.
std::string CorruptionSession::recipeJson(Recipe recipe) const
{
    if (recipe.game.sha256.empty())
        recipe.game = game;
    return write_recipe(recipe);
}

void CorruptionSession::newRecipe(const std::string &name)
{
    std::lock_guard lock(mutex);
    forgetPaint();
    newRecipeLocked(name);
}

bool CorruptionSession::blankLocked() const
{
    if (!has_recipe || !untitled)
        return false;
    auto &r = engine.recipe();
    return r.rules.empty() && r.patches.empty() && r.pins.empty() && r.switches.empty() && r.protects.empty() &&
           r.changes.empty() && r.areas.empty() && r.script.empty() && r.reset_on.empty() && r.sounds.empty();
}

void CorruptionSession::newRecipeLocked(const std::string &name)
{
    if (!game_loaded)
        return;
    Recipe recipe;
    recipe.name = name.empty() ? kUntitled : name;
    recipe.game = game;
    recipe.seed = random_seed();
    bool was_active = engine.active();
    dressBefore();
    engine.set_recipe(recipe);
    engine.set_active(was_active);
    control.forget_anchor();
    moment_on_disk = false;
    has_recipe = true;
    recipe_generation++;
    rules_generation++;
    looksOver();
    sounds_over = true;
    recipe_path.clear();
    untitled = name.empty();
    // An Untitled recipe isn't edited until something is in it; a named new one is.
    saved_json = untitled ? recipeJson(recipe) : std::string();
    window_off.clear();
    window_changes.clear();
    guard_dirty = true;
    guard.reset();
    instant.drop();
    instant.reset_counts();
    ahead->reset_counts();
    last_crash.clear();
    configureGuard();
    if (!untitled)
        note("New recipe: " + name);
}

std::string CorruptionSession::replaceRule(size_t index, const Rule &rule)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || index >= engine.recipe().rules.size())
        return "no such rule";
    if (auto err = validate_rule(rule, memory))
        return *err;
    engine.replace_rule(index, rule);
    rules_generation++;
    note("Changed rule " + rule.name);
    return {};
}

std::string CorruptionSession::addRule(const Rule &rule)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return "load or start a recipe first";
    if (auto err = validate_rule(rule, memory))
        return *err;
    engine.add_rule(rule);
    rules_generation++;
    note("Added rule " + rule.name);
    return {};
}

std::string CorruptionSession::removeRule(size_t index)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || index >= engine.recipe().rules.size())
        return "no such rule";
    std::string name = engine.recipe().rules[index].name;
    engine.remove_rule(index);
    rules_generation++;
    note("Removed rule " + name);
    return {};
}

void CorruptionSession::setActive(bool active)
{
    std::lock_guard lock(mutex);
    if (active && !engine.active())
        dressBefore(); // it may start with another seed
    engine.set_active(active && has_recipe && game_loaded && !blankLocked(), random_seed());
    if (engine.active())
    {
        player.stop(); // corrupting again: the playback of a kept moment ends where it is
        play_pending.reset(); // ...and one that hasn't begun doesn't
    }
}

bool CorruptionSession::toggleActive()
{
    std::lock_guard lock(mutex);
    bool on = !engine.active() && has_recipe && game_loaded && !blankLocked();
    if (on)
        dressBefore();
    engine.set_active(on, random_seed());
    if (on)
    {
        player.stop();
        play_pending.reset();
    }
    if (!has_recipe)
        note("No recipe loaded");
    else if (!engine.active() && blankLocked())
        note("Nothing in this recipe yet: pick one, or add a rule");
    return on;
}

uint64_t CorruptionSession::reroll()
{
    std::lock_guard lock(mutex);
    uint64_t seed = random_seed();
    dressBefore();
    engine.reroll(seed);
    return seed;
}

void CorruptionSession::setNewSeed(bool on)
{
    std::lock_guard lock(mutex);
    if (has_recipe)
        engine.set_new_seed(on);
}

void CorruptionSession::setSeed(uint64_t seed)
{
    std::lock_guard lock(mutex);
    dressBefore();
    engine.set_new_seed(false); // this one is wanted, also at the next start
    engine.reroll(seed);
}

void CorruptionSession::pressHotkey(int n)
{
    std::lock_guard lock(mutex);
    engine.press_hotkey(n);
}

void CorruptionSession::setRuleEnabled(size_t index, bool enabled)
{
    std::lock_guard lock(mutex);
    engine.set_rule_enabled(index, enabled);
}

void CorruptionSession::setRuleIntensity(size_t index, double intensity)
{
    std::lock_guard lock(mutex);
    engine.set_rule_intensity(index, std::clamp(intensity, 0.0, 1.0));
}

void CorruptionSession::setIntensity(double intensity)
{
    std::lock_guard lock(mutex);
    engine.set_intensity(intensity);
}

std::string CorruptionSession::setStrengthMap(size_t index, const std::vector<StrengthMapEntry> &map, int reset)
{
    std::lock_guard lock(mutex);
    if (!has_recipe || index >= engine.recipe().rules.size())
        return "no such rule";
    if (auto err = validate_strength_map(map))
        return *err;
    if (reset < -1 || reset > 100)
        return "the base strength on reset must be 0 to 100";
    engine.set_rule_strength_map(index, map);
    engine.set_rule_strength_reset(index, reset);
    rules_generation++;
    return {};
}

void CorruptionSession::setKeyHeld(const std::string &key, bool down)
{
    std::lock_guard lock(mutex);
    if (down)
        held_keys.insert(key);
    else
        held_keys.erase(key);
}

std::string CorruptionSession::setResetInputs(const std::vector<MapInput> &inputs)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return "no recipe";
    if (auto err = validate_inputs(inputs))
        return *err;
    engine.set_reset_on(inputs);
    return {};
}

double CorruptionSession::stepIntensity(double delta)
{
    std::lock_guard lock(mutex);
    // Snap to the 10 % grid, so steps from a slider value like 37 % land on round numbers.
    double next = std::round((engine.recipe().intensity + delta) * 10.0) / 10.0;
    engine.set_intensity(next);
    return engine.recipe().intensity;
}

std::string CorruptionSession::shareRecipe(const fs::path &path)
{
    std::string text;
    {
        std::lock_guard lock(mutex);
        if (!has_recipe)
            return "no recipe loaded";
        // The moment this run started from (the saved one, if it started there).
        std::optional<std::vector<uint8_t>> moment;
        if (control.has_anchor())
            moment = control.anchor();
        else if (!engine.recipe().anchor_state.empty() && !recipe_path.empty())
        {
            std::string error;
            moment = load_anchor(recipe_path.parent_path() / engine.recipe().anchor_state, error);
        }
        Recipe recipe = engine.recipe();
        recipe.game = game;
        loadTriggers(); // as they are in the game's folder now
        text = write_shared(recipe, moment ? &*moment : nullptr, engine.game_triggers());
    }
    std::ofstream out(path, std::ios::binary);
    out << text;
    return out ? std::string() : "couldn't write " + path.string();
}

std::string CorruptionSession::importRecipe(const fs::path &path, std::string &name, TriggerImport &triggers)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return "couldn't read " + path.string();
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    auto shared = read_shared(text, error);
    if (!shared)
        return error;
    fs::path saved;
    {
        std::lock_guard lock(mutex);
        if (!game_loaded)
            return "load a game first";
        if (library_root.empty())
            return "choose a library folder first";
        Library library(library_root);
        Recipe recipe = shared->recipe;
        // Its triggers first (UX-26): if they can't go in, nothing of it does.
        triggers = library.import_triggers(game, shared->triggers, recipe);
        if (!triggers.error.empty())
            return triggers.error;
        loadTriggers();
        // A free name, so an import never replaces a recipe of yours.
        auto dir = library.game_dir(game) / "recipes";
        std::string base = recipe.name.empty() ? "Shared" : recipe.name;
        recipe.name = base;
        for (int n = 2; fs::exists(dir / (recipe_file_stem(recipe.name) + ".json")); n++)
            recipe.name = base + " " + std::to_string(n);
        if (shared->moment)
        {
            auto moment = anchor_path(dir / (recipe_file_stem(recipe.name) + ".json"));
            std::error_code ec; // can't be made: saving the recipe says so
            fs::create_directories(dir, ec);
            if (save_anchor(moment, *shared->moment).empty())
                recipe.anchor_state = moment.filename().string();
        }
        auto result = library.save_recipe(game, recipe);
        if (!result.error.empty())
            return result.error;
        saved = result.path;
        name = recipe.name;
        shared->recipe = recipe;
    }
    auto problems = loadRecipe(shared->recipe, saved);
    return problems.empty() ? std::string() : "imported, but it doesn't fit this game: " + problems[0];
}

SaveResult CorruptionSession::saveRecipeAs(const std::string &name, const std::string &notes)
{
    std::lock_guard lock(mutex);
    SaveResult result;
    if (library_root.empty())
    {
        result.error = "choose a library folder first";
        return result;
    }
    if (!has_recipe)
    {
        result.error = "no recipe loaded";
        return result;
    }
    Recipe recipe = engine.recipe();
    recipe.name = name;
    recipe.notes = notes;
    recipe.game = game;
    Library library(library_root);
    auto planned = library.game_dir(game) / "recipes" / (recipe_file_stem(name) + ".json");
    if (newMoment())
    {
        if (auto err = writeMoment(recipe, planned); !err.empty())
            note("Saved without its moment: " + err);
    }
    else if (!recipe.anchor_state.empty() && planned != recipe_path && !recipe_path.empty())
    {
        // The run started from the old file's moment: give the copy its own.
        auto copy = anchor_path(planned);
        std::error_code ec;
        std::filesystem::copy_file(recipe_path.parent_path() / recipe.anchor_state, copy,
                                   std::filesystem::copy_options::overwrite_existing, ec);
        recipe.anchor_state = ec ? std::string() : copy.filename().string();
        engine.set_anchor_state(recipe.anchor_state);
    }
    result = library.save_recipe(game, recipe);
    if (result.error.empty())
    {
        engine.set_info(name, notes);
        engine.set_game(game); // the file says this game now (it may have come from another version)
        recipe_path = result.path;
        untitled = false;
        saved_json = recipeJson(recipe);
        if (surprise_recipe == recipe_generation)
            surprise_recipe++; // the same recipe still (#109)
        if (what_recipe == recipe_generation)
            what_recipe++;
        recipe_generation++; // the dock re-reads the name and path
        note("Saved " + result.path.filename().string());
    }
    return result;
}

SaveResult CorruptionSession::save()
{
    std::lock_guard lock(mutex);
    SaveResult result;
    if (!has_recipe)
        result.error = "no recipe loaded";
    else if (recipe_path.empty())
        result.error = "this recipe has no file yet: use Save As";
    if (!result.error.empty())
        return result;

    // Someone else's change to the file since it was opened (a shared library syncing while you
    // play) isn't written over.
    if (std::ifstream in(recipe_path, std::ios::binary); in)
    {
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<std::string> region_errors;
        auto there = parse_recipe(text, Library(library_root).load_regions(game, region_errors)).recipe;
        if (there)
            fit_aimed_ranges(there->rules, memory.size(Target::ROM)); // as when it was opened
        if (text != saved_json && (!there || recipeJson(*there) != saved_json))
        {
            result.error = recipe_path.filename().string() + " has changed since you opened it. Save As under another "
                           "name keeps both; opening it again takes the other one.";
            return result;
        }
    }

    Recipe recipe = engine.recipe();
    if (auto err = writeMoment(recipe, recipe_path); !err.empty())
        note("Saved without its moment: " + err);
    auto json = recipeJson(recipe);
    result.path = recipe_path;
    result.error = write_file_atomic(recipe_path, json);
    if (result.error.empty())
    {
        saved_json = json;
        note("Saved " + recipe_path.filename().string());
    }
    return result;
}

fs::path CorruptionSession::backupDirLocked() const
{
    // In the library when there is one (git-ignored there), otherwise next to the config.
    if (!library_root.empty())
        return Library(library_root).backup_dir(game);
    return fs::path(EmuConfig::findConfigDir()) / "corruption-save-backups" / game_folder_name(game.title, game.sha256);
}

fs::path CorruptionSession::backupDir()
{
    std::lock_guard lock(mutex);
    return backupDirLocked();
}

std::vector<BackupInfo> CorruptionSession::backups()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    return list_backups(backupDirLocked());
}

std::string CorruptionSession::restoreBackup(const fs::path &path)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    std::vector<uint8_t> bytes;
    if (!read_backup(path, bytes))
        return "couldn't read " + path.string();
    size_t size = memory.size(Target::SRAM);
    if (bytes.size() != size)
        return "backup is " + std::to_string(bytes.size()) + " bytes but this game's save RAM is " + std::to_string(size);

    backupNow("before-restore"); // so a restore can itself be undone
    engine.set_active(false);
    guard.reset();
    instant.drop();
    memcpy(Memory.SRAM, bytes.data(), size);
    Memory.SaveSRAM(S9xGetFilename(".srm", SRAM_DIR).c_str()); // the .srm on disk too, right away
    last_backup_hash = sram_hash(bytes.data(), size);
    note("Restored " + path.filename().string());
    return {};
}

CorruptionSession::Status CorruptionSession::status()
{
    std::lock_guard lock(mutex);
    Status s;
    s.game_loaded = game_loaded;
    s.game = game;
    s.engine = engine.status();
    s.has_recipe = has_recipe;
    s.rules = engine.recipe().rules;
    s.notes = engine.recipe().notes;
    s.missing_triggers = game_loaded ? engine.missing_triggers() : std::vector<std::string>{};
    s.recipe_generation = recipe_generation;
    s.rules_generation = rules_generation;
    s.intensity = engine.recipe().intensity;
    s.starting = engine.waiting();
    s.has_moment = !engine.recipe().anchor_state.empty();
    s.moment_pending = control.start_from_pending();
    s.new_moment = has_recipe && newMoment();
    s.saved_moments = saved_moments;
    s.recipe_path = recipe_path;
    s.edited = has_recipe && recipeJson(engine.recipe()) != saved_json;
    s.untitled = has_recipe && untitled;
    s.blank = blankLocked();
    if (game_loaded)
    {
        for (auto t : kAllTargets)
            s.sizes[size_t(t)] = memory.size(t);
        s.rom_changed = rom.changed();
        s.can_go_back = control.has_anchor() || rom.changed() > 0;
        s.back_to_normal = at_normal && !engine.active();
        s.normal_here = s.back_to_normal && stay_here;
        s.rom_used = rom_blame.used();
        s.rom_size = memory.size(Target::ROM);
        s.survivors = rom_blame.survivor_count(kSurvivorFrames);
        for (auto &f : call_log.functions())
        {
            s.functions++;
            bool off = f.entry < rom.clean().size() &&
                       function_off(f.type, memory.read(Target::ROM, f.entry), rom.clean()[f.entry]);
            s.functions_off += engine.queued_state(f.entry, off).value_or(off); // as Functions shows it (#72)
        }
        s.functions_guarded = in_play.size();
        s.library_generation = library_generation;
        s.guarded_bytes = engine.guarded_mask().count(Target::ROM);
        s.instant_reverts = instant.total();
        s.tested_first = ahead->tested();
        s.tested_rerolled = ahead->rerolled();
        s.tested_skipped = ahead->skipped();
        s.held_first = engine.held().size();
        s.instant_revert = instant.is_enabled();
        s.pins = engine.recipe().pins.size();
        s.patched = patched_bytes(engine.recipe().patches);
        s.sound_set = chip_settings_kept(engine.recipe().patches, Target::SOUND);
        ButtonState bs;
        bs.function_name = [this](uint32_t entry) -> std::string {
            if (auto n = names.mine.find(entry); n != names.mine.end())
                return n->second;
            if (auto o = names.others.find(entry); o != names.others.end() && !o->second.empty())
                return o->second.front().name;
            return {};
        };
        bs.switch_off = [this](const Switch &sw) { return switch_off(sw, memory); };
        bs.change_on = [this](const Change &c) { return corrupt::change_on(c, memory); };
        s.buttons = recipe_buttons(engine.recipe(), bs);
        s.kept = recipe_kept(engine.recipe(), bs);
    }
    s.rom_at_start = rom_at_start(engine.recipe());
    s.reset_at_start = engine.recipe().reset_at_start;
    s.new_seed = engine.recipe().new_seed;
    s.reset_on = engine.recipe().reset_on;
    s.script = !engine.recipe().script.empty();
    s.script_triggers = engine.trigger_script().own_triggers();
    s.policy = guard.get_policy();
    s.policy_overridden = policy_override.has_value();
    s.detection_enabled = detection_enabled;
    s.test_first_enabled = test_first_enabled;
    s.test_first_seconds = engine.recipe().test_first.value_or(kTestFirstSeconds);
    s.instant_enabled = instant_enabled;
    s.crashes = guard.total_crashes();
    s.last_crash = last_crash;
    s.rule_crashes = guard.rule_crashes(engine);
    s.hot_blocks = crash_map.hot_blocks();
    s.code = code_coverage;
    s.jump_tables = jump_tables.size();
    for (auto &t : jump_tables)
        s.jump_swappable += t.swappable();
    s.script_engines = script_engines.size();
    for (auto &e : script_engines)
    {
        auto site = rom_where.cpu_address(e.site);
        char where[16];
        std::snprintf(where, sizeof where, "$%02X:%04X", site ? (*site >> 16) & 0xFF : 0, site ? *site & 0xFFFF : 0);
        size_t usable = 0;
        for (auto &[v, c] : e.commands)
            usable += c.usable();
        s.script_choices.push_back({ e.site, std::string(where) + ": " + std::to_string(e.commands.size()) +
                                                 " commands, " + std::to_string(usable) + " to swap" });
        s.script_commands += e.commands.size();
        for (auto &[v, c] : e.commands)
            s.script_usable += c.usable();
        s.script_places += e.usable_places().size();
    }
    if (game_words.valid() && game_words.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        s.words = about_words(*game_words.get());
    s.state_variables = state_log.variables().size();
    std::map<uint32_t, std::pair<size_t, size_t>> state_sites; // jump -> places, states
    for (auto &v : state_log.variables())
    {
        auto &[places, states] = state_sites[v.site];
        places += v.places.size();
        states = std::max(states, v.values.size());
        s.state_places += v.places.size();
    }
    for (auto &v : state_log.variables()) // busiest first
        if (auto at = state_sites.find(v.site); at != state_sites.end())
        {
            auto [places, states] = at->second;
            state_sites.erase(at);
            char where[32];
            auto site = rom_where.cpu_address(v.site);
            std::snprintf(where, sizeof where, "$%02X:%04X", site ? (*site >> 16) & 0xFF : 0, site ? *site & 0xFFFF : 0);
            s.state_choices.push_back({ v.site, std::string(where) + ": " + std::to_string(places) +
                                                    (places == 1 ? " place, " : " places, ") + std::to_string(states) + " states" });
        }
    s.message = message;
    s.message_detail = message_detail;
    s.rom_name = rom_name;
    s.rom_file = rom_file;
    s.keep_seconds = recorder.frames_to_keep() / 60.0;
    s.keep_pending = keep_pending || keep_left;
    if (leftStands())
    {
        s.left_seconds = recorder.left()->moment.seconds();
        s.left_why = recorder.left()->why;
        s.left_recipe = recorder.left()->moment.recipe_name;
    }
    s.keeps = keeps_made;
    s.keep_news = keep_news;
    s.keep_exact = keep_exact;
    s.finding = finder.started();
    s.find_left = finder.left();
    s.takeovers = takeovers;
    s.moments_over = moments_over;
    s.moments_failed = moments_failed;
    s.moment_playing = player.playing() || play_pending.has_value();
    s.moment_at = player.frame() / 60.0;
    s.moment_seconds = (play_pending ? play_pending->frames.size() : player.frames()) / 60.0;
    s.moment_name = play_pending ? play_pending->name : player.current().name;
    return s;
}

void CorruptionSession::backToNormal(bool stay)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    back_to_normal = true;
    stay_here = stay;
}

void CorruptionSession::resetRule(size_t index)
{
    std::lock_guard lock(mutex);
    if (game_loaded && index < engine.recipe().rules.size())
        live_reset.ask(engine.rule_id(index));
}

void CorruptionSession::resetAndContinue()
{
    std::lock_guard lock(mutex);
    if (game_loaded && engine.active())
        live_reset.ask_all();
}

void CorruptionSession::resetNow()
{
    if (player.playing())
        return; // a kept moment: its changes are the moment's
    auto done = live_reset.between_frames(engine, rom);
    if (!done.any)
        return;
    if (done.all)
    {
        sound_sets.clear(); // the sliders on the Sound page went back too
        guard_dirty = true; // functions switched off are on again
    }
    if (done.again || (!done.input.empty() && !done.bytes))
        return; // the guard has just said why; or a level loaded and there was nothing to put back
    auto bytes = std::to_string(done.bytes) + (done.bytes == 1 ? " byte" : " bytes");
    if (done.all)
        note("Back to normal, and corrupting on",
             (done.input.empty() ? "" : done.input + ": ") + bytes + " went back; the rules go on from here");
    else if (done.bytes)
        note("\"" + done.rule + "\" is back to normal", bytes + " it changed went back; the rule goes on from here");
    else
        note("\"" + done.rule + "\" had nothing to put back",
             "It hasn't changed anything, or the game has written over it since");
}

void CorruptionSession::restoreCleanRom()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    rom.restore_clean();
    engine.forget_rom_changes();
    note("The ROM is clean again");
}

std::vector<uint8_t> CorruptionSession::readMemory(Target t, uint32_t offset, uint32_t length)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return {};
    size_t size = memory.size(t);
    if (offset >= size)
        return {};
    std::vector<uint8_t> out(std::min<size_t>(length, size - offset));
    for (size_t i = 0; i < out.size(); i++) // most memories aren't in one piece (CoreMemory::data)
        out[i] = memory.read(t, offset + uint32_t(i));
    return out;
}

// Find a value (#89). Work RAM is read as it is now, like the Memory page's view of it.
namespace
{
std::span<const uint8_t> work_ram(const CoreMemory &memory)
{
    const uint8_t *data = memory.data(Target::WRAM);
    return data ? std::span<const uint8_t>(data, memory.size(Target::WRAM)) : std::span<const uint8_t>();
}
} // namespace

FindState CorruptionSession::findState(size_t max_hits)
{
    std::lock_guard lock(mutex);
    FindState f;
    f.started = finder.started();
    f.width = finder.width();
    f.left = finder.left();
    f.answers = finder.answers();
    f.last = finder.last_answer();
    if (game_loaded)
        f.hits = finder.hits(work_ram(memory), max_hits);
    f.steering = steering;
    f.steer_news = steer_news;
    f.steer_failed = steer_failed;
    return f;
}

std::string CorruptionSession::findStart(int width)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    finder.start(work_ram(memory), width);
    steer_news.clear();
    return {};
}

std::string CorruptionSession::findAnswer(ValueTest test, uint32_t number, int width)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (!finder.started())
    {
        if (test != ValueTest::Is)
            return "Press Start first: there is nothing to compare with yet";
        finder.start(work_ram(memory), width);
    }
    if (number > finder.max_value())
        return "One byte holds 0 to 255. Start over with two bytes for a bigger number.";
    finder.answer(test, work_ram(memory), number);
    steer_news.clear();
    return {};
}

std::string CorruptionSession::findSteered(SteerAxis axis, int width)
{
    {
        std::lock_guard lock(mutex);
        if (!game_loaded)
            return "No game loaded";
        if (steering)
            return {};
        if (finder.started() && finder.bits())
            return "This search is for a flag. Start over with a number.";
        steering = true;
        steer_news.clear();
    }
    if (on_emulation)
        on_emulation([this, axis, width] { steer(axis, width); });
    else
        steer(axis, width);
    return {};
}

void CorruptionSession::steer(SteerAxis axis, int width)
{
    FrameGate::Frame frame(gate); // it plays frames: the window's thread waits as for any other
    std::lock_guard lock(mutex);
    steering = false;
    if (!game_loaded || (finder.started() && finder.bits()))
        return;
    if (checking || running_ahead)
    {
        steer_failed = true;
        steer_news = "The game was busy with something unseen just then. Press it again.";
        return;
    }
    SteerResult r;
    aside([&] {
        r = SteerProbe().press(access, { Memory.RAM, memory.size(Target::WRAM) },
                               { code_map.mine().data(), code_map.mine().size() });
    });
    ram_watch.skip();
    std::vector<Steered> found;
    for (auto &s : r.found)
        if (s.axis == axis)
            found.push_back(s);
    steer_failed = found.empty();
    if (steer_failed)
    {
        steer_news = "Nothing in work RAM went one way and back with those buttons. Can you move right now? Leave the "
                     "menu or the text, unpause the game, step away from walls, and try again.";
        return;
    }
    int wide = finder.started() ? finder.width() : width == 2 || found.front().width == 2 ? 2 : 1;
    std::vector<uint32_t> places;
    for (auto &s : found)
        if (s.width <= wide)
            places.push_back(s.offset);
    bool across = axis == SteerAxis::LeftRight;
    size_t left = finder.only(places, across ? "moves left and right" : "moves up and down", work_ram(memory), wide);
    auto &best = found.front();
    if (left && finder.holds(best.offset) && best.stays && best.followers)
        steer_news = hex_address(best.offset, Target::WRAM) + " is most likely it: moved a little, unseen, it stayed there and " +
                     (best.followers == 1 ? std::string("another place") : std::to_string(best.followers) + " others") +
                     " came along. Everything is as it was.";
    else if (left && finder.holds(best.offset) && best.stays)
        steer_news = hex_address(best.offset, Target::WRAM) + " may be it, but nothing else followed when it was moved a "
                     "little, unseen. Check it with Set Now, or try again somewhere with room to walk both ways.";
    else if (left)
        steer_news = "These move with you, but none stayed where it was put: they may all be copies.";
    else
    {
        steer_failed = true;
        steer_news = "Some places moved with the buttons, but none of them was still in the search.";
    }
}

CastState CorruptionSession::castState()
{
    std::unique_lock lock(mutex);
    if (cast_asked && !cast_posted && is_paused && is_paused() && on_emulation)
    {
        // Between frames never comes while the game is paused: looked at from here, a bit each time.
        cast_posted = true;
        lock.unlock();
        on_emulation([this] {
            FrameGate::Frame frame(gate);
            std::lock_guard inner(mutex);
            cast_posted = false;
            if (cast_asked)
                castStep(std::chrono::milliseconds(80));
        });
        lock.lock();
    }
    return cast_state;
}

std::string CorruptionSession::castLook()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (cast_asked)
        return {};
    cast_probe.stop();
    cast_asked = true;
    cast_state.looking = true;
    cast_state.done = 0;
    cast_state.news.clear();
    return {};
}

void CorruptionSession::castStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    std::span<uint8_t> flags{ code_map.mine().data(), code_map.mine().size() };
    std::span<uint8_t> ram{ Memory.RAM, memory.size(Target::WRAM) };
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    bool ok = true, done = false;
    if (!cast_probe.looking())
    {
        cast_start.sizes = SnesCoreAccess::sprite_sizes();
        cast_start.ram.assign(ram.begin(), ram.end());
        cast_start.scroll = SnesCoreAccess::scrolls();
        hand.reset();
        if (selves_state.looking)
            selvesLooked("Stopped: the characters are looked for again.");
        aside([&] {
            std::vector<uint8_t> before(flags.begin(), flags.end());
            auto reads = access.reads_ahead(3);
            std::copy(before.begin(), before.end(), flags.begin());
            cast_you.clear();
            for (auto &s : SteerProbe().press(access, ram, flags).found)
                cast_you.push_back(s.offset);
            ok = cast_probe.start(access, reads, ram.size(), bytes);
            // The picture the sprites are cut out of: drawn at the same frame they're looked at in, from the
            // same instant. The screen may still hold another look's (#106) while the game is paused.
            cast_picture = {};
            std::vector<uint8_t> here;
            if (!ok || !access.save_state_into(here))
                return;
            Pads held = access.pads();
            access.begin_unseen();
            access.set_pads({});
            for (uint32_t f = 1, last = CastConfig{}.settle; f <= last; f++)
                access.run_unseen_frame(f == last);
            if (!access.picture(cast_picture, false))
                cast_picture = {};
            access.load_state(here);
            access.end_unseen();
            access.set_pads(held);
            std::copy(before.begin(), before.end(), flags.begin());
        });
    }
    else
        aside([&] {
            auto until = std::chrono::steady_clock::now() + time;
            while (!done && std::chrono::steady_clock::now() < until)
                done = cast_probe.step(access, ram, SnesCoreAccess::sprite_table, flags, 16, bytes);
        });
    cast_state.done = cast_probe.done();
    if (ok && !done)
        return;
    cast_asked = cast_state.looking = false;
    cast_state.looks++;
    cast = cast_probe.cast;
    cast_sizes = cast_start.sizes, cast_scroll = cast_start.scroll;
    cast_ram.swap(cast_start.ram);
    hand.reset();
    cast_state.cast.clear();
    size_t yours = 0;
    for (auto &c : cast)
    {
        CastLook look;
        look.sprites = int(c.sprites.size());
        look.x = c.x, look.y = c.y;
        for (auto *places : { &c.x, &c.y })
            for (auto &m : *places)
                look.you |= std::find(cast_you.begin(), cast_you.end(), m.offset) != cast_you.end();
        yours += look.you;
        look.picture = cut_out(cast_picture, cast_probe.still_sprites(), c.sprites, cast_sizes);
        cast_state.cast.push_back(std::move(look));
    }
    cast_state.news = !ok            ? "The game's state couldn't be saved just now. Try again."
                      : cast.empty() ? "Nobody found. Characters are found by moving their sprites a little: this scene may "
                                       "have none, or draw them another way."
                      : yours == 0   ? "None of them moved with the d-pad, so it isn't known which one is you. Look again "
                                       "where you can walk."
                                     : "";
    cast_probe.stop();
}

std::string CorruptionSession::castDo(size_t who, CastDo what)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return "load or start a recipe first";
    if (who >= cast.size())
        return "Look again: they are gone from the list";
    const CastMember *you = nullptr;
    for (size_t i = 0; i < cast.size() && i < cast_state.cast.size() && !you; i++)
        if (cast_state.cast[i].you)
            you = &cast[i];
    std::string name = cast_state.cast[who].you ? "you" : "character " + std::to_string(who + 1);
    auto rules = cast_rules(what, cast[who], you, name);
    if (rules.empty())
        return you || !cast_needs_you(what) ? "The two are kept in ways that don't fit together"
                                            : "It isn't known which one is you. Look again where you can walk.";
    for (auto &r : rules)
        if (auto err = validate_rule(r, memory))
            return *err;
    for (auto &r : rules)
        engine.add_rule(r);
    rules_generation++;
    note("Added " + std::to_string(rules.size()) + (rules.size() == 1 ? " rule: " : " rules: ") + rules.front().name);
    return {};
}

constexpr size_t kWhatIfPage = 18;    // pictures a look ends with
constexpr size_t kWhatIfMost = 400;   // tried without getting there

CastScene CorruptionSession::castScene()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    CastScene out;
    if (!game_loaded || !access.picture(out.screen, false))
        return out;
    std::span<const uint8_t> ram{ Memory.RAM, memory.size(Target::WRAM) };
    auto sprites = read_sprites(SnesCoreAccess::sprite_table());
    auto scroll = SnesCoreAccess::scrolls();
    for (auto &c : cast)
    {
        auto spot = spot_of(c, position_of(c, cast_ram), position_of(c, ram), cast_scroll, scroll, sprites);
        spot.right += cast_sizes[2], spot.bottom += cast_sizes[3]; // of the last sprites' corners
        out.spots.push_back(spot);
    }
    return out;
}

std::string CorruptionSession::castGrab(size_t who)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (who >= cast.size())
        return "Look again: they are gone from the list";
    if (player.playing())
        return "A kept moment is playing";
    if (cast_state.looking)
        return "They are being looked for";
    if (hand && hand->who == who && !hand->written) // the arrow keys, faster than the frames or while it's paused
    {
        hand->ox = hand->dx, hand->oy = hand->dy;
        hand->let_go = false;
        return {};
    }
    hand.emplace();
    hand->who = who;
    hand->from = take_hold(cast[who], { Memory.RAM, memory.size(Target::WRAM) });
    return {};
}

void CorruptionSession::castDrag(double dx, double dy)
{
    std::lock_guard lock(mutex);
    if (hand && !hand->let_go)
        hand->dx = hand->ox + dx, hand->dy = hand->oy + dy;
}

void CorruptionSession::castDrop(double vx, double vy)
{
    std::lock_guard lock(mutex);
    if (!hand || hand->let_go)
        return;
    double fast = std::hypot(vx, vy), most = fast > kFastest ? kFastest / fast : 1;
    hand->flight = { vx * most, vy * most };
    hand->let_go = true;
}

void CorruptionSession::handStep()
{
    hand_before = hand;
    if (!hand)
        return;
    if (player.playing() || hand->who >= cast.size())
        return hand.reset();
    if (hand->flying) // on from wherever the game has it: its walls and its own steps count again
    {
        hand->from = take_hold(cast[hand->who], { Memory.RAM, memory.size(Target::WRAM) });
        hand->dx = hand->flight.vx, hand->dy = hand->flight.vy;
        hand->flight.next();
    }
    for (auto [at, value] : moved_bytes(hand->from, hand->dx, hand->dy))
        recorded.write(Target::WRAM, at, value);
    hand->written = true;
    hand->flying |= hand->let_go;
    if (hand->flying && hand->flight.over())
        hand.reset();
}

namespace
{
FindPicture selfPicture(const SelfTry &t, const FunctionEffect &e)
{
    char caption[32], words[96];
    snprintf(caption, sizeof caption, "$%05X = $%02X", t.offset, t.value);
    snprintf(words, sizeof words, "$%05X: $%02X became $%02X", t.offset, t.was, t.value);
    std::string all = words;
    if (t.from == SelfTry::Theirs)
        all += ", as character " + std::to_string(t.whose + 1) + " has it";
    return { caption, all, std::make_shared<const FunctionEffect>(e) };
}
} // namespace

std::string CorruptionSession::castSelves(size_t who, bool more)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (who >= cast.size())
        return "Look again: they are gone from the list";
    if (cast_state.looking)
        return "They are being looked for";
    if (more && selves_state.gallery && selves_cast != cast_state.looks)
        return "The characters were looked for again since: pick one there";
    selves_probe.stop();
    if (!more || who != selves_who || !selves_state.gallery)
    {
        selves_seen.clear();
        selves_state.found.clear(), selves_found.clear();
        selves_state.gallery++;
        selves_picker = SelvesPicker(random_seed());
    }
    selves_who = who;
    selves_you = who < cast_state.cast.size() && cast_state.cast[who].you;
    selves_cast = cast_state.looks;
    selves_state.looking = true;
    selves_state.tried = 0;
    selves_state.news.clear();
    selves_page = selves_state.found.size() + kWhatIfPage;
    return {};
}

void CorruptionSession::stopSelves()
{
    std::lock_guard lock(mutex);
    if (selves_state.looking)
        selvesLooked({});
}

FindsState CorruptionSession::selves()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    auto out = selves_state;
    out.in = became.size();
    return out;
}

void CorruptionSession::selvesLooked(const std::string &news)
{
    selves_probe.stop();
    selves_state.looking = false;
    selves_state.news = news;
}

void CorruptionSession::selvesStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    std::span<uint8_t> ram{ Memory.RAM, memory.size(Target::WRAM) };
    auto next = [this]() -> std::vector<FunctionToTry> {
        if (selves_state.found.size() >= selves_page || selves_state.tried >= kWhatIfMost)
            return {};
        auto idea = selves_picker.next();
        if (!idea)
            return {};
        selves_tried.push_back(*idea);
        return { { .entry = idea->offset, .bytes = { idea->value }, .ram = true, .set = true } };
    };
    if (!selves_probe.looking())
    {
        if (selves_state.tried || selves_who >= cast.size())
            return selvesLooked({});
        std::vector<uint32_t> reads;
        std::span<uint8_t> flags{ code_map.mine().data(), code_map.mine().size() };
        aside([&] {
            std::vector<uint8_t> before(flags.begin(), flags.end());
            reads = access.reads_ahead(3);
            std::copy(before.begin(), before.end(), flags.begin());
        });
        selves_picker.start(cast, selves_who, reads, ram);
        selves_tried.clear();
        selves_probe.ram = ram;
        selves_probe.on_effect = [this, next](FunctionEffect &e) {
            constexpr double kAll = 0.3; // of the picture: that's the scene gone, not somebody else in it
            auto &idea = selves_tried[selves_probe.effects.size() - 1];
            selves_state.tried++;
            if (e.apart <= kAll && selves_seen.take(e))
            {
                selves_picker.was_new(idea);
                selves_state.found.push_back(std::make_shared<const FindPicture>(selfPicture(idea, e)));
                selves_found.push_back(idea);
            }
            e.with = e.without = {};
            selves_probe.try_next(next());
        };
        auto first = next();
        if (first.empty())
            return selvesLooked("The game reads nothing near where this one is kept. Try another one.");
        if (!selves_probe.start(access, std::move(first), romBeneath()))
            selvesLooked("The game's state couldn't be saved just now. Try again.");
        return;
    }
    if (!timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return selves_probe.step(access, bytes, flags, frames); }, true))
        return;
    selvesLooked(!selves_state.tried ? "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place."
                 : selves_state.found.empty() ? "Nothing beside its position changes what you see. Try another one."
                                              : "");
}

std::string CorruptionSession::castBecome(size_t i, bool keep)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || i >= selves_found.size())
        return "that picture isn't there any more";
    if (player.playing())
        return "a kept moment is playing";
    auto idea = selves_found[i];
    idea.was = memory.read(Target::WRAM, idea.offset);
    Became b{ idea, {} };
    if (keep)
    {
        Rule r;
        char what[64];
        snprintf(what, sizeof what, "%s: $%05X is $%02X", selves_you ? "you" : ("character " + std::to_string(selves_who + 1)).c_str(), idea.offset, idea.value);
        r.name = what;
        r.range = { Target::WRAM, idea.offset, idea.offset };
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        r.pick = Pick::Sticky;
        r.count = 1;
        r.op = { .type = OpType::Freeze, .value = idea.value };
        if (auto err = validate_rule(r, memory))
            return *err;
        if (!engine.active())
            dressBefore();
        if (!has_recipe)
            newRecipeLocked({});
        b.rule = engine.rule_id(engine.add_rule(r));
        b.recipe = recipe_generation;
        rules_generation++;
        if (!engine.active())
        {
            engine.set_active(true, random_seed());
            play_pending.reset();
        }
        note("Added the rule " + r.name);
    }
    recorded.write(Target::WRAM, idea.offset, idea.value);
    became.push_back(std::move(b));
    return {};
}

std::string CorruptionSession::mixMoment(const fs::path &path, bool more)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    mix_probe.stop();
    if (!more || path != mix_path || mix_then.empty())
    {
        std::ifstream in(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        auto m = in || !bytes.empty() ? decode_moment(bytes, error) : std::nullopt;
        if (!m || m->state.empty())
            return error.empty() ? "that moment can't be read" : error;
        if (!m->game.sha256.empty() && m->game.sha256 != game.sha256)
            return "it was kept on another version of this game";
        mix_path = path;
        mix_from = std::move(m->state);
        mix_then.clear(), mix_seen.clear(), mix_found.clear();
        mix_seen.wrecks = false;
        mix_state.found.clear();
        mix_state.gallery++;
        mix_picker = MixPicker(random_seed());
    }
    mix_state.looking = true;
    mix_state.tried = 0;
    mix_state.news.clear();
    mix_page = mix_found.size() + kWhatIfPage;
    return {};
}

void CorruptionSession::stopMix()
{
    std::lock_guard lock(mutex);
    if (mix_state.looking)
        mixLooked({});
}

FindsState CorruptionSession::mixes()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    auto out = mix_state;
    out.in = mixed.size();
    return out;
}

void CorruptionSession::mixLooked(const std::string &news)
{
    mix_probe.stop();
    mix_state.looking = false;
    mix_state.news = news;
}

void CorruptionSession::mixStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    std::span<uint8_t> ram{ Memory.RAM, memory.size(Target::WRAM) };
    auto next = [this]() -> std::vector<FunctionToTry> {
        if (mix_found.size() >= mix_page || mix_state.tried >= kWhatIfMost)
            return {};
        auto piece = mix_picker.next();
        if (!piece)
            return {};
        mix_tried.push_back(*piece);
        // Only what picking it would write: the game's own bytes that were the same then, and the stack, go on by themselves.
        std::vector<bool> stays(piece->value.size());
        for (size_t k = 0; k < stays.size(); k++)
            stays[k] = piece->value[k] == piece->was[k];
        return { { .entry = piece->at, .bytes = piece->value, .ram = true, .set = true, .stays = std::move(stays) } };
    };
    if (!mix_probe.looking())
    {
        if (mix_state.tried)
            return mixLooked({});
        std::vector<uint32_t> reads;
        std::span<uint8_t> flags{ code_map.mine().data(), code_map.mine().size() };
        aside([&] {
            std::vector<uint8_t> here;
            if (!mix_from.empty() && access.save_state_into(here))
            {
                if (access.load_state(mix_from))
                    mix_then.assign(ram.begin(), ram.end());
                access.load_state(here);
                mix_from.clear();
            }
            std::vector<uint8_t> before(flags.begin(), flags.end());
            reads = access.reads_ahead(20);
            std::copy(before.begin(), before.end(), flags.begin());
        });
        if (mix_then.empty())
            return mixLooked("That moment can't be opened here.");
        mix_picker.start(ram, mix_then, reads);
        mix_tried.clear();
        mix_probe.ram = ram;
        mix_probe.on_effect = [this, next](FunctionEffect &e) {
            auto &piece = mix_tried[mix_probe.effects.size() - 1];
            mix_state.tried++;
            if (mix_seen.take(e))
            {
                mix_picker.was_new(piece);
                size_t n = piece.value.size();
                char caption[48], words[96];
                snprintf(caption, sizeof caption, n < 1024 ? "%zu bytes, $%05X" : "%zu KB, $%05X", n < 1024 ? n : n / 1024, piece.at);
                snprintf(words, sizeof words, "$%05X to $%05X as they were in the kept moment", piece.at, uint32_t(piece.at + n - 1));
                mix_state.found.push_back(std::make_shared<const FindPicture>(FindPicture{ caption, words, std::make_shared<const FunctionEffect>(e) }));
                mix_found.push_back(piece);
            }
            e.with = e.without = {};
            mix_probe.try_next(next());
        };
        auto first = next();
        if (first.empty())
            return mixLooked("The memory the game uses here is the same as in that moment. Go somewhere else first, or take another moment.");
        if (!mix_probe.start(access, std::move(first), romBeneath()))
            mixLooked("The game's state couldn't be saved just now. Try again.");
        return;
    }
    if (!timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return mix_probe.step(access, bytes, flags, frames); }, true))
        return;
    mixLooked(!mix_state.tried ? "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place."
              : mix_found.empty() ? "Nothing from that moment changes what you see here. Go somewhere else, or take another moment."
                                  : "");
}

std::string CorruptionSession::mixIn(size_t i)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || i >= mix_found.size())
        return "that picture isn't there any more";
    if (player.playing())
        return "a kept moment is playing";
    auto piece = mix_found[i];
    for (size_t k = 0; k < piece.value.size(); k++)
    {
        uint32_t at = piece.at + uint32_t(k);
        uint8_t now = memory.read(Target::WRAM, at);
        if (piece.value[k] == piece.was[k]) // the same then as when it was tried: the game's own stays, and the stack
            piece.was[k] = piece.value[k] = now;
        else
        {
            piece.was[k] = now;
            recorded.write(Target::WRAM, at, piece.value[k]);
        }
    }
    mixed.push_back(std::move(piece));
    return {};
}

std::string CorruptionSession::mixOut()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || mixed.empty())
        return "there's nothing to take back";
    if (player.playing())
        return "a kept moment is playing";
    auto piece = std::move(mixed.back());
    mixed.pop_back();
    for (size_t k = 0; k < piece.was.size(); k++)
        if (piece.was[k] != piece.value[k])
            recorded.write(Target::WRAM, piece.at + uint32_t(k), piece.was[k]);
    return {};
}

std::string CorruptionSession::findLooks(Lens lens, bool more)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    auto &l = lenses[size_t(lens)];
    l.probe.stop();
    if (!more)
    {
        l.seen.clear(), l.found.clear();
        l.seen.spots = false; // they are all where somebody stands
        l.seen.wrecks = lens == Lens::Drawn; // some of what a worn processor shows is static
        l.state.found.clear();
        l.state.gallery++;
        l.picker = LookPicker(random_seed());
        l.wear = WearPicker(random_seed());
        l.one = {};
    }
    l.state.looking = true;
    l.state.tried = 0;
    l.state.news.clear();
    l.page = l.found.size() + kWhatIfPage;
    return {};
}

void CorruptionSession::stopLooks(Lens lens)
{
    FrameGate::Outside between(gate); // the frame may be noting where it does sums (#140)
    std::lock_guard lock(mutex);
    if (lenses[size_t(lens)].state.looking)
        looksLooked(lens, {});
}

FindsState CorruptionSession::looks(Lens lens)
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    auto &l = lenses[size_t(lens)];
    auto out = l.state;
    out.in = l.picked.size();
    if (lens == Lens::OneSum && lastSumThere())
        out.off = int(int8_t(cpuSettings()[l.picked.back().put.set.front().first]));
    return out;
}

void CorruptionSession::looksLooked(Lens lens, const std::string &news)
{
    auto &l = lenses[size_t(lens)];
    l.probe.stop();
    if (lens == Lens::OneSum)
        note_cpu_places(nullptr);
    l.state.looking = false;
    l.state.news = news;
}

bool CorruptionSession::looksLooking() const
{
    return std::any_of(std::begin(lenses), std::end(lenses), [](auto &l) { return l.state.looking; });
}

void CorruptionSession::looksStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    size_t which = 0;
    while (which + 1 < std::size(lenses) && !lenses[which].state.looking)
        which++;
    Lens lens = Lens(which);
    auto &l = lenses[which];
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    auto next = [this, &l, lens]() -> std::vector<FunctionToTry> {
        if (l.found.size() >= l.page || l.state.tried >= kWhatIfMost)
            return {};
        if (lens == Lens::OneSum)
        {
            auto place = l.one.next();
            if (!place)
                return {};
            auto one = beside(PlacePicker::settings(*place), cpu_wrongs());
            one.words = placeWords(*place);
            char caption[24];
            snprintf(caption, sizeof caption, "$%02X:%04X %+d", unsigned(place->pc >> 16), unsigned(place->pc & 0xFFFF), place->off);
            one.caption = caption;
            l.tried.push_back(std::move(one));
        }
        else
            l.tried.push_back(lens == Lens::Drawn ? l.picker.next(int(memory.size(Target::ROM) / picture::kFarStep)).settings() : l.wear.next());
        return { { .settings = l.tried.back().set } };
    };
    if (!l.probe.looking())
    {
        if (l.state.tried)
            return looksLooked(lens, {});
        l.tried.clear();
        l.probe.set_setting = [this, chip = l.chip](uint32_t at, uint8_t value) { memory.write(chip, at, value); };
        l.probe.on_effect = [&l, next](FunctionEffect &e) {
            auto &one = l.tried[l.probe.effects.size() - 1];
            l.state.tried++;
            if (l.seen.take(e))
            {
                l.state.found.push_back(std::make_shared<const FindPicture>(FindPicture{ one.caption.empty() ? one.words : one.caption, one.words, std::make_shared<const FunctionEffect>(e) }));
                l.found.push_back(one);
            }
            e.with = e.without = {};
            l.probe.try_next(next());
        };
        std::vector<FunctionToTry> first;
        if (lens == Lens::OneSum) // what there is to try comes of the first run
        {
            places_ran.clear();
            note_cpu_places(&places_ran);
            l.probe.on_base = [this, &l, next] {
                note_cpu_places(nullptr);
                l.one.start(places_ran, random_seed());
                l.probe.try_next(next());
            };
        }
        else
            first = next();
        if (!l.probe.start(access, std::move(first), romBeneath()))
            looksLooked(lens, "The game's state couldn't be saved just now. Try again.");
        return;
    }
    if (!timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return l.probe.step(access, bytes, flags, frames); }))
        return;
    looksLooked(lens, !l.state.tried ? "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place."
                      : !l.found.empty() ? ""
                      : lens == Lens::Drawn ? "The game sends no new pictures here. Go where somebody moves."
                                            : "Nothing came of it that shows. Go where something is going on.");
}

// "ADC at $80:8466, in walk: 1 too high"
std::string CorruptionSession::placeWords(const PlacePicker::Place &p)
{
    static const RomOffsets nowhere;
    char at[16];
    snprintf(at, sizeof at, "$%02X:%04X", unsigned(p.pc >> 16), unsigned(p.pc & 0xFFFF));
    std::string where = std::string("before ") + at, in;
    static constexpr const char *kKinds[] = { "the sum", "the comparison", "the count", "the calculator" };
    std::string what = kKinds[p.kind & 3];
    // The instruction's own start: the opcode the map knows right before that address.
    if (auto end = SnesCoreAccess::rom_offsets().offset(p.pc))
        for (uint32_t back = 1; back <= 4 && back <= *end; back++)
            if (uint32_t o = *end - back; o < code_map.mine().size() && (code_map.mine().data()[o] & codeflag::Opcode))
            {
                snprintf(at, sizeof at, "$%02X:%04X", unsigned(p.pc >> 16), unsigned((p.pc - back) & 0xFFFF));
                where = std::string("at ") + at;
                for (auto &[entry, body] : bodies)
                    if (auto n = names.label(entry); !n.empty() && body.contains(o))
                        in = ", in " + n;
                break;
            }
    auto off = p.kind == 2 ? cpu_value_text(cpu::CountsOff, p.off) : cpu_value_text(cpu::SumsOff, p.off);
    return what + " " + where + in + ": " + off;
}

void CorruptionSession::setLook(Target chip, const SettingsTry &look)
{
    paint_history.end_stroke();
    paintLocked(chip, { look.set.begin(), look.set.end() }, true);
}

std::string CorruptionSession::lookLike(Lens lens, size_t i)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    auto &l = lenses[size_t(lens)];
    if (!game_loaded || i >= l.found.size())
        return "that picture isn't there any more";
    if (player.playing())
        return "a kept moment is playing";
    const auto picked = beside(l.found[i], cpuSettings()); // a single place goes beside those there are
    auto before = picked;
    for (auto &[at, value] : before.set)
        value = l.chip == Target::CPU ? cpuSettings()[at] : memory.read(l.chip, at);
    if (l.chip == Target::CPU && !engine.active())
        dressBefore();
    setLook(l.chip, picked); // may start a recipe, which forgets those before
    if (l.chip == Target::CPU && !engine.active()) // it can crash, and the guard only looks while corruption is on
    {
        engine.set_active(true, random_seed());
        play_pending.reset();
    }
    l.picked.push_back({ std::move(before), picked });
    return {};
}

CpuBytes CorruptionSession::cpuSettings()
{
    CpuBytes s = cpu_wrongs();
    if (!engine.active())
        for (auto &p : engine.recipe().patches)
            for (size_t k = 0; p.target == Target::CPU && k < p.bytes.size() && p.at + k < s.size(); k++)
                s[p.at + k] = p.bytes[k];
    return s;
}

bool CorruptionSession::lastSumThere()
{
    auto &picked = lenses[size_t(Lens::OneSum)].picked;
    if (picked.empty())
        return false;
    auto now = cpuSettings();
    auto &put = picked.back().put.set; // Undo on the Memory page may have taken it away
    return std::all_of(put.begin() + 1, put.end(), [&](auto &b) { return now[b.first] == b.second; });
}

std::string CorruptionSession::turnSum(int off, bool done)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    auto &l = lenses[size_t(Lens::OneSum)];
    if (!game_loaded || !lastSumThere())
        return "pick one first";
    if (player.playing())
        return "a kept moment is playing";
    paintLocked(l.chip, { { l.picked.back().put.set.front().first, uint8_t(std::clamp(off, -127, 127)) } }, done); // one drag, one stroke
    return {};
}

std::string CorruptionSession::lookBack(Lens lens)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    auto &l = lenses[size_t(lens)];
    if (!game_loaded || l.picked.empty())
        return "there's nothing to take back";
    if (player.playing())
        return "a kept moment is playing";
    setLook(l.chip, l.picked.back().was);
    l.picked.pop_back();
    return {};
}

void CorruptionSession::looksOver()
{
    for (auto &l : lenses)
        l.picked.clear();
}

std::string CorruptionSession::castWasBefore()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || became.empty())
        return "there's nothing to take back";
    if (player.playing())
        return "a kept moment is playing";
    auto b = became.back();
    became.pop_back();
    if (b.rule)
    {
        auto i = b.recipe == recipe_generation ? engine.rule_index(b.rule) : std::nullopt;
        if (!i)
            return "you changed its rule, took it out or opened another recipe since";
        engine.remove_rule(*i);
        rules_generation++;
    }
    if (b.here)
        recorded.write(Target::WRAM, b.idea.offset, b.idea.was);
    return {};
}

void CorruptionSession::castJumped()
{
    hand.reset();
    takeBacksGone();
}

void CorruptionSession::takeBacksGone()
{
    mixed.clear();
    looksOver();
    std::erase_if(became, [](Became &b) { return b.here = false, !b.rule; }); // whoever is kept there now isn't who it was
}

bool CorruptionSession::findUndo()
{
    std::lock_guard lock(mutex);
    steer_news.clear();
    return finder.undo();
}

void CorruptionSession::findStop()
{
    std::lock_guard lock(mutex);
    finder.clear();
}

SoundState CorruptionSession::sound()
{
    std::lock_guard lock(mutex);
    SoundState s;
    s.game_loaded = game_loaded;
    if (!game_loaded)
        return s;
    for (uint32_t i = 0; i < kSoundBytes; i++)
    {
        s.now[i] = memory.read(Target::SOUND, i);
        s.kept[i] = has_recipe && patch_byte(engine.recipe().patches, Target::SOUND, i).has_value();
    }
    if (engine.active())
        for (auto &r : engine.recipe().rules)
            if (r.enabled && r.range.target == Target::SOUND)
                for (uint32_t i = r.range.first; i <= r.range.last && i < kSoundBytes; i++)
                    s.ruled[i] = true;
    s.playing = sound_seen;
    s.instruments = sound_instruments;
    s.can_undo = soundUndoable();
    s.orders = sound_orders().orders();
    s.swaps = sound_orders().swaps();
    s.recipe_swaps = has_recipe ? engine.recipe().sounds : std::vector<SoundSwap>{};
    for (auto &v : sound_seen.voices)
        v.level = 0;
    sound_looks = 120; // two seconds without being asked, and it stops
    return s;
}

bool CorruptionSession::soundUndoable() const
{
    for (auto &row : paint_history.rows()) // newest first
        if (row.active)
            return row.target == Target::SOUND;
    return false;
}

std::string CorruptionSession::setSound(uint32_t offset, uint8_t value, bool done)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    auto err = paintLocked(Target::SOUND, { { offset, value } }, false);
    if (err.empty())
        sound_sets[offset] = { engine.current_frame(), value };
    if (done)
        paint_history.end_stroke();
    return err;
}

std::string CorruptionSession::setSoundSwaps(std::vector<SoundSwap> swaps)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (player.playing())
        return "a kept moment is playing";
    if (!has_recipe)
        newRecipeLocked({});
    engine.set_sounds(std::move(swaps));
    swapSounds(engine.recipe().sounds);
    sounds_over = false;
    return {};
}

std::string CorruptionSession::mixSounds()
{
    Rng rng(std::random_device{}());
    std::vector<SoundSwap> swaps;
    {
        FrameGate::Outside between(gate);
        std::lock_guard lock(mutex);
        swaps = sound_orders().mix(rng);
    }
    if (swaps.empty())
        return "Play on until the game has asked for two sounds or more: they're listed here as they come.";
    return setSoundSwaps(std::move(swaps));
}

// Both heard and kept in moments from here. They're in the save states, so the history before goes.
void CorruptionSession::swapSounds(std::vector<SoundSwap> swaps)
{
    if (swaps == sound_orders().swaps())
        return;
    sound_orders().set_swaps(swaps);
    recorder.cut("you changed which sounds play");
}

void CorruptionSession::soundsAsKept()
{
    if (player.playing())
        return;
    if (engine.active())
        swapSounds(engine.recipe().sounds);
    else if (sounds_over) // the last recipe's
        swapSounds({});
    sounds_over = false;
}

void CorruptionSession::chipBack(Target chip)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || !is_chip(chip))
        return;
    PaintBytes back;
    for (uint32_t i = 0; i < memory.size(chip); i++)
        if (memory.read(chip, i) || patch_byte(engine.recipe().patches, chip, i))
            back.push_back({ i, 0 });
    paint_history.end_stroke();
    if (!back.empty())
        paintLocked(chip, back, true);
    if (chip == Target::SOUND)
        for (auto [at, v] : back)
            sound_sets[at] = { engine.current_frame(), 0 };
}

void CorruptionSession::soundUndo()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    paint_history.end_stroke();
    if (!soundUndoable() || !paint_history.undo())
        return;
    for (auto &[at, set] : sound_sets)
        set = { engine.current_frame(), memory.read(Target::SOUND, at) };
    lookNow();
}

std::string CorruptionSession::findSet(uint32_t offset, int bit, uint32_t value)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    int width = finder.started() ? finder.bytes_each() : 1;
    if (size_t(offset) + size_t(width) > memory.size(Target::WRAM))
        return "That place isn't in work RAM";
    if (bit >= 0)
    {
        if (bit > 7 || value > 1)
            return "A bit is on (1) or off (0)";
        uint8_t now = memory.read(Target::WRAM, offset);
        recorded.write(Target::WRAM, offset, uint8_t(value ? now | (1u << bit) : now & ~(1u << bit)));
        lookNow();
        return {};
    }
    if (value > (width == 2 ? ValueSearch::kMaxValue2 : ValueSearch::kMaxValue1))
        return "One byte holds 0 to 255";
    for (int i = 0; i < width; i++) // through the recorder, so a kept moment still plays back exactly
        recorded.write(Target::WRAM, offset + uint32_t(i), uint8_t(value >> (8 * i)));
    lookNow();
    return {};
}

std::string CorruptionSession::findName(const std::string &name, uint32_t offset, int bit)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    int width = finder.started() ? finder.bytes_each() : 1;
    Library library(library_root);
    std::vector<std::string> ignored;
    if (library.load_regions(game, ignored).count(name))
        return "There is already an area named " + name + ". Pick another name.";
    Region where(Target::WRAM, offset, offset + uint32_t(width) - 1);
    if (bit >= 0 && bit <= 7)
        where = Region(Target::WRAM, offset, offset), where.bits = uint8_t(1u << bit);
    auto err = library.set_region(game, name, where);
    if (err.empty())
        note("Named " + name + ". Every recipe's rules can aim at it.");
    return err;
}

std::string CorruptionSession::findMakeTrigger(const std::string &name, uint32_t offset, int bit, TriggerTest test,
                                               uint32_t value)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    MemoryTrigger t;
    int width = bit >= 0 ? 1 : finder.started() ? finder.bytes_each() : 1;
    t.where = { Target::WRAM, offset, offset + uint32_t(width) - 1 };
    t.bit = bit;
    t.test = test;
    t.value = value;
    if (auto err = validate_memory_trigger(t, memory))
        return *err;
    Library library(library_root);
    std::vector<std::string> ignored;
    if (library.load_triggers(game, ignored).count(name))
        return "There is already a trigger named " + name + ". Pick another name.";
    auto err = library.set_trigger(game, name, t);
    if (err.empty())
    {
        loadTriggers();
        note("Made the trigger " + name + " (" + describe_memory_trigger(t) + "). A rule's When can wait for it.");
    }
    return err;
}

void CorruptionSession::remoteNote(const std::string &text)
{
    std::lock_guard lock(mutex);
    note(text);
}

std::string CorruptionSession::paint(Target t, const std::vector<uint32_t> &offsets, uint8_t value)
{
    FrameGate::Outside between(gate);
    PaintBytes bytes;
    for (auto o : offsets)
        bytes.push_back({ o, value });
    std::lock_guard lock(mutex);
    return paintLocked(t, bytes, false);
}

std::string CorruptionSession::erasePaint(Target t, const std::vector<uint32_t> &offsets)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (!has_recipe)
        return {}; // no recipe, no paint
    paint_history.erase(t, offsets);
    paint_news.clear();
    if (!PaintHistory::drafted(t))
        lookNow();
    return {};
}

std::vector<uint32_t> CorruptionSession::paintedOffsets(Target t)
{
    std::lock_guard lock(mutex);
    std::vector<uint32_t> out;
    if (has_recipe)
        for (auto &p : engine.recipe().patches)
            if (p.target == t)
                for (size_t i = 0; i < p.bytes.size(); i++)
                    out.push_back(p.at + uint32_t(i));
    return out;
}

std::string CorruptionSession::setBytes(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    return paintLocked(t, bytes, true); // an imported picture: one stroke
}

std::string CorruptionSession::setBytesNow(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    auto err = paintLocked(t, bytes, true);
    if (err.empty() && PaintHistory::drafted(t))
    {
        if (is_paused && is_paused())
            applyPaintLocked();
        else
            apply_pending = true;
    }
    return err;
}

std::string CorruptionSession::paintLocked(Target t, const PaintBytes &wanted, bool whole_stroke)
{
    if (!game_loaded)
        return "No game loaded";
    if (!has_recipe)
        newRecipeLocked({});
    PaintBytes bytes;
    size_t size = rom.size(t);
    for (auto [o, v] : wanted)
        if (o < size && !rom.locked_mask().is_hot(t, o))
            bytes.push_back({ o, v });
    if (!PaintHistory::drafted(t))
    {
        // Live: guarded bytes are left as they are, and said so (the ROM's are, at Apply).
        size_t kept = 0;
        std::optional<uint32_t> first_kept;
        for (auto [o, v] : bytes)
            if (engine.guarded_mask().is_hot(t, o) && !kept++)
                first_kept = o;
        if (kept)
            note("Kept " + std::to_string(kept) + (kept == 1 ? " byte" : " bytes") + " as they were: guarded by " +
                 guardedBy(*first_kept));
    }
    if (bytes.empty())
        return {};
    paint_history.dab(t, bytes);
    paint_news.clear();
    if (whole_stroke)
        paint_history.end_stroke();
    if (!PaintHistory::drafted(t))
        lookNow();
    return {};
}

void CorruptionSession::endStroke()
{
    std::lock_guard lock(mutex);
    paint_history.end_stroke();
}

std::string CorruptionSession::applyPaint()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    paint_history.end_stroke();
    if (!paint_history.has_draft())
        return "Nothing drafted to apply";
    if (is_paused && is_paused())
        applyPaintLocked(); // the emulation thread is idle: the restore point can be taken now
    else
        apply_pending = true; // between the next two frames, where the guard takes its states too
    return {};
}

void CorruptionSession::applyPaintLocked()
{
    apply_pending = false;
    if (!game_loaded || !paint_history.has_draft())
        return;
    std::optional<uint32_t> first_kept;
    for (auto [o, v] : paint_history.draft())
        if (paint_store.skip(Target::ROM, o))
        {
            first_kept = o;
            break;
        }
    if (!first_kept)
        for (auto o : paint_history.erasing())
            if (paint_store.skip(Target::ROM, o))
            {
                first_kept = o;
                break;
            }
    auto state = access.save_state();
    auto applied = paint_history.apply();
    if (!applied)
        return;
    std::string kept;
    if (applied->skipped)
        kept = " (" + std::to_string(applied->skipped) + " guarded by " + guardedBy(*first_kept) + " left as they were)";
    if (detection_enabled && !state.empty())
    {
        paint_watch.set_config(guard.detector_config());
        paint_watch.arm(std::move(state), applied->entry);
        paint_news = "Applied " + std::to_string(applied->bytes) + (applied->bytes == 1 ? " byte" : " bytes") + kept +
                     ": watching ten seconds for a crash";
        note(paint_news);
    }
    else
    {
        paint_news = "Applied " + std::to_string(applied->bytes) + (applied->bytes == 1 ? " byte" : " bytes") + kept +
                     " (the crash guard is off: no watch)";
        note(paint_news);
    }
    lookNow();
}

bool CorruptionSession::watchPaint()
{
    // The frame that just ran first (it was played with the batch being watched), then a
    // pending Apply, so the frame after this is the first one with the new batch.
    PaintWatch::Outcome out;
    if (paint_watch.armed())
        out = paint_watch.observe(access.sample());
    if (out.result == PaintWatch::Result::Kept)
    {
        paint_news = "Your paint held up for ten seconds: it stays";
        note(paint_news);
    }
    if (out.result != PaintWatch::Result::Crashed)
    {
        if (apply_pending)
            applyPaintLocked();
        return false;
    }
    access.load_state(out.state);
    recorder.cut("Paint's crash watch rolled back");
    takeBacksGone();
    RomTracer::forget_state_reads();
    ram_watch.skip();
    paint_history.take_back(out.entry);
    guard.reset(); // its checkpoints may be from after the restore point
    instant.drop();
    std::string why = out.verdict ? out.verdict->text : std::string("a crash");
    paint_news = "Your paint crashed the game: " + why + ". It's back in the draft: undo a stroke or two and apply again.";
    note("Your paint crashed the game: it's back in the draft",
         "Your paint crashed the game: " + why + ". The game went back to just before Apply, the painted bytes "
         "are out again, and the strokes are back in the draft: undo one or two and apply again.");
    S9xSetInfoString("Corruption: the paint crashed the game, put back");
    apply_pending = false; // a newer Apply waits for the player to press it again
    lookNow();
    return true;
}

std::string CorruptionSession::tryRule(const Rule &rule)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "Load a game first";
    if (auto err = validate_rule(rule, memory))
        return *err;
    try_news = {};
    if (is_paused && is_paused())
        fireTry(rule); // the emulation thread is idle: the restore point can be taken now
    else
        try_pending = rule; // between the next two frames, as Apply Paint
    return {};
}

void CorruptionSession::endTry()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    try_pending.reset();
    try_news = {};
    if (!game_loaded || !trial.any())
        return;
    trial.put_back(rom); // the watch goes on: what the try set off can still crash
    lookNow();
}

CorruptionSession::TryNews CorruptionSession::tryNews()
{
    std::lock_guard lock(mutex);
    return try_news;
}

void CorruptionSession::fireTry(const Rule &rule)
{
    trial.put_back(rom);
    auto state = access.save_state();
    size_t n = trial.fire(engine, rom, rule);
    std::string what = is_chip(rule.range.target) ? (n == 1 ? " setting" : " settings") : (n == 1 ? " byte" : " bytes");
    if (!n)
        try_news = { "Nothing changed this time. Try again, or raise Strength." };
    else
        try_news = { "Changed " + std::to_string(n) + what + ", once. The next try, or closing this window, puts " +
                     (n == 1 ? "it" : "them") + " back." };
    if (n && is_paused && is_paused())
        try_news.text += " The game is paused: Play shows it.";
    if (n && detection_enabled && !state.empty())
    {
        try_watch.set_config(guard.detector_config());
        try_watch.arm(std::move(state), 0);
    }
    lookNow();
}

bool CorruptionSession::watchTry()
{
    PaintWatch::Outcome out;
    if (try_watch.armed())
        out = try_watch.observe(access.sample());
    if (out.result != PaintWatch::Result::Crashed)
    {
        if (auto rule = std::exchange(try_pending, std::nullopt))
            fireTry(*rule);
        return false;
    }
    access.load_state(out.state);
    recorder.cut("Try's crash watch rolled back");
    takeBacksGone();
    RomTracer::forget_state_reads();
    ram_watch.skip();
    trial.state_restored(rom);
    guard.reset(); // its checkpoints may be from after the restore point
    instant.drop();
    try_pending.reset();
    std::string why = out.verdict ? out.verdict->text : std::string("a crash");
    try_news = { "The try crashed the game (" + why + "). The game is back at just before it.", true };
    note("The rule you tried crashed the game: it went back",
         "The rule you tried crashed the game: " + why + ". The game went back to just before the try, and what it changed is out again.");
    S9xSetInfoString("Corruption: the try crashed the game, put back");
    lookNow();
    return true;
}

void CorruptionSession::forgetTry()
{
    trial.forget();
    try_watch.disarm();
    try_pending.reset();
    try_news = {};
}

void CorruptionSession::forgetPaint()
{
    paint_news.clear();
    paint_history.clear();
    paint_watch.disarm();
    apply_pending = false;
}

void CorruptionSession::lookNow()
{
    if (watch.watching())
        watch.observe(memory, engine.event_log(), engine.current_frame());
}

bool CorruptionSession::undoPaint()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    bool done = paint_history.undo();
    if (done)
        lookNow();
    return done;
}

bool CorruptionSession::redoPaint()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    bool done = paint_history.redo();
    if (done)
        lookNow();
    return done;
}

void CorruptionSession::goToPaint(size_t count)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    paint_history.go_to(count);
    lookNow();
}

void CorruptionSession::discardDraft()
{
    std::lock_guard lock(mutex);
    paint_history.discard_draft();
}

std::vector<PaintHistory::Row> CorruptionSession::paintRows()
{
    std::lock_guard lock(mutex);
    return paint_history.rows();
}

bool CorruptionSession::canUndoPaint()
{
    std::lock_guard lock(mutex);
    return paint_history.can_undo();
}

bool CorruptionSession::canRedoPaint()
{
    std::lock_guard lock(mutex);
    return paint_history.can_redo();
}

size_t CorruptionSession::draftSize()
{
    std::lock_guard lock(mutex);
    return paint_history.draft().size() + paint_history.erasing().size();
}

std::string CorruptionSession::paintNews()
{
    std::lock_guard lock(mutex);
    return paint_news;
}

bool CorruptionSession::paintWatching()
{
    std::lock_guard lock(mutex);
    return paint_watch.armed() || apply_pending;
}

void CorruptionSession::pinChanged()
{
    std::vector<uint32_t> offsets;
    for (auto &p : engine.recipe().pins)
        offsets.push_back(p.offset);
    rom_blame.set_pinned(offsets);
}

std::vector<FunctionRow> CorruptionSession::functions()
{
    std::lock_guard lock(mutex);
    std::vector<FunctionRow> rows;
    if (!game_loaded)
        return rows;
    for (auto &f : call_log.functions())
        rows.push_back(rowOf(f));
    return rows;
}

FunctionRow CorruptionSession::rowOf(const Function &f)
{
    size_t size = memory.size(Target::ROM);
    {
        FunctionRow r;
        r.f = f;
        r.address = rom_where.cpu_address(f.entry);
        r.off = f.entry < size && f.entry < rom.clean().size() &&
                function_off(f.type, memory.read(Target::ROM, f.entry), rom.clean()[f.entry]);
        // A paused game holds its flips: say what the next frame makes it, not the old byte (#72).
        if (auto queued = engine.queued_state(f.entry, r.off))
        {
            r.pending = *queued != r.off;
            r.off = *queued;
        }
        for (auto &s : engine.recipe().switches)
            if (s.entry == f.entry)
                r.kept = s;
        for (auto &p : engine.recipe().protects)
            if (p.entry == f.entry)
                r.protect = p;
        for (auto &c : engine.recipe().changes)
            if (c.function == f.entry)
                r.changes.push_back(c);
        if (auto e = effects_known.find(f.entry); e != effects_known.end())
            r.effect = e->second;
        for (auto &rule : engine.recipe().rules)
            if (rule.enabled && skips_function(rule, f.entry))
            {
                r.skips = std::max(1, int(std::lround(rule.intensity * 100)));
                r.off = r.pending = false; // it comes and goes: the box would only flicker
            }
        r.label = names.label(f.entry);
        if (auto n = names.mine.find(f.entry); n != names.mine.end())
            r.my_name = n->second;
        if (auto *b = bodyOf(f.entry))
        {
            r.body_bytes = b->bytes;
            r.open_ended = b->open_ended;
            r.runs = b->runs();
        }
        r.guarded = engine.guarded_mask().is_hot(Target::ROM, f.entry);
        for (auto &c : allChanges())
            if (c.kind == ChangeKind::StandIn && c.function == f.entry && engine.change_in(c, memory))
                if (auto other = stands_in(c, call_log.functions(), rom_where))
                    r.stand_in = other;
        return r;
    }
}

namespace
{
// The main program, an interrupt, or a function the app hasn't seen called yet.
constexpr const char *kOutside = "no known function";
}

const FunctionBody *CorruptionSession::bodyOf(uint32_t entry) const
{
    for (auto *all : { &bodies, &strays })
        if (auto it = all->find(entry); it != all->end())
            return &it->second;
    return nullptr;
}

const FunctionBody *CorruptionSession::bodyAround(uint32_t at, const std::vector<uint8_t> &flags)
{
    const FunctionBody *best = nullptr;
    for (auto *all : { &bodies, &strays })
    {
        for (auto &[entry, body] : *all)
            if (body.contains(at) && (!best || body.bytes < best->bytes))
                best = &body;
        if (best)
            return best;
    }
    if (at >= rom.clean().size())
        return nullptr;
    for (uint32_t from : { run_start(rom.clean(), flags, at, rom_where), at })
        if (auto body = function_body(rom.clean(), flags, from, rom_where); body.contains(at))
            return &(strays[from] = std::move(body));
    return nullptr;
}

std::optional<FunctionRow> CorruptionSession::functionAt(uint32_t at)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return std::nullopt;
    auto *body = bodyAround(at, code_map.combined().flags());
    if (!body)
        return std::nullopt;
    for (auto &f : call_log.functions())
        if (f.entry == body->entry)
            return rowOf(f);
    Function none;
    none.entry = body->entry;
    auto r = rowOf(none);
    if (r.label.empty())
        r.label = kOutside;
    return r;
}

std::string CorruptionSession::watchWrites(uint32_t first, uint32_t last)
{
    FrameGate::Outside between(gate); // the game's thread writes into it all through a frame
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game is loaded";
    if (!tracer.tracing())
        return "the app isn't following the game's code";
    if (last >= memory.size(Target::WRAM))
        return "that place isn't in work RAM";
    tracer.watch_writes(nullptr);
    write_watch = std::make_unique<WriteWatch>(first, last);
    tracer.watch_writes(write_watch.get());
    return {};
}

void CorruptionSession::stopWatchingWrites()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    tracer.watch_writes(nullptr);
    write_watch.reset();
}

WritesState CorruptionSession::writes()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    WritesState s;
    if (!game_loaded || !write_watch)
        return s;
    s.watching = true;
    s.first = write_watch->first(), s.last = write_watch->last();
    s.value = memory.read(Target::WRAM, s.first) | (s.last > s.first ? memory.read(Target::WRAM, s.last) << 8 : 0);
    s.frames = write_watch->frames_watched();
    auto found = write_watch->writers();
    if (found.empty())
        return s;
    auto flags = code_map.combined().flags();
    std::map<uint32_t, WriterRow::Line> lines; // most lines are in several stories
    auto line = [&](uint32_t at) -> const WriterRow::Line & {
        auto [it, fresh] = lines.try_emplace(at);
        if (!fresh)
            return it->second;
        auto &l = it->second;
        l.at = at;
        l.address = rom_where.cpu_address(at);
        if (auto in = instruction_at(rom.clean(), flags, at, rom_where))
        {
            l.text = in->text;
            l.means = explain_instruction(in->opcode, in->text);
        }
        if (auto *body = bodyAround(at, flags))
        {
            l.can_change = true;
            bool stray = !bodies.count(body->entry);
            l.in = stray ? "" : names.label(body->entry);
            if (l.in.empty())
            {
                char text[24];
                uint32_t a = rom_where.cpu_address(body->entry).value_or(body->entry);
                snprintf(text, sizeof text, "$%02X:%04X", a >> 16, a & 0xFFFF);
                l.in = stray ? kOutside : text;
            }
        }
        return l;
    };
    for (auto &w : found)
    {
        WriterRow r;
        r.w = w;
        if (w.in_rom)
            r.line = line(w.at);
        else
        {
            r.line.at = w.at;
            r.line.address = w.at;
            r.line.text = "code in RAM";
            r.line.means = "The game runs this from RAM, where it was copied: Change It can't reach it";
        }
        for (uint32_t b : w.before)
            r.before.push_back(line(b));
        s.writers.push_back(std::move(r));
    }
    return s;
}

bool CorruptionSession::corruptionOn()
{
    std::lock_guard lock(mutex);
    return game_loaded && engine.active();
}

std::string CorruptionSession::flipFunction(uint32_t entry)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || !engine.active())
        return "corruption is off";
    for (auto &f : call_log.functions())
        if (f.entry == entry)
        {
            uint8_t ret = return_byte(f.type);
            if (!ret)
                return "it's called both near and long";
            if (entry >= rom.clean().size() || rom.locked_mask().is_hot(Target::ROM, entry))
                return "that byte can't be changed";
            if (uint8_t now = memory.read(Target::ROM, entry); now != ret && now != rom.clean()[entry])
                return "a change has its first instruction: put that back first, in Change It";
            engine.flip_function(entry, ret, rom.clean()[entry]);
            if (std::find(window_off.begin(), window_off.end(), entry) == window_off.end())
                window_off.push_back(entry); // in play while it's off (#58)
            guard_dirty = true;
            return {};
        }
    return "no such function";
}

std::string CorruptionSession::holdFunctionOff(std::optional<uint32_t> entry)
{
    FrameGate::Outside between(gate); // putting one back writes the ROM
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game is loaded";
    guard_dirty = true;
    if (!entry || !engine.active())
    {
        audition.end(engine, rom);
        return entry ? "corruption is off" : "";
    }
    for (auto &f : call_log.functions())
        if (f.entry == *entry)
        {
            auto err = audition.hold(engine, rom, *entry, return_byte(f.type));
            if (err.empty() && std::find(window_off.begin(), window_off.end(), *entry) == window_off.end())
                window_off.push_back(*entry); // in play while it's off (#58)
            return err;
        }
    audition.end(engine, rom);
    return "no such function";
}

std::string CorruptionSession::keepSwitch(uint32_t entry, int hotkey, bool start_off, const std::string &note_text,
                                          uint32_t every, uint32_t for_frames, const Gate &gate)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    for (auto &f : call_log.functions())
        if (f.entry == entry)
        {
            uint8_t ret = return_byte(f.type);
            if (!ret)
                return "it's called both near and long";
            if (entry >= rom.clean().size())
                return "that byte isn't in the ROM";
            if (!has_recipe)
                newRecipeLocked({});
            Switch s;
            s.entry = entry;
            s.ret = ret;
            s.was = rom.clean()[entry];
            s.hotkey = std::clamp(hotkey, 0, 9);
            s.start_off = start_off;
            s.note = note_text;
            s.gate = gate;
            if (gate.empty() && every > 1 && for_frames && for_frames < every)
            {
                s.every = every;
                s.for_frames = for_frames;
            }
            engine.add_switch(s);
            guard_dirty = true;
            return {};
        }
    return "no such function";
}

void CorruptionSession::forgetSwitch(uint32_t entry)
{
    std::lock_guard lock(mutex);
    engine.remove_switch(entry);
    guard_dirty = true;
}

constexpr size_t kMostEffects = 64; // the busiest, tried in one go: some ten seconds

std::string CorruptionSession::findEffects()
{
    std::lock_guard lock(mutex);
    return findEffectsLocked();
}

std::string CorruptionSession::findEffectsLocked()
{
    if (!game_loaded)
        return "No game loaded";
    if (effects_asked)
        return {};
    effect_probe.stop();
    effects_asked = true;
    effects_state.looking = true;
    effects_state.tried = effects_state.of = effects_state.different = 0;
    effects_state.news.clear();
    return {};
}

// As in castState: between frames never comes while the game is paused.
void CorruptionSession::probeWhilePaused(std::unique_lock<std::mutex> &lock)
{
    if (effects_posted || !(effects_asked || lines_state.looking || surprise_state.looking || what_state.looking || selves_state.looking || mix_state.looking || looksLooking() || bytes_state.trying || bytes_state.looking) || !is_paused || !is_paused() || !on_emulation)
        return;
    effects_posted = true;
    lock.unlock();
    on_emulation([this] {
        FrameGate::Frame frame(gate);
        std::lock_guard inner(mutex);
        effects_posted = false;
        if (effects_asked)
            effectsStep(std::chrono::milliseconds(80));
        else if (lines_state.looking)
            linesStep(std::chrono::milliseconds(80));
        else if (surprise_state.looking)
            surpriseStep(std::chrono::milliseconds(80));
        else if (what_state.looking)
            whatIfStep(std::chrono::milliseconds(80));
        else if (selves_state.looking)
            selvesStep(std::chrono::milliseconds(80));
        else if (mix_state.looking)
            mixStep(std::chrono::milliseconds(80));
        else if (looksLooking())
            looksStep(std::chrono::milliseconds(80));
        else if (bytes_state.trying)
            tryBytesStep(std::chrono::milliseconds(80));
        else if (bytes_state.looking)
            bytesStep(std::chrono::milliseconds(80));
    });
    lock.lock();
}

EffectsState CorruptionSession::effects()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    return effects_state;
}

std::string CorruptionSession::tryEach(std::vector<FunctionToTry> patches)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    if (patches.empty())
        return "there's nothing to try";
    line_probe.stop();
    lines_state = { .looking = true, .of = patches.size(), .looks = lines_state.looks, .ask = lines_state.ask + 1 };
    lines_asked = std::move(patches);
    return {};
}

TriesState CorruptionSession::triedEach()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    return lines_state;
}

void CorruptionSession::stopTrying()
{
    std::lock_guard lock(mutex);
    line_probe.stop();
    lines_asked.clear();
    lines_state = { .looks = lines_state.looks, .ask = lines_state.ask };
}

// Plays as many frames as fit in the time, by how long the last ones took.
bool CorruptionSession::timedStep(std::chrono::milliseconds time, const std::function<bool(std::span<uint8_t> flags, uint32_t frames)> &step, bool landings)
{
    bool done = false;
    bool lent = landings && tracer.tracing() && !watching_derails;
    if (lent)
        tracer.watch_derails(&derails);
    auto began = std::chrono::steady_clock::now();
    aside([&] { done = step({ code_map.mine().data(), code_map.mine().size() }, effect_frames); }, landings);
    if (lent)
        tracer.watch_derails(nullptr);
    double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    effect_frames = uint32_t(std::clamp(effect_frames * double(time.count()) / std::max(took, 0.1), 4.0, 300.0));
    return done;
}

std::function<std::optional<DerailWatch::Note>()> CorruptionSession::takeLandings()
{
    if (!tracer.tracing())
        return {};
    return [this] { return tracer.take_derail(); };
}

// The ROM without what a rule turned off for a moment (#61, #105): between frames a skipped function's
// return is often still there, and what's tried would play with that function off all along.
std::vector<uint8_t> CorruptionSession::romBeneath() const
{
    std::vector<uint8_t> out(Memory.ROM, Memory.ROM + memory.size(Target::ROM));
    engine.undo_put_backs(out);
    return out;
}

bool CorruptionSession::probeStep(EffectProbe &probe, std::chrono::milliseconds time, bool landings)
{
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    return timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return probe.step(access, bytes, flags, frames); }, landings);
}

void CorruptionSession::linesStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    auto end = [&](const char *news) {
        line_probe.stop();
        lines_state.looking = false;
        lines_state.looks++;
        lines_state.news = news;
    };
    if (!line_probe.looking())
    {
        if (!line_probe.start(access, std::exchange(lines_asked, {}), romBeneath()) ||
            line_probe.of() != lines_state.of)
            end("The game's state couldn't be saved just now. Try again.");
        return;
    }
    line_probe.take_derail = takeLandings();
    bool done = probeStep(line_probe, time, true);
    for (size_t i = lines_state.found.size(); i < line_probe.effects.size(); i++)
        lines_state.found.push_back(std::make_shared<const FunctionEffect>(std::move(line_probe.effects[i])));
    if (done)
        end(lines_state.found.size() < lines_state.of ? "The game goes wrong by itself in the next seconds, so nothing can be told. "
                                                        "Try again in another place."
                                                      : "");
}

std::vector<uint8_t> CorruptionSession::showingNow() const
{
    std::vector<uint8_t> out(byte_effects.size());
    bool any = false;
    for (size_t o = 0; o < out.size(); o++)
        any |= (out[o] = byte_effects[o].worth_it());
    return any ? out : std::vector<uint8_t>{};
}

std::vector<uint8_t> CorruptionSession::ramShowing()
{
    std::lock_guard lock(mutex);
    return showingNow();
}

void CorruptionSession::forgetBytes()
{
    byte_probe.stop();
    bytes_try.stop();
    byte_effects.clear();
    bytes_state = { .looks = bytes_state.looks + 1 };
    bytes_wait = 0;
    bytes_searched.reset();
}

std::string CorruptionSession::findBytes(uint32_t first, uint32_t last)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    byte_probe.stop();
    bytes_first = first, bytes_last = last;
    bytes_state.looking = true;
    bytes_state.settled = bytes_state.of = 0;
    bytes_state.news.clear();
    return {};
}

void CorruptionSession::stopFindingBytes()
{
    std::lock_guard lock(mutex);
    if (!std::exchange(bytes_state.looking, false))
        return;
    byte_probe.stop();
    bytes_wait = 5 * 60 * 60;
    bytes_searched = { 0, UINT32_MAX }; // you said stop: not at once again for another place either
    bytes_state.looks++;
    bytes_state.news.clear();
}

std::string CorruptionSession::tryBytes(uint32_t first, uint32_t last)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    bytes_try.stop();
    bytes_state.trying = true;
    bytes_state.tried = nullptr;
    bytes_state.tried_first = first, bytes_state.tried_last = last;
    return {};
}

BytesState CorruptionSession::bytesFound()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    return bytes_state;
}

// A rule that only picks bytes that do something: found out when none are known, and again now and then, since
// the game has moved on to other places.
void CorruptionSession::bytesForRules()
{
    if (bytes_wait)
        bytes_wait--;
    if (bytes_state.looking || !engine.active())
        return;
    std::optional<std::pair<uint32_t, uint32_t>> place;
    for (auto &r : engine.recipe().rules)
        if (r.enabled && r.showing)
            place = place ? std::pair{ std::min(place->first, r.range.first), std::max(place->second, r.range.last) }
                          : std::pair{ r.range.first, r.range.last };
    // Again after a while; at once for a place that hasn't been looked at.
    if (!place || (bytes_wait && bytes_searched && bytes_searched->first <= place->first && place->second <= bytes_searched->second))
        return;
    if (showingNow().empty())
        note("Finding out which bytes of work RAM do something, for the rule that picks from those");
    byte_probe.stop();
    std::tie(bytes_first, bytes_last) = *place;
    bytes_state.looking = true;
    bytes_state.settled = bytes_state.of = 0;
    bytes_state.news.clear();
}

void CorruptionSession::bytesStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    auto end = [&](const char *news) {
        byte_probe.stop();
        bytes_wait = showingNow().empty() ? 20 * 60 : 5 * 60 * 60; // in frames, for bytesForRules
        bytes_searched = { bytes_first, bytes_last };
        bytes_state.looking = false;
        bytes_state.looks++;
        bytes_state.news = news;
    };
    if (!byte_probe.looking())
    {
        if (!byte_probe.start(access, { Memory.RAM, memory.size(Target::WRAM) }, romBeneath(), bytes_first, bytes_last))
            end("The game's state couldn't be saved just now. Try again.");
        return;
    }
    bool done = timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return byte_probe.step(access, bytes, flags, frames, byte_effects); });
    bytes_state.settled = byte_probe.settled();
    bytes_state.of = byte_probe.of();
    if (done)
        end(!bytes_state.of                          ? "The game reads none of these in the next seconds. Try more of the memory, or another place in the game."
            : bytes_state.settled < bytes_state.of ? "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place."
                                                   : "");
}

void CorruptionSession::tryBytesStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    auto end = [&](std::shared_ptr<const FunctionEffect> found, const char *news) {
        bytes_try.stop();
        bytes_state.trying = false;
        bytes_state.tried = std::move(found);
        bytes_state.looks++;
        bytes_state.news = news;
    };
    if (!bytes_try.looking())
    {
        FunctionToTry t{ bytes_state.tried_first, {}, {}, true };
        for (uint32_t o = bytes_state.tried_first; o <= bytes_state.tried_last; o++)
            t.bytes.push_back(byte_flip(o));
        bytes_try.ram = { Memory.RAM, memory.size(Target::WRAM) };
        bytes_try.all_frames = true;
        if (!bytes_try.start(access, { t }, romBeneath()) || !bytes_try.of())
            end(nullptr, "It couldn't be tried just now. Try again.");
        return;
    }
    if (!probeStep(bytes_try, time))
        return;
    if (bytes_try.effects.empty())
        return end(nullptr, "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place.");
    if (bytes_try.unused)
        return end(nullptr, "The game doesn't read it in the next 2.5 seconds, so changing it does nothing here.");
    end(std::make_shared<const FunctionEffect>(std::move(bytes_try.effects[0])), "");
}

void CorruptionSession::effectsForRules()
{
    if (effects_wait)
        effects_wait--;
    if (effects_wait || effects_asked || !engine.active())
        return;
    auto wants = [](const Rule &r) { return r.enabled && is_function_op(r.op.type) && r.op.showing; };
    auto &rules = engine.recipe().rules;
    if (std::none_of(rules.begin(), rules.end(), wants) ||
        std::any_of(effects_known.begin(), effects_known.end(), [](auto &e) { return shows_and_goes_on(*e.second); }))
        return;
    effects_wait = 1200; // a title screen may have none: again in 20 s
    if (findEffectsLocked().empty())
        note("Finding out which functions show something, for the rule that picks from those");
}

void CorruptionSession::effectsStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    if (!effect_probe.looking())
    {
        std::vector<Function> running;
        for (auto &f : call_log.functions())
            if (f.now && return_byte(f.type) && f.entry < bytes.size() && f.entry < rom.clean().size() &&
                !function_off(f.type, bytes[f.entry], rom.clean()[f.entry]) && !rom.locked_mask().is_hot(Target::ROM, f.entry))
                running.push_back(f);
        std::vector<FunctionToTry> asked;
        for (auto &f : busiest(std::move(running), kMostEffects))
            asked.push_back({ f.entry, { return_byte(f.type) } });
        effects_state.of = asked.size();
        bool any = !asked.empty();
        if (any && effect_probe.start(access, std::move(asked), romBeneath()))
            return;
        effects_asked = effects_state.looking = false;
        effects_state.looks++;
        effects_state.news = any ? "The game's state couldn't be saved just now. Try again."
                                 : "No function is known to run right now. Play a moment and try again.";
        return;
    }
    size_t had = effect_probe.effects.size();
    bool done = probeStep(effect_probe, time);
    size_t different = 0;
    for (size_t i = had; i < effect_probe.effects.size(); i++)
        different += effect_probe.effects[i].kind != FunctionEffect::Nothing;
    for (size_t i = had; i < effect_probe.effects.size(); i++)
        effects_known[effect_probe.effects[i].entry] = std::make_shared<const FunctionEffect>(std::move(effect_probe.effects[i]));
    effects_state.tried = effect_probe.effects.size();
    effects_state.different += different;
    if (!done)
        return;
    effects_asked = effects_state.looking = false;
    effects_state.looks++;
    if (effects_state.tried < effects_state.of)
        effects_state.news = "The game goes wrong by itself in the next seconds, with every function on, so nothing can be "
                             "told. Try again in another place.";
    effect_probe.stop();
}

std::string CorruptionSession::surprise()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    if (rotting.on())
        return "Slow Rot is going";
    if (surprise_state.looking)
        return {};
    line_mix = LineMix();
    surprise_searched = false;
    surprise_state = { .looking = true, .looks = surprise_state.looks };
    surprise_was_on = engine.active();
    if (surprise_recipe != recipe_generation)
        rotting.lines.clear(); // another recipe's
    surprise_recipe = recipe_generation;
    return {};
}

SurpriseState CorruptionSession::surprised()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    auto out = surprise_state;
    out.rot = int(rotting.pace() / 60);
    out.rotted = surprise_recipe == recipe_generation ? rotting.lines.size() : 0;
    out.next = int((rotting.left() + 59) / 60);
    return out;
}

std::string CorruptionSession::rot(int seconds)
{
    std::lock_guard lock(mutex);
    if (seconds <= 0)
    {
        if (rotting.on() && surprise_state.looking)
            surpriseLooked({});
        rotting.stop();
        return {};
    }
    if (!game_loaded)
        return "no game loaded";
    if (!rotting.on())
    {
        if (surprise_state.looking)
            return "it's looking for a surprise just now";
        if (surprise_recipe != recipe_generation)
            rotting.lines.clear(); // another recipe's
        surprise_was_on = engine.active();
        surprise_recipe = recipe_generation;
        surprise_state = { .looks = surprise_state.looks };
    }
    rotting.start(uint32_t(seconds) * 60);
    return {};
}

std::string CorruptionSession::mendRot(bool all)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || surprise_recipe != recipe_generation || rotting.lines.empty())
        return "there's nothing to mend";
    if (all && rotting.on() && surprise_state.looking)
        surpriseLooked({});
    if (all)
        rotting.stop();
    bool any = false;
    do
    {
        auto c = *rotting.last();
        auto &kept = engine.recipe().changes; // one you gave a button, a timer or another value is yours: it stays
        any |= std::find(kept.begin(), kept.end(), c) != kept.end();
        putBack(c);
    } while ((all || !any) && !rotting.lines.empty());
    return any ? "" : "there's nothing to mend: you've made its lines your own, or taken them out";
}

// Between frames, when nothing is being tried: whether it's time for the next line.
void CorruptionSession::rotStep()
{
    if (checking || running_ahead || !surpriseMayGoOn() || !rotting.tick())
        return;
    LineMixConfig one; // measured: ten such lines on top of each other, and 22 of 24 runs still moved
    one.many = 1;
    one.enough = 3;
    one.most = 30;
    one.drowned = 0.4;
    one.gentle_only = true;
    line_mix = LineMix(one);
    surprise_searched = !rotting.search_again();
    surprise_state = { .looking = true, .looks = surprise_state.looks };
}

void CorruptionSession::surpriseLooked(const std::string &news)
{
    line_mix.stop();
    surprise_state.looking = false;
    surprise_state.doing.clear();
    surprise_state.looks++;
    surprise_state.news = news;
}

void CorruptionSession::endSurprise(const std::string &news)
{
    rotting.stop();
    surpriseLooked(news);
}

// Turned off (you, or the guard giving up) or another recipe since: it doesn't start that by itself.
bool CorruptionSession::surpriseMayGoOn()
{
    bool was = std::exchange(surprise_was_on, engine.active());
    if (was && !engine.active())
        endSurprise("Stopped: corruption was turned off.");
    else if (surprise_recipe != recipe_generation)
        endSurprise("Stopped: another recipe is open now.");
    else
        return true;
    return false;
}

bool CorruptionSession::putBack(const Change &c)
{
    auto &kept = engine.recipe().changes;
    if (std::none_of(kept.begin(), kept.end(), [&](const Change &k) { return k == c; }))
        return false; // yours now: another value, a button, a timer
    bool now = engine.change_in(c, memory), in = engine.queued_state(c.at, now, c.value.size()).value_or(now); // found while paused: on its way
    engine.remove_change(c.at);
    guard_dirty = true;
    if (!in)
        return false;
    if (!change_on(c, memory)) // under a skipped function's return: once that's back on
    {
        engine.flip_bytes(Engine::flip_of(c, Engine::Flip::How::Off));
        return true;
    }
    std::vector<std::pair<uint32_t, uint8_t>> back;
    for (size_t i = 0; i < c.was.size(); i++)
        back.push_back({ uint32_t(c.at + i), c.was[i] });
    rom.settle(back);
    return false;
}

// The game's own bytes, not kept clean, and none of the recipe's changes there: also one that's off now.
bool CorruptionSession::lineIsFree(const Change &c, std::span<const uint8_t> now) const
{
    auto &kept = engine.recipe().changes;
    if (c.value.empty() || c.value == c.was || c.at >= now.size() || c.was.size() > now.size() - c.at ||
        std::any_of(kept.begin(), kept.end(), [&](const Change &k) { return changes_overlap(c, k); }))
        return false;
    for (size_t i = 0; i < c.was.size(); i++)
        if (now[c.at + i] != c.was[i] || rom.locked_mask().is_hot(Target::ROM, uint32_t(c.at + i)))
            return false;
    return true;
}

std::vector<Change> CorruptionSession::linesThatMayShow()
{
    std::vector<Change> out;
    auto now = romBeneath();
    std::set<uint32_t> running; // what showed something on the title screen does nothing in the game
    for (auto &f : call_log.functions())
        if (f.now)
            running.insert(f.entry);
    auto flags = code_map.combined().flags();
    for (auto &[entry, e] : effects_known)
    {
        auto body = bodies.find(entry);
        if (!shows_and_goes_on(*e) || body == bodies.end() || !running.count(entry))
            continue;
        auto options = change_options(body->second, rom.clean(), flags, rom_where);
        for (auto &t : line_tries(options))
        {
            auto c = make_change(entry, options[t.option], t.kind, std::move(t.bytes), rom.clean());
            if (lineIsFree(c, now))
                out.push_back(std::move(c));
        }
    }
    Rng rng(random_seed());
    for (size_t i = out.size(); i > 1; i--)
        std::swap(out[i - 1], out[size_t(rng.range(0, int64_t(i) - 1))]);
    out.resize(std::min<size_t>(out.size(), 80));
    return out;
}

void CorruptionSession::surpriseStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    if (!surpriseMayGoOn())
        return;
    auto nothing = [this](const char *news) {
        if (!rotting.on())
            return endSurprise(news);
        rotting.missed();
        surpriseLooked("No line to rot found this time. It looks again; it finds more where more is going on.");
    };
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    if (!line_mix.looking())
    {
        bool wait = false;
        if (!rotting.on()) // the last ones give way
            for (auto &c : std::exchange(surprise_changes, {}))
                wait |= putBack(c);
        if (wait && engine.active())
            return; // the next frame puts it back
        auto lines = linesThatMayShow();
        if (lines.empty())
        {
            if (std::exchange(surprise_searched, true))
                return nothing("Nothing that runs here does something when it's changed. Play on to where more is going on, and try again.");
            surprise_state.doing = "finding out what the functions do";
            findEffectsLocked(); // first; then here again
            return;
        }
        line_mix.beneath = [this](std::span<uint8_t> copy) { engine.undo_put_backs(copy); };
        if (instant.is_enabled())
            line_mix.take_derail = takeLandings(); // it would take back what lands where no code is
        if (!line_mix.start(access, std::move(lines), bytes))
            return nothing("The game's state couldn't be saved just now. Try again.");
        surprise_state.doing = "trying lines";
        return;
    }
    bool done = timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return line_mix.step(access, bytes, flags, frames); }, true);
    surprise_state.doing = line_mix.together() ? "trying a few together"
                                               : "trying lines: " + std::to_string(line_mix.doing()) + " of " +
                                                     std::to_string(line_mix.tried()) + " do something";
    if (!done)
        return;
    // What you kept or changed meanwhile stays yours.
    std::erase_if(line_mix.chosen, [&, now = romBeneath()](const Change &c) { return !lineIsFree(c, now); });
    if (line_mix.chosen.empty() && !std::exchange(surprise_searched, true))
    {
        surprise_state.doing = "finding out what the functions do";
        findEffectsLocked(); // what was found out may be from another place in the game
        return;
    }
    if (line_mix.chosen.empty())
        return nothing("None of the lines tried did something and let the game go on. Try again, or play on first.");
    if (!engine.active())
        dressBefore(); // what's kept of before is of the recipe of then
    if (!has_recipe)
        newRecipeLocked({});
    if (!engine.active())
    {
        engine.set_active(true, random_seed());
        player.stop();
        play_pending.reset();
    }
    auto found = std::move(line_mix.chosen);
    for (auto &c : found)
    {
        c.note = names.label(c.function);
        engine.add_change(c);
        engine.flip_bytes(Engine::flip_of(c, Engine::Flip::How::On));
        char where[16];
        auto at = rom_where.cpu_address(c.at).value_or(c.at);
        snprintf(where, sizeof where, "$%02X:%04X", unsigned(at >> 16), unsigned(at & 0xFFFF));
        surprise_state.what.push_back(std::string(where) + " " + change_words(c, rom.clean(), rom_where.cpu_address(c.at)));
    }
    guard_dirty = true;
    surprise_recipe = recipe_generation; // a new one, when there was none
    surpriseLooked({});
    if (rotting.on())
    {
        note("Slow rot: " + surprise_state.what.back());
        if (auto oldest = rotting.found(std::move(found[0])))
            putBack(*oldest);
        return;
    }
    surprise_changes = std::move(found);
    note("Surprise: " + std::to_string(surprise_changes.size()) + (surprise_changes.size() == 1 ? " line" : " lines") + " of its code changed");
}


std::string CorruptionSession::whatIf(bool more)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    lookWhatIf(more);
    return {};
}

std::string CorruptionSession::whatIfAbout(std::optional<size_t> who)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game loaded";
    if (who && (*who >= cast.size() || cast_state.looking))
        return "they are gone from the list: look again";
    what_probe.stop();
    what_about.reset();
    what_state = { .gallery = what_state.gallery + 1 };
    what_seen.clear();
    if (who)
    {
        what_about = { cast, *who, cast_ram, cast_scroll, cast_sizes, {} };
        what_state.about = *who < cast_state.cast.size() && cast_state.cast[*who].you ? "you" : "character " + std::to_string(*who + 1);
    }
    return {};
}

void CorruptionSession::lookWhatIf(bool more)
{
    what_probe.stop();
    if (!more || what_recipe != recipe_generation) // the pictures so far are of another recipe
    {
        what_seen.clear();
        what_state.found.clear();
        what_state.gallery++;
        what_picker = WhatIfPicker(random_seed());
    }
    if (what_recipe != recipe_generation)
        what_in.clear(); // another recipe's
    what_recipe = recipe_generation;
    what_seen.wrecks = false; // static and black screens aren't worth a picture (#142)
    what_seen.spots = !what_about;
    what_state.looking = true;
    what_state.tried = 0;
    what_state.news.clear();
    what_page = what_state.found.size() + kWhatIfPage;
}

void CorruptionSession::stopWhatIf()
{
    std::lock_guard lock(mutex);
    if (what_state.looking)
        whatIfLooked({});
}

WhatIfState CorruptionSession::whatIfs()
{
    std::unique_lock lock(mutex);
    probeWhilePaused(lock);
    auto out = what_state;
    if (what_recipe == recipe_generation)
        for (auto &c : what_in)
            if (auto &kept = engine.recipe().changes; std::find(kept.begin(), kept.end(), c) != kept.end())
                out.in.push_back(whatIfWords(c));
    return out;
}

std::string CorruptionSession::whatIfWords(const Change &c)
{
    auto name = [&](uint32_t entry) {
        if (auto n = names.label(entry); !n.empty())
            return n;
        char where[16];
        auto at = rom_where.cpu_address(entry).value_or(entry);
        snprintf(where, sizeof where, "$%02X:%04X", unsigned(at >> 16), unsigned(at & 0xFFFF));
        return std::string(where);
    };
    if (auto other = stands_in(c, call_log.functions(), rom_where))
        return name(*other) + " instead of " + name(c.function);
    if (c.kind == ChangeKind::Data)
        return "data at " + name(c.at) + ", " + change_words(c, rom.clean(), {});
    return "in " + name(c.function) + ", " + change_words(c, rom.clean(), rom_where.cpu_address(c.at));
}

void CorruptionSession::whatIfLooked(const std::string &news)
{
    what_probe.stop();
    what_state.looking = false;
    what_state.news = news;
}

std::string CorruptionSession::pickWhatIf(size_t i)
{
    FrameGate::Outside between(gate); // or this frame's end would start the next look before the change is in
    std::lock_guard lock(mutex);
    if (!game_loaded || i >= what_state.found.size())
        return "that picture isn't there any more";
    auto c = what_state.found[i]->idea.change;
    if (what_recipe != recipe_generation)
        return "another recipe is open now: look again";
    if (!lineIsFree(c, romBeneath()))
        return "something else changes that code now";
    if (!engine.active())
        dressBefore(); // what's kept of before is of the recipe of then
    if (!has_recipe)
        newRecipeLocked({});
    if (!engine.active())
    {
        engine.set_active(true, random_seed());
        player.stop();
        play_pending.reset();
    }
    c.note = names.label(c.function);
    engine.add_change(c);
    engine.flip_bytes(Engine::flip_of(c, Engine::Flip::How::On));
    guard_dirty = true;
    what_recipe = recipe_generation; // a new one, when there was none
    what_in.push_back(c);
    what_queued.push_back({ c.at, c.value });
    note("Picked: " + whatIfWords(c));
    lookWhatIf(false); // on top of it
    return {};
}

std::string CorruptionSession::gameKey()
{
    std::lock_guard lock(mutex);
    return game_loaded ? game.sha256 : std::string();
}

std::string CorruptionSession::justPlayed(const fs::path &file, JustPlayed &out)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game is loaded";
    auto m = recorder.take();
    if (!m || m->frames.size() < 180)
        return "play a few seconds first";
    m->game = game;
    if (auto err = write_file_atomic(file, encode_moment(*m)); !err.empty())
        return err;
    out = { game.sha256, rom_file, library_root, user_name() };
    return {};
}

std::string CorruptionSession::turnTo(const std::vector<Change> &changes)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "no game is loaded";
    for (auto &c : changes)
    {
        if (c.value.empty() || c.value.size() != c.was.size() || c.at + c.value.size() > rom.clean().size())
            return "that number isn't in this game";
        if (c.value != c.was)
            if (auto why = changeInTheWay(c, true); !why.empty())
                return why;
        for (auto &k : engine.recipe().changes) // yours, of another length: its other bytes would be nobody's
            if (k.at == c.at && (k.value.size() != c.value.size() || k.kind != c.kind))
                return "another change there is in the way: put that back first";
    }
    bool any = std::any_of(changes.begin(), changes.end(), [](const Change &c) { return c.value != c.was; });
    if (any && !engine.active())
        dressBefore(); // what's kept of before is of the recipe of then
    if (any && !has_recipe)
        newRecipeLocked({});
    if (any && !engine.active())
    {
        engine.set_active(true, random_seed());
        player.stop();
        play_pending.reset();
    }
    for (auto &c : changes)
    {
        auto &kept = engine.recipe().changes;
        auto it = std::find_if(kept.begin(), kept.end(), [&](const Change &k) { return k.at == c.at; });
        if (c.value == c.was)
        {
            Change out = it != kept.end() ? *it : c;
            if (it == kept.end())
                for (size_t i = 0; i < c.value.size(); i++) // out of the recipe, and still in the game
                    out.value[i] = memory.read(Target::ROM, uint32_t(c.at + i));
            else
                engine.remove_change(c.at);
            if (engine.active())
            {
                engine.flip_bytes(Engine::flip_of(out, Engine::Flip::How::Off));
                continue;
            }
            std::vector<std::pair<uint32_t, uint8_t>> back; // nothing flips while corruption is off
            for (size_t i = 0; i < c.was.size(); i++)
                back.push_back({ uint32_t(c.at + i), c.was[i] });
            rom.settle(back);
        }
        else
        {
            Change in = c;
            if (it != kept.end()) // its button, its timer, what it follows and your note stay
            {
                in = *it, in.value = c.value;
                if (in.note.empty() || in.note == "speed" || in.note == "place")
                    in.note = c.note;
            }
            engine.add_change(in);
            if (in.gate.empty() && !in.every) // those go in at their time
                engine.flip_bytes(Engine::flip_of(in, Engine::Flip::How::On));
        }
        guard_dirty = true;
    }
    return {};
}

std::string CorruptionSession::undoWhatIf()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || what_recipe != recipe_generation || what_in.empty())
        return "there's nothing to take back";
    auto c = what_in.back();
    what_in.pop_back();
    auto &kept = engine.recipe().changes;
    if (std::find(kept.begin(), kept.end(), c) == kept.end())
        return "you changed or removed it since, so it stays as it is";
    putBack(c);
    what_queued.push_back({ c.at, c.was });
    lookWhatIf(false);
    return {};
}

// Mostly where that one is, or a body's width around: not the whole scene.
bool CorruptionSession::happensToIt(const FunctionEffect &e) const
{
    if (!what_about)
        return true;
    auto &s = what_about->spot;
    return happens_at(e, s.left, s.top, s.right + what_about->sizes[2], s.bottom + what_about->sizes[3]);
}

void CorruptionSession::whatIfStep(std::chrono::milliseconds time)
{
    if (!game_loaded || checking || running_ahead)
        return;
    if (what_recipe != recipe_generation)
        return whatIfLooked("Stopped: another recipe is open now.");
    std::span<uint8_t> bytes{ Memory.ROM, memory.size(Target::ROM) };
    auto next = [this]() -> std::vector<FunctionToTry> {
        if (what_state.found.size() >= what_page || what_state.tried >= kWhatIfMost)
            return {};
        WhatIfPicker::Game game{ what_functions, bodies, rom.clean(), what_flags, rom_where, rom.locked_mask(),
                                 [this](const Change &c) { return lineIsFree(c, what_rom); } };
        auto idea = what_picker.next(game);
        if (!idea)
            return {};
        what_tried.push_back(*idea);
        return { { idea->change.at, idea->change.value } };
    };
    if (!what_probe.looking())
    {
        if (what_state.tried) // it had no more to try
            return whatIfLooked({});
        what_functions = call_log.functions();
        what_flags = code_map.combined().flags();
        what_rom = romBeneath();
        auto lay = [&](uint32_t at, const std::vector<uint8_t> &bytes) {
            if (at < what_rom.size() && bytes.size() <= what_rom.size() - at)
                std::copy(bytes.begin(), bytes.end(), what_rom.begin() + at);
        };
        if (!engine.active()) // a pick starts it, with all of the recipe's own changes
            for (auto &c : engine.recipe().changes)
                if (c.start_on && !c.after && c.gate.empty() && !c.every)
                    lay(c.stub_at, c.stub), lay(c.at, c.value);
        for (auto &[at, bytes] : what_queued)
            lay(at, bytes);
        what_tried.clear();
        WhatIfPicker::Game game{ what_functions, bodies, rom.clean(), what_flags, rom_where, rom.locked_mask(), {} };
        what_picker.start(game);
        if (what_about)
        {
            auto &a = *what_about;
            std::span<const uint8_t> ram{ Memory.RAM, memory.size(Target::WRAM) };
            auto &one = a.cast[a.who];
            a.spot = spot_of(one, position_of(one, a.ram), position_of(one, ram), a.scroll, SnesCoreAccess::scrolls(), read_sprites(SnesCoreAccess::sprite_table()));
            if (!a.spot.shown)
                return whatIfLooked("It isn't on the screen now. Go where it is, or look for the characters again.");
        }
        what_probe.take_derail = instant.is_enabled() ? takeLandings() : nullptr; // it would take back what lands where no code is
        what_probe.on_base = [this] {
            what_picker.read(data_bytes(what_flags, [this](uint32_t at) { return what_probe.rom_used(at); }));
        };
        what_probe.on_effect = [this, next](FunctionEffect &e) {
            auto &idea = what_tried[what_probe.effects.size() - 1];
            what_state.tried++;
            if (happensToIt(e) && what_seen.take(e))
            {
                what_picker.was_new(idea);
                what_state.found.push_back(std::make_shared<const WhatIfPicture>(WhatIfPicture{ idea, std::make_shared<const FunctionEffect>(e), whatIfWords(idea.change) }));
            }
            e.with = e.without = {};
            what_probe.try_next(next());
        };
        auto first = next();
        if (first.empty())
            return whatIfLooked("Nothing that runs here can be changed. Play until something is going on, and look again.");
        if (!what_probe.start(access, std::move(first), what_rom))
            whatIfLooked("The game's state couldn't be saved just now. Try again.");
        return;
    }
    if (!timedStep(time, [&](std::span<uint8_t> flags, uint32_t frames) { return what_probe.step(access, bytes, flags, frames); }, true))
        return;
    whatIfLooked(!what_state.tried ? "The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place."
                 : what_state.found.empty() && what_about ? "Nothing tried changes it. Show More goes on, or pick another one."
                 : what_state.found.empty() ? "Nothing tried here changes what you see. Play on to where more is going on, and look again."
                                            : "");
}

std::string CorruptionSession::skipFunction(uint32_t entry, int percent)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    auto &rules = engine.recipe().rules;
    size_t i = 0;
    while (i < rules.size() && !skips_function(rules[i], entry))
        i++;
    if (percent <= 0)
    {
        if (i == rules.size())
            return {};
        note("Removed rule " + rules[i].name);
        engine.remove_rule(i);
        rules_generation++;
        return {};
    }
    double share = std::min(percent, 100) / 100.0;
    if (i < rules.size())
    {
        engine.set_rule_enabled(i, true);
        guard_dirty = true;
        engine.set_rule_intensity(i, share);
        return {};
    }
    for (auto &f : call_log.functions())
        if (f.entry == entry)
        {
            if (!return_byte(f.type))
                return "it's called both near and long";
            if (entry >= rom.clean().size() || rom.locked_mask().is_hot(Target::ROM, entry))
                return "that byte can't be changed";
            std::string name = names.label(entry);
            if (name.empty())
            {
                uint32_t at = rom_where.cpu_address(entry).value_or(entry);
                char text[16];
                std::snprintf(text, sizeof text, "$%02X:%04X", at >> 16 & 0xFF, at & 0xFFFF);
                name = text;
            }
            Rule rule = skip_rule(entry, share, "skip " + name);
            if (auto err = validate_rule(rule, memory))
                return *err;
            if (!has_recipe)
                newRecipeLocked({});
            engine.add_rule(rule);
            rules_generation++;
            guard_dirty = true; // a protected function lets its own skip rule in
            note("Added rule " + rule.name);
            return {};
        }
    return "no such function";
}

std::vector<ChangeOption> CorruptionSession::changeOptions(uint32_t entry)
{
    std::lock_guard lock(mutex);
    auto *body = bodyOf(entry);
    if (!game_loaded || !body)
        return {};
    auto flags = code_map.combined().flags();
    return change_options(*body, rom.clean(), flags, rom_where);
}

std::vector<FeedReading> CorruptionSession::changeFeeds(uint32_t entry)
{
    std::lock_guard lock(mutex);
    auto *body = bodyOf(entry);
    if (!game_loaded || !body)
        return {};
    auto flags = code_map.combined().flags();
    std::vector<FeedReading> out;
    for (auto &o : change_options(*body, rom.clean(), flags, rom_where))
        out.push_back(feed_of(o, *body, rom.clean(), flags, rom_where));
    return out;
}

std::vector<Change> CorruptionSession::allChanges() const
{
    auto all = engine.recipe().changes;
    all.insert(all.end(), window_changes.begin(), window_changes.end());
    return all;
}

std::string CorruptionSession::changeInTheWay(const Change &c, bool kept)
{
    for (auto &o : kept ? engine.recipe().changes : allChanges())
    {
        if (!changes_overlap(c, o) || (kept ? o.at == c.at && whole_function(o.kind) == whole_function(c.kind)
                                               : !engine.change_in(o, memory)))
            continue;
        if (!kept && o.at == c.at && o.value.size() == c.value.size())
            continue; // the very same bytes: one takes the other's place whole
        if (o.kind == ChangeKind::Repeat)
            return "it's in the way of the whole function running again: put that back first";
        if (o.kind == ChangeKind::StandIn)
            return "another function runs in its place: put that back first";
        return "another change there is in the way: put that back first";
    }
    return {};
}

std::optional<Change> CorruptionSession::repeatChange(uint32_t entry, int times, std::string &why)
{
    std::lock_guard lock(mutex);
    why.clear();
    auto body = bodies.find(entry);
    if (!game_loaded || body == bodies.end())
        return std::nullopt;
    auto functions = call_log.functions();
    auto f = std::find_if(functions.begin(), functions.end(), [&](const Function &g) { return g.entry == entry; });
    if (f == functions.end())
        return std::nullopt;
    auto all = allChanges();
    TakenBytes taken;
    for (auto &c : all)
    {
        if (c.kind != ChangeKind::Repeat)
            continue;
        if (c.function == entry && repeat_times(c) == times)
        {
            Change again = c; // the stub it has already
            again.hotkey = 0;
            again.every = again.for_frames = 0;
            again.gate = {};
            return again;
        }
        taken.push_back({ c.stub_at, uint32_t(c.stub_at + c.stub.size() - 1) });
    }
    auto flags = code_map.combined().flags();
    for (int tries = 0; tries < 16; tries++)
    {
        auto plan = plan_repeat(*f, body->second, times, rom.clean(), flags, rom_where, rom.locked_mask(), taken);
        if (!plan.change)
        {
            why = plan.why;
            return std::nullopt;
        }
        // Something else may be there by now: another stub that was put back, or corrupted filler.
        auto &c = *plan.change;
        bool free = true, ours = true;
        for (size_t i = 0; i < c.stub.size(); i++)
        {
            uint8_t now = memory.read(Target::ROM, uint32_t(c.stub_at + i));
            free &= now == rom.clean()[c.stub_at + i];
            ours &= now == c.stub[i];
        }
        if (free || ours)
            return plan.change;
        taken.push_back({ c.stub_at, uint32_t(c.stub_at + c.stub.size() - 1) });
    }
    why = "its bank has no unused bytes left for it";
    return std::nullopt;
}

std::vector<StandIn> CorruptionSession::standIns(uint32_t entry, uint64_t seed, size_t most, std::string &why)
{
    std::lock_guard lock(mutex);
    why = "its code isn't known yet: play until it runs";
    if (!game_loaded || !bodies.count(entry))
        return {};
    auto functions = call_log.functions();
    auto f = std::find_if(functions.begin(), functions.end(), [&](const Function &g) { return g.entry == entry; });
    if (f == functions.end())
        return {};
    return stand_ins(*f, functions, bodies, rom.clean(), code_map.combined().flags(), rom_where, rom.locked_mask(), seed, most, why);
}

int CorruptionSession::runsNow(uint32_t entry)
{
    std::lock_guard lock(mutex);
    if (game_loaded)
        for (auto &c : allChanges())
            if (c.kind == ChangeKind::Repeat && c.function == entry && engine.change_in(c, memory))
                return std::max(1, repeat_times(c));
    return 1;
}

std::vector<uint8_t> CorruptionSession::romBytes(uint32_t at, size_t n, bool clean)
{
    std::lock_guard lock(mutex);
    std::vector<uint8_t> out;
    if (!game_loaded)
        return out;
    for (size_t i = 0; i < n && at + i < rom.clean().size(); i++)
        out.push_back(clean ? rom.clean()[at + i] : memory.read(Target::ROM, uint32_t(at + i)));
    return out;
}

// The ROM as it will be after the next frame: a paused game holds what was asked for meanwhile.
std::vector<uint8_t> CorruptionSession::romSoon(uint32_t at, size_t n)
{
    auto out = romBytes(at, n, false);
    std::lock_guard lock(mutex);
    for (auto &f : engine.pending_flips())
        for (size_t i = 0; f.how != Engine::Flip::How::Toggle && i < f.on.size() && i < f.off.size(); i++)
            if (uint32_t b = uint32_t(f.at + i); b >= at && b - at < out.size())
                out[b - at] = f.how == Engine::Flip::How::On ? f.on[i] : f.off[i];
    return out;
}

std::set<uint32_t> CorruptionSession::keptChanges()
{
    std::lock_guard lock(mutex);
    std::set<uint32_t> out;
    for (auto &c : engine.recipe().changes)
        out.insert(c.at);
    return out;
}

std::optional<std::vector<uint8_t>> CorruptionSession::redirectBytes(const ChangeOption &o, uint32_t entry)
{
    std::lock_guard lock(mutex);
    return redirect_bytes(o, entry, rom_where);
}

std::string CorruptionSession::applyChange(const Change &c, bool on)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || !engine.active())
        return "corruption is off";
    if (c.value.empty() || c.value.size() != c.was.size() || c.at + c.value.size() > rom.clean().size())
        return "that change doesn't fit the ROM";
    for (size_t i = 0; i < c.was.size(); i++)
        if (rom.clean()[c.at + i] != c.was[i] || rom.locked_mask().is_hot(Target::ROM, uint32_t(c.at + i)))
            return "those bytes can't be changed";
    if (auto why = changeInTheWay(c, false); !why.empty())
        return why;
    engine.flip_bytes(Engine::flip_of(c, on ? Engine::Flip::How::On : Engine::Flip::How::Off));
    std::erase_if(window_changes, [&](const Change &w) { return w.at == c.at; });
    if (on)
        window_changes.push_back(c); // in play while it's on (#58)
    guard_dirty = true;
    return {};
}

std::string CorruptionSession::tryChange(const Change &c)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || !engine.active())
        return "corruption is off";
    if (c.value.empty() || c.value.size() != c.was.size() || c.at + c.value.size() > rom.clean().size())
        return "that change doesn't fit the ROM";
    for (size_t i = 0; i < c.was.size(); i++)
        if (rom.clean()[c.at + i] != c.was[i] || rom.locked_mask().is_hot(Target::ROM, uint32_t(c.at + i)))
            return "those bytes can't be changed";
    if (auto why = changeInTheWay(c, false); !why.empty())
        return why;
    pending_try = c;
    return {};
}

std::optional<TriedChange> CorruptionSession::lastTry()
{
    std::lock_guard lock(mutex);
    return last_try;
}

// ---------------------------------------------------------------- Kept moments (#47)

namespace
{
std::string seconds_text(double s)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%.1f s", s);
    return buf;
}

std::tm local_now()
{
    std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    return tm;
}

std::string local_time(const char *format)
{
    std::tm tm = local_now();
    char buf[64];
    std::strftime(buf, sizeof buf, format, &tm);
    return buf;
}

// "4 Nov 21.13": a kept moment's default name ends with when.
std::string short_stamp()
{
    std::tm tm = local_now();
    return std::to_string(tm.tm_mday) + local_time(" %b %H.%M");
}
} // namespace

void CorruptionSession::timeJumped(const std::string &why, bool reset)
{
    std::lock_guard lock(mutex);
    leaving(why, false);
    recorder.cut(why);
    player.stop();
    ahead->cancel(rom); // a test of the moment before; what it held is tested from here
    instant.drop();     // the frame start it kept is from before, too
    castJumped();
    RomTracer::forget_state_reads();
    ram_watch.skip();
    if (reset)
    {
        ram_touched = false;
        ram_writes_seen = recorded.work_ram_writes();
    }
}

void CorruptionSession::beforeFrame()
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    if (player.playing())
    {
        if (player.taken_over(access))
        {
            player.stop();
            takeovers++;
            note("You took over: the game is yours from here");
        }
        else if (!player.before_frame(access, rom))
        {
            moments_over++;
            access.set_pads({}); // let go of the moment's buttons; yours come back as you press them
            note("The kept moment is over: the game is yours from here");
        }
    }
    handStep();
    sound_orders().begin_frame();
    recorder.before_frame(access, memory, rom.clean(), access.timeline());
}

void CorruptionSession::keepMoment()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return;
    keep_pending = true;
    if (is_paused && is_paused())
        keepPending(); // the emulation thread is idle: at once, from the frame on screen
}

void CorruptionSession::keepLeft()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    if (!game_loaded || !leftStands())
        return;
    keep_left = true;
    if (is_paused && is_paused())
        keepPending();
}

// It's offered for three minutes of play after the jump: by then it isn't what anyone means.
bool CorruptionSession::leftStands() const
{
    constexpr uint64_t kOffered = 3 * 60 * 60;
    return recorder.left() && recorder.frames_begun() - recorder.left()->at < kOffered;
}

void CorruptionSession::leaving(const std::string &why, bool still_there)
{
    if (player.playing())
        return; // a kept moment played back: it's kept already
    if (!recorder.set_aside(why, still_there ? &memory : nullptr))
        return;
    auto &left = *recorder.left();
    // Another recipe or seed since: the moment is the one's that ran for most of it.
    uint64_t from = left.at - std::min<uint64_t>(left.at, left.moment.frames.size()), most = 0;
    const Dressed *whose = nullptr;
    for (auto &d : dressed)
        if (d.until > from)
        {
            if (d.until - from > most)
                most = d.until - from, whose = &d;
            from = d.until;
        }
    if (whose && most >= left.at - std::min(left.at, from))
    {
        left.moment.recipe = whose->moment.recipe;
        left.moment.recipe_name = whose->moment.recipe_name;
        left.moment.seed = whose->moment.seed;
        left.moment.triggers = whose->moment.triggers;
        left.moment.name = whose->moment.name;
    }
    else
        dressMoment(left.moment);
    left.moment.game = game;
    left.moment.made_by = user_name();
    left.moment.made_at = local_time("%Y-%m-%d %H:%M:%S");
    left.moment.name += ", " + short_stamp();
}

void CorruptionSession::dressBefore()
{
    if (!game_loaded)
        return;
    Dressed d;
    dressMoment(d.moment);
    d.until = recorder.frames_begun();
    dressed.push_back(std::move(d));
    if (dressed.size() > 16)
        dressed.erase(dressed.begin());
}

// The recipe it was made with, and the start of its name.
void CorruptionSession::dressMoment(Moment &m)
{
    m.name = rom_name;
    if (!has_recipe || blankLocked())
        return;
    Recipe played = engine.recipe();
    played.new_seed = false; // a moment is one run: its dice stay (UX-42)
    m.recipe = recipeJson(played);
    m.recipe_name = engine.recipe().name;
    m.seed = engine.recipe().seed;
    m.triggers = triggers_of(engine.recipe(), engine.game_triggers()); // for the explorer (UX-26)
    m.name = m.recipe_name;
}

void CorruptionSession::keepPending()
{
    bool behind = std::exchange(keep_left, false);
    bool now = std::exchange(keep_pending, false);
    // Keep pressed right after a jump means what was there before it (#125).
    constexpr uint64_t kJustJumped = 120;
    if (now && leftStands() && recorder.frames_begun() - recorder.left()->at < kJustJumped)
        behind = true;
    if (behind && recorder.left())
    {
        LeftMoment left = std::move(*recorder.left());
        recorder.left().reset();
        keepThis(left.moment, left.end ? &*left.end : nullptr, left.end.has_value());
        return;
    }
    auto m = recorder.take();
    if (!m)
    {
        keep_exact = false;
        keep_news = "Nothing to keep yet: the game has to run a moment first";
        note(keep_news);
        return;
    }
    m->game = game;
    m->made_by = user_name();
    m->made_at = local_time("%Y-%m-%d %H:%M:%S");
    dressMoment(*m);
    m->name += ", " + short_stamp();
    keepThis(*m, nullptr, true);
}

// `end`: the game as the moment left it, when that isn't now. Not `checkable`: it's gone.
void CorruptionSession::keepThis(Moment &m, const Memories *end, bool checkable)
{
    // Checked before it's kept: played unseen from its keyframe, compared with the game now, or as
    // it was at the moment's end.
    MomentCheck check;
    check.text = "the game had already gone on from somewhere else.";
    if (checkable)
    {
        CheckHooks hooks;
        hooks.as_it_was = end;
        bool tracing = tracer.tracing();
        if (tracing)
        {
            hooks.flags = { code_map.mine().data(), code_map.mine().size() };
            hooks.begin = [this] { tracer.note_jumps(false); };
            hooks.end = [this] { tracer.note_jumps(true); };
        }
        checking = true;
        recorder.hold(true);
        check = check_moment(m, checker, access, memory, rom.clean(), hooks);
        checking = false;
        recorder.hold(false);
        recorder.accept(access.timeline());
        ahead->accept(access.timeline()); // keeping a moment mustn't change when a held change lands
        if (tracing)
            tracer.take_derail(); // the playback's landings happened already
    }

    std::string length = seconds_text(m.seconds());
    if (library_root.empty())
    {
        keep_exact = false;
        keep_news = "It can't be kept: there's no library. Pick one on the Workshop's Sharing page.";
        note(keep_news);
        return;
    }
    auto saved = Library(library_root).save_moment(game, m);
    if (!saved.error.empty())
    {
        keep_exact = false;
        keep_news = "It couldn't be kept: " + saved.error;
        note(keep_news);
        return;
    }
    keeps_made++;
    keep_exact = check.exact;
    std::string since = m.starts.empty() ? std::string() : " (it starts where " + m.starts + ")";
    if (check.exact)
        keep_news = "Kept the last " + length + since + " as \u201c" + m.name + "\u201d: it plays back exactly.";
    else if (!check.played)
        keep_news = "Kept the last " + length + since + " as \u201c" + m.name + "\u201d, but it couldn't be checked: " +
                    check.text;
    else
        keep_news = "Kept the last " + length + since + " as \u201c" + m.name + "\u201d, but it doesn't play back the same: " +
                    check.text + " Play it to see how far it holds.";
    note(check.exact ? "Kept the last " + length + ": it plays back exactly" : "Kept the last " + length + ", but it doesn't play back the same",
         keep_news);
    S9xSetInfoString(check.exact ? "Corruption: moment kept" : "Corruption: moment kept (it doesn't play back the same)");
}

void CorruptionSession::startPending()
{
    if (!play_pending)
        return;
    Moment m = std::move(*play_pending);
    play_pending.reset();
    leaving("a kept moment started playing", true);
    if (surprise_state.looking || rotting.on())
        endSurprise("Stopped: a kept moment started playing.");
    engine.set_active(false); // a playback is what happened then, not the recipe now
    engine.forget_put_backs();
    guard.reset();
    instant.drop();
    std::string name = m.name;
    recorder.cut("a kept moment started playing");
    RomTracer::forget_state_reads();
    ram_watch.skip();
    if (!player.start(std::move(m), access, rom, rom.clean()))
    {
        note("\u201c" + name + "\u201d didn't play: its saved state didn't load");
        moments_failed++;
        return;
    }
    castJumped();
    at_normal = false;
    note("Playing \u201c" + name + "\u201d: press any button to take over");
}

std::vector<MomentInfo> CorruptionSession::moments()
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return {};
    return Library(library_root).list_moments(game);
}

std::string CorruptionSession::playMoment(const fs::path &path)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    std::ifstream in(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    auto m = in || !bytes.empty() ? decode_moment(bytes, error) : std::nullopt;
    if (!m)
        return "It can't be played: " + (error.empty() ? std::string("it can't be read") : error);
    if (!m->game.sha256.empty() && m->game.sha256 != game.sha256)
        return "It was kept on another version of this game (" + (m->game.title.empty() ? m->game.sha256.substr(0, 8) : m->game.title) +
               "), so it wouldn't play back the same";
    play_pending = std::move(*m);
    return {};
}

void CorruptionSession::stopMoment()
{
    std::lock_guard lock(mutex);
    if (play_pending)
        play_pending.reset();
    if (player.playing())
    {
        player.stop();
        note("Stopped the playback: the game is yours from here");
    }
}

SaveResult CorruptionSession::importMoment(const fs::path &file)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return { {}, "no game is loaded" };
    if (library_root.empty())
        return { {}, "there's no library to put it in" };
    std::error_code ec;
    if (auto size = fs::file_size(file, ec); ec || size > (64u << 20))
        return { {}, ec ? "the file can't be read" : "the file is too large to be one" };
    std::ifstream in(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.compare(0, 3, "GIF") == 0)
    {
        auto inside = gif_attachment(bytes);
        if (!inside)
            return { {}, "there's no moment in that GIF. Some chat apps make a new file of a picture: ask for it to be sent as a file" };
        bytes = std::move(*inside);
    }
    std::string error;
    auto m = decode_moment(bytes, error);
    if (!m)
        return { {}, "it isn't a kept moment (" + error + ")" };
    if (!m->game.sha256.empty() && m->game.sha256 != game.sha256)
        return { {}, "it was kept on " + (m->game.title.empty() ? std::string("another game") : m->game.title) + ", not on the version of the game that's loaded" };
    for (auto &have : Library(library_root).list_moments(game))
        if (have.made_at == m->made_at && have.made_by == m->made_by && std::abs(have.seconds - m->seconds()) < 0.06) // the list has tenths
        {
            // Sent twice, or your own. An explorer's finds are all of one time and length, so look inside.
            std::ifstream kept(have.path, std::ios::binary);
            std::string text((std::istreambuf_iterator<char>(kept)), std::istreambuf_iterator<char>()), why;
            if (auto one = decode_moment(text, why); one && same_play(*one, *m))
                return { have.path, {} };
        }
    return Library(library_root).save_moment(game, *m);
}

std::string CorruptionSession::renameMoment(const fs::path &path, const std::string &name, fs::path &now)
{
    std::lock_guard lock(mutex);
    if (name.empty())
        return "A moment needs a name";
    auto saved = Library(library_root).rename_moment(path, name);
    now = saved.path;
    return saved.error;
}

std::string CorruptionSession::deleteMoment(const fs::path &path)
{
    std::lock_guard lock(mutex);
    return Library(library_root).delete_moment(path);
}

std::vector<Library::ExplorationEntry> CorruptionSession::explorations()
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return {};
    return Library(library_root).list_explorations(game);
}

SaveResult CorruptionSession::keepExplored(const fs::path &dir, const Candidate &c, const std::string &moment)
{
    std::lock_guard lock(mutex);
    Recipe recipe = c.recipe;
    recipe.name = moment + ": " + family_name(c.family) + " " + std::to_string(c.id + 1);
    recipe.notes = "Found by the explorer from \u201c" + moment + "\u201d: " + c.what +
                   ". Starts from the moment's start, and changes the same places at the same times.";
    return keepFromMoment(dir / c.moment_file, std::move(recipe));
}

SaveResult CorruptionSession::keepMomentAsRecipe(const fs::path &path)
{
    std::lock_guard lock(mutex);
    std::ifstream in(path, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), why;
    auto m = decode_moment(bytes, why);
    if (!m)
        return { {}, "It can't be read: " + (bytes.empty() ? std::string("the file is gone") : why) };
    Recipe recipe;
    recipe.reset_at_start = false;
    if (!m->recipe.empty())
        if (auto parsed = parse_recipe(m->recipe, {}); parsed.recipe)
            recipe = std::move(*parsed.recipe);
    recipe.name = m->name;
    recipe.notes = "From the kept moment \u201c" + m->name + "\u201d. Starts from its start, and changes the same places in the ROM at the same times.";
    if (std::any_of(recipe.rules.begin(), recipe.rules.end(), [](const Rule &r) { return r.enabled && r.range.target != Target::ROM; }))
        recipe.notes += " Its rules on RAM start over from there, so they hit other places than in the moment.";
    return keepFromMoment(path, std::move(recipe));
}

SaveResult CorruptionSession::keepCause(const fs::path &dir, const CauseAnswer &a)
{
    std::lock_guard lock(mutex);
    std::ifstream in(dir / a.recipe_file, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto parsed = parse_recipe(text, {});
    if (a.recipe_file.empty() || !parsed.recipe)
        return { {}, "Its recipe can't be read" };
    parsed.recipe->patches.clear(); // the moment with only the cause says when each went in (#124)
    parsed.recipe->notes = "What did it: ";
    for (size_t i = 0; i < a.lines.size(); i++)
        parsed.recipe->notes += (i ? "; " : "") + a.lines[i].where + ", " + a.lines[i].change;
    return keepFromMoment(dir / a.moment_file, std::move(*parsed.recipe));
}

SaveResult CorruptionSession::keepFromMoment(const fs::path &file, Recipe recipe)
{
    SaveResult result;
    if (!game_loaded || library_root.empty())
    {
        result.error = library_root.empty() ? "choose a library folder first" : "No game loaded";
        return result;
    }
    std::ifstream in(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string why;
    auto m = decode_moment(bytes, why);
    if (!m)
    {
        result.error = "Its moment can't be read: " + (bytes.empty() ? std::string("the file is gone") : why);
        return result;
    }
    // The places its rules changed, each at its time: their dice would fall elsewhere now that more is known (#124).
    auto exact = exact_recipe(recipe, *m, rom.clean(), code_map.combined().flags(), rom_where, bodies, {}, 1000);
    if (exact.too_many)
    {
        result.error = "It changed the ROM in more than 1000 places, too many for a recipe";
        return result;
    }
    recipe = std::move(exact.recipe);
    if (exact.rolls)
        recipe.notes += " The rule that turns functions off and on again picks others, so that part differs.";
    // A free name, so another one kept from the same moment never overwrites this one.
    Library library(library_root);
    recipe.game = game;
    // The triggers it was found with, if the game has lost or changed them since (UX-26).
    if (auto brought = library.import_triggers(game, triggers_of(recipe, m->triggers), recipe); !brought.error.empty())
    {
        result.error = brought.error;
        return result;
    }
    loadTriggers();
    std::string base = recipe.name;
    for (int n = 2; fs::exists(library.game_dir(game) / "recipes" / (recipe_file_stem(recipe.name) + ".json")); n++)
        recipe.name = base + " " + std::to_string(n);
    auto planned = library.game_dir(game) / "recipes" / (recipe_file_stem(recipe.name) + ".json");
    auto anchor = anchor_path(planned);
    if (auto err = save_anchor(anchor, m->state); err.empty())
        recipe.anchor_state = anchor.filename().string();
    else
        note("Kept without its saved moment: " + err);
    result = library.save_recipe(game, recipe);
    if (result.error.empty())
        note("Kept \u201c" + recipe.name + "\u201d as a recipe");
    return result;
}

std::string CorruptionSession::deleteExploration(const fs::path &dir)
{
    std::lock_guard lock(mutex);
    return Library(library_root).delete_exploration(dir);
}

std::string CorruptionSession::rateExplored(const fs::path &dir, const Candidate &c, std::optional<bool> good)
{
    std::lock_guard lock(mutex);
    if (library_root.empty())
        return "choose a library folder first";
    std::vector<std::string> errors;
    auto all = Library::load_ratings(dir, &errors);
    for (auto &e : errors) // yours, unreadable: saving would lose the ratings in it
        if (e.rfind(Library::ratings_path(dir, user_name()).filename().string(), 0) == 0)
            return "your ratings here can't be read, so they aren't changed: " + e;
    auto &mine = all[recipe_file_stem(user_name())];
    set_rating(mine, c, good, local_time("%Y-%m-%d %H:%M:%S"));
    return Library::save_ratings(dir, user_name(), mine);
}

std::string CorruptionSession::rater()
{
    return recipe_file_stem(user_name());
}

std::string CorruptionSession::keepChange(const Change &c)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (c.value.empty() || c.value.size() != c.was.size() || c.at + c.value.size() > rom.clean().size())
        return "that change doesn't fit the ROM";
    if (auto why = changeInTheWay(c, true); !why.empty())
        return why;
    if (!has_recipe)
        newRecipeLocked({});
    Change kept = c;
    kept.hotkey = std::clamp(kept.hotkey, 0, 9);
    engine.add_change(kept);
    guard_dirty = true;
    return {};
}

void CorruptionSession::forgetChange(uint32_t at)
{
    std::lock_guard lock(mutex);
    engine.remove_change(at);
    guard_dirty = true;
}

std::string CorruptionSession::protectFunction(uint32_t entry, bool on, bool deep)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (!on)
    {
        engine.remove_protect(entry);
        guard_dirty = true;
        return {};
    }
    if (!bodies.count(entry) || bodies.at(entry).code.empty())
        return "its code isn't known yet: play until it runs";
    if (!has_recipe)
        newRecipeLocked({});
    engine.add_protect({ entry, deep });
    guard_dirty = true;
    return {};
}

std::string CorruptionSession::setFunctionName(uint32_t entry, const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    names.set_mine(entry, name);
    guard_dirty = true; // the overlay's hover text shows names
    if (library_root.empty())
        return "Choose a library folder (More) to keep names and share them";
    return Library(library_root).save_names(game, user_name(), names.mine);
}

void CorruptionSession::checkLibrary()
{
    if (library_root.empty() || code_map_reload)
        return;
    Library lib(library_root);
    loadTriggers(); // two small files: someone may have added one, or moved a named area
    auto others = lib.others_stamp(game, user_name());
    if (others != others_seen)
    {
        // Someone else's map, crash map, calls or names changed (a shared library syncing
        // while you play): save ours, then load everyone's again, between frames.
        others_seen = others;
        if (crash_map.unsaved())
            saveCrashMap();
        loadCrashMap();
        code_map_reload = true; // saves ours first, then reloads maps, jumps, calls and names
        note("Picked up what the others learned (shared library)");
    }
    auto recipes = lib.recipes_stamp(game);
    if (recipes != recipes_seen)
    {
        if (!recipes_seen.empty())
            library_generation++;
        recipes_seen = recipes;
    }
    auto conflicts = lib.conflict_copies(game);
    if (conflicts != conflicts_seen)
    {
        conflicts_seen = conflicts;
        if (!conflicts.empty())
            note("The sync kept two versions of " + conflicts.front() +
                 (conflicts.size() > 1 ? " (and " + std::to_string(conflicts.size() - 1) + " more)" : std::string()) +
                 " in the game's folder: look and delete the one you don't want");
    }
}

void CorruptionSession::loadTriggers()
{
    std::vector<std::string> ignored; // a broken entry is left out; the rest work
    engine.set_memory_triggers(library_root.empty() || !game_loaded ? MemoryTriggers{}
                                                                    : Library(library_root).load_triggers(game, ignored));
}

MemoryTriggers CorruptionSession::triggers()
{
    std::lock_guard lock(mutex);
    loadTriggers();
    return engine.game_triggers();
}

ScriptLook CorruptionSession::lookAtScript()
{
    std::lock_guard lock(mutex);
    ScriptLook out;
    if (!has_recipe)
        return out;
    out.text = engine.recipe().script;
    auto &script = engine.trigger_script();
    auto state = engine.script_state();
    if (state.values.size() != script.variables().size() || state.on.size() != script.own_triggers().size())
        state = script.start(); // nothing has run yet
    for (size_t i = 0; i < script.variables().size(); i++)
        out.variables.push_back({ script.variables()[i], state.values[i] });
    for (size_t i = 0; i < script.own_triggers().size(); i++)
        out.triggers.push_back({ script.own_triggers()[i], state.on[i] != 0, state.times[i] });
    return out;
}

std::optional<ScriptError> CorruptionSession::setScript(const std::string &text)
{
    std::lock_guard lock(mutex);
    if (!has_recipe)
        return ScriptError{ 0, "no recipe" };
    ScriptError error;
    if (!TriggerScript::parse(text, error))
        return error;
    engine.set_script(text);
    return std::nullopt;
}

std::vector<TriggerLook> CorruptionSession::lookAtTriggers()
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    std::vector<TriggerLook> out;
    if (!game_loaded)
        return out;
    for (auto &[name, t] : engine.game_triggers())
        out.push_back({ name, t, trigger_reads(t, memory), trigger_true(t, memory) });
    return out;
}

std::optional<uint32_t> CorruptionSession::triggerReads(const MemoryTrigger &trigger)
{
    FrameGate::Outside between(gate);
    std::lock_guard lock(mutex);
    return game_loaded ? trigger_reads(trigger, memory) : std::nullopt;
}

std::string CorruptionSession::saveTrigger(const std::string &was, const std::string &name, const MemoryTrigger &trigger)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    // Everything that can be wrong first, so a rename isn't left with the old condition.
    if (auto err = validate_region_name(name))
        return "A trigger's name follows the rules of an area's: " + *err;
    if (auto err = validate_memory_trigger(trigger, memory))
        return *err;
    Library library(library_root);
    std::vector<std::string> ignored;
    auto there = library.load_triggers(game, ignored);
    if (name != was && there.count(name))
        return "There is already a trigger named " + name + ". Pick another name.";
    size_t followed = 0;
    if (!was.empty() && name != was)
    {
        auto change = library.rename_trigger(game, was, name);
        if (!change.error.empty())
            return change.error;
        engine.rename_trigger(was, name);
        rules_generation++;
        recipesRewritten(library, change.recipes);
        followed = change.recipes.size();
    }
    auto err = library.set_trigger(game, name, trigger);
    loadTriggers();
    if (!err.empty())
        return err;
    if (was.empty())
        note("Made the trigger " + name + " (" + describe_memory_trigger(trigger) + "). A rule's When can wait for it.");
    else if (name != was)
        note("Renamed the trigger " + was + " to " + name + ", updating " + std::to_string(followed) + " recipe(s)");
    else
        note("The trigger " + name + " is now " + describe_memory_trigger(trigger));
    return {};
}

std::string CorruptionSession::deleteTrigger(const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || library_root.empty())
        return "load a game and choose a library folder first";
    auto err = Library(library_root).delete_trigger(game, name);
    loadTriggers();
    if (err.empty())
        note("Deleted the trigger " + name);
    return err;
}

std::vector<std::string> CorruptionSession::triggerUsers(const std::string &name)
{
    std::lock_guard lock(mutex);
    std::vector<std::string> users;
    if (!game_loaded || library_root.empty())
        return users;
    users = Library(library_root).recipes_using_trigger(game, name);
    // The one running, when that isn't in its file (yet).
    if (has_recipe && uses_trigger(engine.recipe(), name) &&
        std::find(users.begin(), users.end(), engine.recipe().name) == users.end())
        users.push_back(engine.recipe().name);
    return users;
}

void CorruptionSession::loadKnobs()
{
    if (library_root.empty())
    {
        if (knobs_of != game.sha256)
            game_knobs = {}, knobs_unkept = false;
        knobs_of = game.sha256;
        return; // those found meanwhile are only in memory
    }
    knobs_of = game.sha256;
    game_knobs = Library(library_root).load_knobs(game, user_name(), rom.clean());
    for (auto &e : game_knobs.errors)
        note("Knobs skipped: " + e);
}

// Another library is open: its knobs, at once, or the next save would write the last one's over them. What was
// found and named without a library comes along.
void CorruptionSession::moveKnobs()
{
    auto had = knobs_unkept ? std::move(game_knobs.mine) : std::vector<Knob>{};
    knobs_unkept = false;
    game_knobs = {};
    loadKnobs();
    if (library_root.empty() || had.empty())
        return;
    for (auto &k : had)
    {
        keepPicture(k, k.picture);
        auto &mine = game_knobs.mine;
        auto it = std::find_if(mine.begin(), mine.end(), [&](const Knob &m) { return m.at == k.at; });
        if (it == mine.end())
            mine.push_back(std::move(k));
        else if (it->name.empty())
            it->name = k.name;
    }
    if (auto err = saveKnobs(); !err.empty())
        note("Couldn't save the knobs: " + err);
}

// Its picture beside the others in the library; without one, where the search left it.
void CorruptionSession::keepPicture(Knob &k, const fs::path &picture)
{
    k.picture = library_root.empty() ? picture.string() : std::string();
    if (library_root.empty() || picture.empty())
        return;
    std::error_code ec;
    auto dir = Library(library_root).knob_pictures(game);
    fs::create_directories(dir, ec);
    fs::copy_file(picture, dir / picture.filename(), fs::copy_options::overwrite_existing, ec);
    if (!ec)
        k.picture = picture.filename().string();
}

std::string CorruptionSession::saveKnobs()
{
    if (library_root.empty())
    {
        knobs_unkept = true;
        return "Choose a library folder (More) to keep knobs and share them";
    }
    auto all = game_knobs.mine;
    all.insert(all.end(), game_knobs.elsewhere.begin(), game_knobs.elsewhere.end());
    return Library(library_root).save_knobs(game, user_name(), all);
}

std::vector<KnobShown> CorruptionSession::knobs()
{
    std::lock_guard lock(mutex);
    std::vector<KnobShown> out;
    if (!game_loaded)
        return out;
    for (auto &k : known_knobs(game_knobs))
    {
        fs::path picture;
        // The name is a file's in our own folder, whatever the shared file says.
        if (auto name = fs::path(k.knob.picture).filename(); !name.empty() && !library_root.empty())
            picture = Library(library_root).knob_pictures(game) / name;
        else if (!name.empty())
            picture = k.knob.picture; // no library: where the search left it
        out.push_back({ std::move(k), std::move(picture) });
    }
    return out;
}

std::string CorruptionSession::foundKnob(const Knob &found, const fs::path &picture)
{
    std::lock_guard lock(mutex);
    if (!game_loaded || !fits(found, rom.clean()))
        return "it isn't one of this game's numbers";
    Knob k = found;
    keepPicture(k, picture);
    auto &mine = game_knobs.mine;
    auto it = std::find_if(mine.begin(), mine.end(), [&](const Knob &m) { return m.at == k.at; });
    if (it != mine.end())
    {
        k.name = it->name; // found again: as it is now, by the name it has
        *it = std::move(k);
    }
    else
        mine.push_back(std::move(k));
    auto err = saveKnobs();
    return library_root.empty() ? std::string() : err; // without a library it is here until the app closes
}

std::string CorruptionSession::nameKnob(const std::vector<uint32_t> &at, const std::string &name)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    for (auto &k : known_knobs(game_knobs))
        if (std::find(at.begin(), at.end(), k.knob.at) != at.end())
        {
            auto &mine = game_knobs.mine;
            auto it = std::find_if(mine.begin(), mine.end(), [&](const Knob &m) { return m.at == k.knob.at; });
            if (it == mine.end()) // somebody else found it: yours too, now that you have a name for it
                it = mine.insert(mine.end(), k.knob);
            it->name = name;
        }
    return saveKnobs();
}

std::string CorruptionSession::forgetKnob(const std::vector<uint32_t> &at)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    std::erase_if(game_knobs.mine, [&](const Knob &k) { return std::find(at.begin(), at.end(), k.at) != at.end(); });
    auto err = saveKnobs();
    return library_root.empty() ? std::string() : err;
}

void CorruptionSession::loadNames()
{
    names = {};
    if (library_root.empty())
        return;
    names = Library(library_root).load_names(game, user_name());
    for (auto &e : names.errors)
        note("Names skipped: " + e);
}

void CorruptionSession::findBodies(const CodeMap &all)
{
    auto calls = call_log.combined();
    uint64_t print = calls.fingerprint() * 0x9E3779B97F4A7C15ULL ^ all.fingerprint();
    if (print == bodies_print)
        return;
    bodies_print = print;
    std::vector<Function> known;
    for (auto &[key, seen] : calls.all())
        known.push_back({ key.target });
    std::sort(known.begin(), known.end(), [](const Function &a, const Function &b) { return a.entry < b.entry; });
    known.erase(std::unique(known.begin(), known.end(),
                            [](const Function &a, const Function &b) { return a.entry == b.entry; }),
                known.end());
    // The clean ROM: what corruption did to the code doesn't move where a function ends.
    bodies = function_bodies(rom.clean(), all.flags(), known, rom_where);
    guard_dirty = true;
}

void CorruptionSession::rebuildGuard()
{
    guard_dirty = false;
    size_t size = memory.size(Target::ROM);
    // Window flips are in play while they're off.
    std::erase_if(window_off, [&](uint32_t e) {
        if (e >= size || e >= rom.clean().size())
            return true;
        // A flip asked for since the last frame hasn't landed yet: go by what it will be.
        bool off = memory.read(Target::ROM, e) != rom.clean()[e];
        return !engine.queued_state(e, off).value_or(off);
    });
    std::erase_if(window_changes, [&](const Change &c) {
        bool on = engine.change_in(c, memory);
        return !engine.queued_state(c.at, on, c.value.size()).value_or(on);
    });
    auto playing = window_off;
    for (auto &c : window_changes)
        if (c.kind != ChangeKind::Data)
            playing.push_back(c.function);
    in_play = functions_in_play(engine.recipe(), playing);
    auto calls = call_log.combined();
    HotMask mask = guard_mask(in_play, bodies, &calls);
    // Your own bytes stay as you made them: the recipe's, and what the window did.
    HotMask own = own_bytes(engine.recipe(), window_off, window_changes);
    // A crash blamed on a change you made goes back to before the game first ran it.
    auto changed_by_you = engine.recipe().changes;
    changed_by_you.insert(changed_by_you.end(), window_changes.begin(), window_changes.end());
    rom_blame.set_changes(changed_by_you);
    for (auto &[first, last] : stub_bytes(changed_by_you)) // a repeat's stub is the function's too (#97)
        for (uint32_t o = first; o <= last; o++)
            mask.add(Target::ROM, o);
    leave_to_skips(mask, engine.recipe().rules); // (#105)
    if (const uint8_t *now = memory.data(Target::ROM))
    {
        auto fix = guard_cleanup(mask, own, rom.clean(), { now, size });
        if (!fix.empty())
        {
            rom.settle(fix);
            note("Guard: put back " + std::to_string(fix.size()) + (fix.size() == 1 ? " byte" : " bytes") +
                 " other corruption had changed in " + guardedBy(fix.front().first));
        }
    }
    engine.set_guarded(mask);

    // The overlay and the hover text.
    function_list.clear();
    for (auto &[entry, body] : bodies)
    {
        if (body.code.empty())
            continue;
        ShownFunction f;
        f.entry = entry;
        f.address = rom_where.cpu_address(entry);
        f.label = names.label(entry);
        f.bytes = body.bytes;
        f.runs = body.runs();
        f.guarded = mask.is_hot(Target::ROM, entry);
        uint8_t now = entry < size ? memory.read(Target::ROM, entry) : 0;
        f.off = entry < rom.clean().size() && now != rom.clean()[entry] && (now == kRts || now == kRtl);
        function_list.push_back(std::move(f));
    }
    std::sort(function_list.begin(), function_list.end(),
              [](const ShownFunction &a, const ShownFunction &b) { return a.entry < b.entry; });
    function_shown = function_marks(function_list, mask, size);
}

std::string CorruptionSession::guardedBy(uint32_t offset) const
{
    // A function in play whose body holds it, else whichever function does.
    const ShownFunction *best = nullptr;
    for (auto &p : in_play)
        if (auto it = bodies.find(p.entry); it != bodies.end() && it->second.contains(offset))
            for (auto &f : function_list)
                if (f.entry == p.entry)
                    best = &f;
    if (!best)
        best = function_at(function_list, offset);
    if (!best)
        return "a function in play";
    std::string where = hex_address(best->entry, Target::ROM);
    if (best->address)
    {
        char cpu[16];
        snprintf(cpu, sizeof cpu, "$%02X:%04X", *best->address >> 16, *best->address & 0xFFFF);
        where = cpu;
    }
    return best->label.empty() ? where : where + " (" + best->label + ")";
}

std::vector<Survivor> CorruptionSession::survivors()
{
    std::lock_guard lock(mutex);
    if (!game_loaded || !memory.data(Target::ROM))
        return {};
    std::span<const uint8_t> now(memory.data(Target::ROM), memory.size(Target::ROM));
    auto flags = code_map.combined();
    return find_survivors(rom_blame, rom.clean(), now, flags.flags(), rom_where);
}

std::vector<Pin> CorruptionSession::pins()
{
    std::lock_guard lock(mutex);
    return engine.recipe().pins;
}

std::string CorruptionSession::pin(const std::vector<uint32_t> &offsets, const std::string &note_text)
{
    std::lock_guard lock(mutex);
    if (!game_loaded)
        return "No game loaded";
    if (!has_recipe)
        newRecipeLocked({});
    std::vector<Pin> pins;
    std::vector<std::pair<uint32_t, uint8_t>> keep;
    for (auto o : offsets)
    {
        if (o >= rom.clean().size() || rom.locked_mask().is_hot(Target::ROM, o))
            continue;
        uint8_t now = memory.read(Target::ROM, o);
        if (now == rom.clean()[o])
            continue; // nothing changed there to keep
        pins.push_back({ o, now, rom.clean()[o], note_text });
        keep.push_back({ o, now });
    }
    if (pins.empty())
        return "Nothing to pin: those bytes are clean";
    engine.add_pins(pins);
    rom.settle(keep); // no rollback undoes it now
    pinChanged();
    return {};
}

void CorruptionSession::unpin(const std::vector<uint32_t> &offsets)
{
    std::lock_guard lock(mutex);
    engine.remove_pins(offsets);
    pinChanged(); // the bytes stay as they are until the next run, watched again from their next change
}

void CorruptionSession::clearPatches()
{
    std::lock_guard lock(mutex);
    forgetPaint(); // its undo would put the patches back
    for (auto t : kAllTargets)
        if (!is_chip(t)) // settings, not paint: Sound's All Back and the Recipe page take those out
            engine.clear_patches(t);
}

std::string CorruptionSession::exportRom(const fs::path &path)
{
    std::vector<uint8_t> image;
    {
        FrameGate::Outside between(gate);
        std::lock_guard lock(mutex);
        if (!game_loaded)
            return "No game loaded";
        image = SnesCoreAccess::rom_image(true);
    }
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(image.data()), std::streamsize(image.size()));
    if (!out)
        return "Couldn't write " + path.string();
    return {};
}

std::string CorruptionSession::exportPatch(const fs::path &path)
{
    std::vector<uint8_t> patch;
    {
        FrameGate::Outside between(gate);
        std::lock_guard lock(mutex);
        if (!game_loaded)
            return "No game loaded";
        if (!rom.changed())
            return "The ROM is as it was: there's nothing to patch";
        patch = bps_patch(rom.clean(), SnesCoreAccess::rom_image(true));
    }
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(patch.data()), std::streamsize(patch.size()));
    out.close();
    if (!out)
        return "Couldn't write " + path.string();
    return {};
}

void CorruptionSession::onFrame()
{
    std::lock_guard lock(mutex);
    std::span<const uint8_t> ram(memory.data(Target::WRAM), memory.size(Target::WRAM));
    ram_watch.look(ram); // what the game did since the last frame (#96)
    recorder.hook_begin();
    if (player.playing())
        player.in_hook(rom); // a kept moment playing back writes what was written then (#47)
    else
    {
        engine.set_held_inputs({ held_keys, access.pads(), {}, take_notes() }); // strength maps (UX-19), notes (#99)
        engine.on_frame(rom);
    }
    recorder.hook_end();
    ram_watch.wrote(ram);
    watchTouched();
    access.note_frame_start();
    if (++frames_since_check >= kBackupCheckFrames)
    {
        frames_since_check = 0;
        maybeBackup();
    }
}

void CorruptionSession::maybeBackup()
{
    size_t size = memory.size(Target::SRAM);
    if (!size)
        return;
    auto now = BackupClock::now();
    uint64_t hash = sram_hash(Memory.SRAM, size);
    if (should_backup(now, last_backup_time, hash, last_backup_hash))
        backupNow("auto");
}

void CorruptionSession::backupNow(const char *reason)
{
    size_t size = memory.size(Target::SRAM);
    if (!game_loaded || !size)
        return;

    auto now = BackupClock::now();
    auto dir = backupDirLocked();
    auto result = write_backup(dir, Memory.SRAM, size, now, reason);
    if (!result.error.empty())
    {
        note("Save backup failed: " + result.error);
        return;
    }
    last_backup_time = now;
    last_backup_hash = sram_hash(Memory.SRAM, size);
    prune_backups(dir, now);
}

void CorruptionSession::note(const std::string &text, const std::string &detail)
{
    message = text;
    message_detail = detail == text ? std::string() : detail;
}
