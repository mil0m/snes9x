#include "crash_guard.h"

#include <algorithm>
#include <cstdio>
#include <set>

namespace corrupt
{

namespace
{

std::string seconds(uint64_t frames)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%.1f s", frames / 60.0);
    return buf;
}

std::string join(const std::vector<std::string> &names)
{
    std::string out;
    for (auto &n : names)
        out += (out.empty() ? "" : ", ") + n;
    return out;
}

} // namespace

void CrashGuard::reset()
{
    ring.clear();
    detector.reset();
    crashes_per_rule.clear();
    last_frame.reset();
    recovering_since.reset();
    consecutive = 0;
    fruitless = 0;
    total = 0;
    manual_pending = false;
    manual_soft_lock = false;
}

GuardOutcome CrashGuard::between_frames(Engine &engine, CoreAccess &core)
{
    checkpointed = false;
    if (!engine.active())
    {
        last_frame.reset();
        return {};
    }

    uint64_t frame = engine.current_frame();
    // Going backwards means the run restarted (re-activated, re-rolled, a new recipe).
    // Standing still does not: after STP or a deadlock the frame hook stops running,
    // and that is exactly when the guard must keep looking.
    if (last_frame && frame < *last_frame)
        reset();
    last_frame = frame;

    std::optional<CrashVerdict> verdict;
    if (manual_pending)
    {
        manual_pending = false;
        uint64_t since = frame > kManualLookback ? frame - kManualLookback : 0;
        verdict = CrashVerdict{ CrashSignal::Manual, frame, since, false,
                                manual_soft_lock ? "marked as soft locked" : "marked as crashed" };
    }
    else
    {
        manual_soft_lock = false;
        verdict = detector.observe(frame, core.sample());
    }

    if (verdict)
    {
        auto out = handle(*verdict, engine, core);
        if (out.kind != GuardOutcome::Nothing)
            return out;
    }

    // Once a frame: while the frame count stands still (the core stuck mid-frame, and nobody
    // asked for it to be caught), more of the same would push out the ones from before it.
    if (ring.empty() || (frame % kCheckpointInterval == 0 && ring.back().frame != frame))
    {
        ring.push_back({ frame, core.save_state(), engine.snapshot(), core.notes_waiting() });
        checkpointed = true;
        while (ring.size() > kDefaultCheckpoints)
            ring.pop_front();
    }

    if (recovering_since && frame >= *recovering_since + kCleanFrames)
    {
        recovering_since.reset();
        consecutive = 0;
        fruitless = 0;
        JournalEntry e;
        e.kind = JournalEntry::Recovered;
        e.frame = frame;
        journal(e, engine);
    }
    return {};
}

std::vector<unsigned> CrashGuard::rule_crashes(const Engine &engine) const
{
    std::vector<unsigned> out;
    for (size_t i = 0; i < engine.recipe().rules.size(); i++)
    {
        auto it = crashes_per_rule.find(engine.rule_id(i));
        out.push_back(it == crashes_per_rule.end() ? 0 : it->second);
    }
    return out;
}

unsigned &CrashGuard::crashes_of(const Engine &engine, uint32_t rule_index)
{
    return crashes_per_rule[engine.rule_id(rule_index)];
}

std::vector<uint32_t> CrashGuard::suspects_between(const Engine &engine, uint64_t after, uint64_t through) const
{
    std::vector<uint32_t> suspects;
    std::set<uint32_t> seen;
    // Newest first, so the rule that wrote last leads the list.
    for (auto it = engine.event_log().rbegin(); it != engine.event_log().rend(); ++it)
    {
        if (it->frame <= after)
            break;
        // A write to the picture lens can't have crashed anything (#88).
        if (it->frame <= through && can_crash(it->write.target) && seen.insert(it->rule_index).second)
            suspects.push_back(it->rule_index);
    }
    return suspects;
}

void CrashGuard::restore(const Checkpoint &cp, Engine &engine, CoreAccess &core)
{
    uint64_t frame = cp.frame;
    core.load_state(cp.state);
    core.set_notes_waiting(cp.notes);
    uint64_t reached = engine.current_frame();
    engine.restore(cp.engine);
    engine.went_back(reached);
    while (!ring.empty() && ring.back().frame > frame)
        ring.pop_back();
    detector.reset();
    last_frame = frame;
}

