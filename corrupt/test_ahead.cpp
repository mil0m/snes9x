#include "test_ahead.h"

#include <algorithm>
#include <chrono>

namespace corrupt
{

RunVerdict RunAhead::play(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                          const AheadHooks &hooks, const RunSpec &spec)
{
    uint64_t start = engine.current_frame();
    if (!core.save_state_into(state))
    {
        RunVerdict v;
        v.kind = RunVerdict::Inconclusive;
        return v;
    }
    // In a timeline of its own: the run's log stays out of it (it has room for so many events,
    // and the guard finds its suspects there).
    auto real = engine.fork();
    engine.swap_timeline(real);
    flags_before.assign(flags.begin(), flags.end());
    judge.begin(spec, start, flags);

    engine.quiet_after(spec.quiet_after, Target::ROM);
    if (hooks.begin)
        hooks.begin();
    core.begin_unseen();
    if (hooks.take_derail)
        hooks.take_derail(); // nothing from before counts
    for (bool over = !spec.frames; !over;)
    {
        core.run_unseen_frame(spec.pictures);
        auto signals = core.sample();
        over = judge.after_frame(signals, hooks.take_derail ? hooks.take_derail() : std::nullopt, flags);
    }
    auto v = judge.finish(flags);

    // As it was: the core (still unseen: loading a state must not reach the sound either), the
    // engine, the ROM, the code map.
    core.load_state(state);
    core.end_unseen();
    if (hooks.end)
        hooks.end();
    engine.swap_timeline(real);
    rom.revert_after(start);
    std::copy(flags_before.begin(), flags_before.end(), flags.begin());
    return v;
}

AheadResult InFrameTester::before_frame(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                                        const AheadHooks &hooks)
{
    if (!cfg.frames || !engine.active() || engine.waiting() || !rom.loaded())
        return {};
    uint64_t start = engine.current_frame();
    uint64_t next = start + 1;
    engine.drop_vetoes_through(start); // those frames have run for real
    // The next frame's writes by rules that are tested; the others' just happen, in the runs too.
    auto preview = [&] {
        auto events = engine.preview_next(rom, Target::ROM);
        std::erase_if(events, [&](const LoggedEvent &e) { return !cfg.tests(engine.recipe().rules[e.rule_index]); });
        return events;
    };
    auto planned = preview();
    if (planned.empty())
        return {};

    auto t0 = std::chrono::steady_clock::now();
    firings_tested++;
    ChangeTrial trial;
    trial.begin(cfg, next, std::move(planned));
    auto play = [&] {
        RunSpec spec;
        spec.watched = trial.offsets();
        spec.quiet_after = next; // this firing only, not the ones after it
        spec.frames = cfg.frames;
        spec.settle_frames = cfg.settle_frames;
        return runner.play(engine, rom, core, flags, hooks, spec);
    };
    using Next = ChangeTrial::Next;
    for (auto step = Next::Run; step != Next::Done;)
        switch (step)
        {
        case Next::Run: step = trial.after_run(play(), engine); break;
        case Next::Control:
        {
            engine.veto(next, Target::ROM, trial.offsets());
            auto control = play();
            engine.drop_vetoes_through(next);
            step = trial.after_control(control, engine);
            break;
        }
        case Next::Repick: step = trial.repicked(preview()); break;
        case Next::Reserve:
            trial.reserved(preview());
            step = Next::Done;
            break;
        case Next::Done: break;
        }
    auto out = trial.result();
    if (out.kind == AheadResult::Skipped)
        engine.veto(next, Target::ROM, out.skipped);
    count(out);
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

} // namespace corrupt
