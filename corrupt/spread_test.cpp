#include "spread_test.h"
#include "code_map.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace corrupt
{

namespace
{
// The code map's flags are as big as the ROM and swapped twice a step: by blocks, so it is
// fast in every build.
void swap_bytes(uint8_t *a, uint8_t *b, size_t n)
{
    uint8_t block[4096];
    for (size_t at = 0; at < n; at += sizeof block)
    {
        size_t here = std::min(sizeof block, n - at);
        std::memcpy(block, a + at, here);
        std::memcpy(a + at, b + at, here);
        std::memcpy(b + at, block, here);
    }
}
} // namespace

void SpreadTester::cancel(RomKeeper &rom)
{
    rom.close_side();
    running = false;
}

void SpreadTester::stop(Engine &engine, RomKeeper &rom)
{
    if (running)
        cancel(rom);
    engine.set_code_writes(CodeWrites::Land);
    if (!engine.landing())
        engine.repick_stale(rom);
    if (!engine.held().empty())
        engine.land_held(engine.held().back().serial);
}

AheadResult SpreadTester::before_frame(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                                       const AheadHooks &hooks)
{
    if (!cfg.frames || !engine.active() || engine.waiting() || !rom.loaded())
    {
        stop(engine, rom);
        return {};
    }
    engine.set_code_writes(CodeWrites::Hold, cfg.by_default);
    // Rolled back, restarted, edited, or a state loaded: the test is of a game that isn't there
    // any more. What is held now (the engine's snapshots carry it) is tested afresh from here.
    if (running && (flags.size() != now.flags.size() || engine.edits() != edits || engine.current_frame() < last_frame || core.timeline() != timeline))
        cancel(rom);
    auto t0 = std::chrono::steady_clock::now();
    if (!running && !engine.landing())
        engine.repick_stale(rom);
    if (!running && (engine.held().empty() || engine.landing() || !begin(engine, rom, core, flags)))
        return {};

    AheadResult out;
    out.kind = AheadResult::Testing;
    if (auto v = step(engine, rom, core, flags, hooks))
    {
        using Next = ChangeTrial::Next;
        auto next = control ? trial.after_control(*v, engine) : trial.after_run(*v, engine);
        auto repick = [&] {
            engine.repick_held(through, trial.bad_rules(), rom);
            return engine.held_events(through);
        };
        if (next == Next::Repick)
            next = trial.repicked(repick());
        else if (next == Next::Reserve)
        {
            trial.reserved(repick());
            next = Next::Done;
        }
        if (next == Next::Done)
        {
            out = trial.result();
            if (out.kind == AheadResult::Skipped)
                engine.drop_held(through, trial.skipped_rules());
            engine.land_held(through);
            cancel(rom); // the test is over
            count(out);
        }
        else
            begin_run(engine, rom, next == Next::Control);
    }
    last_frame = engine.current_frame();
    timeline = core.timeline();
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

bool SpreadTester::begin(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags)
{
    through = engine.held().back().serial;
    if (!core.save_state_into(start.core))
    {
        engine.land_held(through); // nothing to test from: as before there was a test
        return false;
    }
    start.flags.assign(flags.begin(), flags.end());
    start.engine = engine.fork();
    start.notes = core.notes_waiting();
    start.engine.code_writes = CodeWrites::Drop; // this batch only, not what fires after it
    start.engine.quiet_from = engine.current_frame() + 1;
    start.engine.quiet_target = Target::ROM;
    edits = engine.edits();
    trial.begin(cfg, engine.current_frame() + 1, engine.held_events(through));
    firings_tested++;
    running = true;
    rom.open_side();
    begin_run(engine, rom, false);
    return true;
}

void SpreadTester::begin_run(Engine &engine, RomKeeper &rom, bool without)
{
    control = without;
    now = start;
    now.engine.held = control ? std::vector<HeldFiring>{} : engine.held();
    now.engine.held_bytes.clear();
    now.engine.land_through = control ? 0 : through;
    rom.rewind_side();
    watch.clear();
    RunSpec spec;
    spec.watched = trial.offsets();
    spec.frames = cfg.frames;
    spec.settle_frames = cfg.settle_frames;
    judge.begin(spec, now.engine.frame, now.flags);
}

std::optional<RunVerdict> SpreadTester::step(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                                             const AheadHooks &hooks)
{
    if (!core.save_state_into(real))
        return std::nullopt; // the game's own state comes first: try again next frame
    auto swap = [&] {
        engine.swap_timeline(now.engine);
        rom.swap_side();
        swap_bytes(now.flags.data(), flags.data(), flags.size());
        if (hooks.watch)
            std::swap(*hooks.watch, watch);
    };
    if (hooks.begin)
        hooks.begin();
    core.begin_unseen(); // first: loading a state must not reach the sound either
    if (hooks.take_derail)
        hooks.take_derail(); // the game's: dealt with before this
    swap();
    core.load_state(now.core);
    core.set_notes_waiting(now.notes);
    // As the ROM blame marks the game's changes: the landing watch looks for them.
    rom.on_side_change = [flags](uint32_t o, bool changed) {
        if (o < flags.size())
            flags[o] = changed ? uint8_t((flags[o] & ~codeflag::Touched) | codeflag::Changed)
                               : uint8_t(flags[o] & ~codeflag::Changed);
    };

    std::optional<RunVerdict> verdict;
    for (uint32_t i = 0; i < kFramesPerStep && !verdict; i++)
    {
        core.run_unseen_frame(false);
        auto signals = core.sample();
        if (judge.after_frame(signals, hooks.take_derail ? hooks.take_derail() : std::nullopt, flags))
            verdict = judge.finish(flags);
    }
    if (!verdict)
    {
        core.save_state_into(now.core);
        now.notes = core.notes_waiting();
    }

    swap();
    core.load_state(real);
    core.end_unseen();
    if (hooks.end)
        hooks.end();
    return verdict;
}

} // namespace corrupt