GuardOutcome CrashGuard::handle(const CrashVerdict &verdict, Engine &engine, CoreAccess &core)
{
    uint64_t back = kRollbackMargin + uint64_t(consecutive) * kStepBackFrames;
    uint64_t target = verdict.since_frame > back ? verdict.since_frame - back : 0;
    uint64_t through = verdict.signal == CrashSignal::Manual ? verdict.frame : verdict.since_frame;

    // The newest checkpoint before the trouble that has corruption to blame after it:
    // rules' writes, or single bytes the game used (the ROM blame).
    const Checkpoint *cp = nullptr;
    std::vector<uint32_t> suspects;
    size_t byte_suspects = 0;
    const bool other = else_wrong && else_wrong();
    auto blame_after = [&](const Checkpoint &c) {
        suspects = suspects_between(engine, c.frame, through);
        byte_suspects = bytes ? bytes->suspects(c.frame, through, verdict.heuristic) : 0;
        return !suspects.empty() || byte_suspects || other;
    };
    for (auto it = ring.rbegin(); it != ring.rend(); ++it)
    {
        if (it->frame > target)
            continue;
        cp = &*it;
        if (blame_after(*cp))
            break;
    }
    if (!cp && !ring.empty())
    {
        cp = &ring.front();
        blame_after(*cp);
    }
    if (!cp)
        return {};
    // A byte you changed yourself is to blame: everything since the game first ran it carries
    // what it did (in RAM, not only the ROM), so go back to before that, as far as the
    // checkpoints reach, and the change is put back from there.
    if (bytes && byte_suspects)
        if (auto first = bytes->own_first_use(cp->frame, through, verdict.heuristic); first && *first <= cp->frame + 1)
        {
            const Checkpoint *before = &ring.front();
            for (auto &c : ring)
                if (c.frame < *first)
                    before = &c;
            if (before->frame < cp->frame)
            {
                cp = before;
                blame_after(*cp);
            }
        }

    if (suspects.empty() && !byte_suspects && !other)
    {
        if (verdict.heuristic)
            return {}; // a calm screen with nothing corrupted is just a calm screen
        for (uint32_t i = 0; i < engine.recipe().rules.size(); i++)
            if (engine.recipe().rules[i].enabled)
                suspects.push_back(i);
    }

    // Last, since it plays the game ahead: a text box or a pause screen isn't a crash. The
    // detector looks again after another full stretch of the same picture.
    if (verdict.signal == CrashSignal::FrozenPicture && still_check && still_check())
        return {};

    consecutive++;
    // Putting changed bytes back for good is progress: there are only so many of them.
    if (!(byte_suspects && bytes->fixes_for_good()))
        fruitless++;
    total++;
    for (auto s : suspects)
        crashes_of(engine, s)++;

    GuardOutcome out;
    out.verdict = verdict;
    out.suspects = suspects;
    for (auto s : suspects)
        out.suspect_names.push_back(engine.recipe().rules[s].name);
    out.restored_frame = cp->frame;
    out.blame_after = cp->frame;
    out.blame_through = through;

    JournalEntry e;
    e.signal = crash_signal_name(verdict.signal);
    e.text = verdict.text;
    e.frame = verdict.frame;
    e.since_frame = verdict.since_frame;
    e.restored_frame = cp->frame;
    e.frames_lost = verdict.frame - cp->frame;
    e.suspects = out.suspect_names;
    e.attempt = consecutive;

    if (fruitless > kMaxAttempts || consecutive > kMaxCrashesInRow)
    {
        restore(*cp, engine, core);
        engine.set_active(false);
        recovering_since.reset();
        last_frame.reset();
        out.kind = GuardOutcome::GaveUp;
        out.summary = "Kept crashing (" + verdict.text + "): corruption turned off";
        out.headline = "Kept crashing: corruption turned off";
        e.kind = JournalEntry::GaveUp;
        journal(e, engine);
        return out;
    }

    if (!suspects.empty())
        out.action = decide(policy, crashes_of(engine, suspects.front()));
    uint64_t restored = cp->frame;
    restore(*cp, engine, core);
    if (byte_suspects)
    {
        auto acted = bytes->act(restored, through, consecutive, verdict.heuristic);
        out.rom_blamed = std::move(acted.offsets);
        engine.took_out(out.rom_blamed);
        out.rom_action = std::move(acted.text);
        e.rom_blamed = out.rom_blamed;
        e.rom_action = out.rom_action;
    }

    for (auto s : suspects)
    {
        switch (decide(policy, crashes_of(engine, s)))
        {
        case ActionKind::Reroll:
        {
            Rng rng(engine.recipe().seed ^ (uint64_t(total) * 0x9e3779b97f4a7c15ULL) ^ (uint64_t(s) + 1));
            engine.reroll_rule(s, rng.next_u64() | 1);
            break;
        }
        case ActionKind::Skip:
            engine.mute_rule_until(s, verdict.frame);
            break;
        case ActionKind::Dampen:
            engine.set_rule_intensity(s, std::max(0.05, engine.recipe().rules[s].intensity * 0.5));
            engine.roll_held_again(s); // what the rollback brought back, too
            break;
        case ActionKind::Disable:
            engine.set_rule_enabled(s, false);
            break;
        }
    }

    recovering_since = restored;
    out.kind = GuardOutcome::RolledBack;
    std::vector<std::string> did;
    if (!suspects.empty())
        did.push_back(action_name(out.action) + std::string(" ") + join(out.suspect_names));
    if (!out.rom_action.empty())
        did.push_back(out.rom_action);
    // A soft lock the player marked (UX-9) is said in their word; everything else is the same.
    bool soft_lock = verdict.signal == CrashSignal::Manual && manual_soft_lock;
    manual_soft_lock = false;
    std::string what = soft_lock ? "Soft lock" : "Crash caught";
    out.summary = what + " (" + verdict.text + "): back " + seconds(verdict.frame - restored) + ", " +
                  (did.empty() ? std::string("no rule to blame") : join(did));
    // The headline says what was done in words: "re-rolled drip", not the policy's "reroll drip".
    std::vector<std::string> done;
    if (!suspects.empty())
    {
        const char *verb = out.action == ActionKind::Reroll ? "re-rolled"
                           : out.action == ActionKind::Skip ? "paused"
                           : out.action == ActionKind::Dampen ? "turned down"
                                                              : "turned off";
        done.push_back(std::string(verb) + " " + join(out.suspect_names));
    }
    if (!out.rom_action.empty())
        done.push_back(out.rom_action);
    out.headline = what + ": went back " + seconds(verdict.frame - restored) +
                   (done.empty() ? std::string() : ", " + join(done));
    e.kind = JournalEntry::Crash;
    e.action = suspects.empty() ? "none" : action_name(out.action);
    journal(e, engine);
    return out;
}

void CrashGuard::journal(JournalEntry e, const Engine &engine)
{
    if (!on_journal)
        return;
    e.recipe = engine.recipe().name;
    e.seed = engine.recipe().seed;
    e.policy = policy_name(policy);
    on_journal(e);
}

} // namespace corrupt
