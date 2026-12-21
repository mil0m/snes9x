#include "change_tester.h"
#include "code_map.h"
#include "rng.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace corrupt
{

bool AheadConfig::tests(const Rule &rule) const
{
    return frames && rule.enabled && is_code_memory(rule.range.target) && rule.when.type != TriggerType::AtLoad &&
           rule.test_first.value_or(by_default);
}

bool AheadConfig::tests_any(const Recipe &recipe) const
{
    return std::any_of(recipe.rules.begin(), recipe.rules.end(), [this](const Rule &r) { return tests(r); });
}

AheadConfig ahead_config(const Recipe &recipe, bool enabled)
{
    AheadConfig c;
    double seconds = recipe.test_first.value_or(kTestFirstSeconds);
    c.by_default = seconds > 0;
    if (!enabled)
        c.frames = 0;
    else if (c.by_default)
        c.frames = std::max(1u, uint32_t(std::lround(seconds * 60)));
    return c;
}

namespace
{

// Only what can be told in a few seconds with nobody at the controls.
DetectorConfig definite_only()
{
    DetectorConfig c;
    c.nmi_off_frames = 0;
    c.frozen_frames = 0;
    c.black_frames = 0;
    return c;
}

std::string seconds_in(uint32_t frames)
{
    char buf[32];
    snprintf(buf, sizeof buf, " %.1f s in", frames / 60.0);
    return buf;
}

std::vector<uint32_t> offsets_of(const std::vector<LoggedEvent> &events)
{
    std::vector<uint32_t> o;
    for (auto &e : events)
        o.push_back(e.write.offset);
    return o;
}

} // namespace

void RunJudge::begin(const RunSpec &s, uint64_t at, std::span<uint8_t> flags)
{
    spec = s;
    start = at;
    verdict = {};
    seen.assign(spec.watched.size(), false);
    seen_count = 0;
    last_first_use = 0;
    detector.set_config(definite_only());
    for (uint32_t o : spec.watched)
        if (o < flags.size())
            flags[o] &= uint8_t(~codeflag::Touched);
}

bool RunJudge::after_frame(const FrameSignals &signals, const std::optional<DerailWatch::Note> &note,
                           std::span<const uint8_t> flags)
{
    auto &v = verdict;
    auto &watched = spec.watched;
    uint32_t f = ++v.frames;
    if (spec.pictures)
        v.pictures.push_back(signals.picture_valid ? signals.picture_hash : v.pictures.empty() ? 0 : v.pictures.back());
    for (size_t i = 0; i < watched.size(); i++)
        if (!seen[i] && watched[i] < flags.size() && (flags[watched[i]] & codeflag::Touched))
        {
            seen[i] = true;
            seen_count++;
            last_first_use = f;
        }
    if (note)
    {
        for (uint32_t o : note->culprits)
            if (std::find(watched.begin(), watched.end(), o) != watched.end())
                v.culprits.push_back(o);
        bool ours = !v.culprits.empty();
        v.kind = ours ? RunVerdict::Crashed : RunVerdict::Inconclusive;
        v.guilty = v.used = ours;
        v.text = std::string(landing_text(note->kind)) + " at " + describe_pc(note->pc) + seconds_in(f);
        return true;
    }
    if (auto crash = detector.observe(start + f, signals))
    {
        v.kind = RunVerdict::Crashed;
        v.text = crash->text + seconds_in(f);
        return true;
    }
    // Every watched byte has been used and held up a while: that's the answer.
    if (!watched.empty() && seen_count == watched.size() && f >= last_first_use + spec.settle_frames)
        return true;
    return f >= spec.frames;
}

RunVerdict RunJudge::finish(std::span<const uint8_t> flags)
{
    for (uint32_t o : spec.watched)
    {
        bool u = o < flags.size() && (flags[o] & codeflag::Touched);
        verdict.used = verdict.used || u;
        if (!u && std::find(verdict.culprits.begin(), verdict.culprits.end(), o) == verdict.culprits.end())
            verdict.unused.push_back(o);
    }
    return std::move(verdict);
}

void ChangeTrial::begin(const AheadConfig &c, uint64_t k, std::vector<LoggedEvent> planned)
{
    *this = {};
    cfg = c;
    key = k;
    plan = std::move(planned);
}

std::vector<uint32_t> ChangeTrial::offsets() const
{
    return offsets_of(plan);
}

ChangeTrial::Next ChangeTrial::after_run(const RunVerdict &v, Engine &engine)
{
    out.runs++;
    if (v.kind == RunVerdict::Crashed && !v.guilty && v.used)
    {
        if (!baseline_crashes)
        {
            crashed = v;
            return Next::Control;
        }
        return decide(!*baseline_crashes, v, engine); // guilty when only the changed run fell over
    }
    return decide(v.kind == RunVerdict::Crashed && v.guilty, v, engine);
}

ChangeTrial::Next ChangeTrial::after_control(const RunVerdict &v, Engine &engine)
{
    out.runs++;
    baseline_crashes = v.kind == RunVerdict::Crashed;
    return decide(!*baseline_crashes, crashed, engine);
}

ChangeTrial::Next ChangeTrial::decide(bool guilty, const RunVerdict &v, Engine &engine)
{
    auto &rules = engine.recipe().rules;
    bool last = attempt + 1 >= cfg.tries;
    if (!guilty)
    {
        bool dormant = attempt > 0 && v.kind == RunVerdict::Survived && !v.used;
        if (!dormant || last)
        {
            out.untried = v.unused;
            out.written = offsets();
            out.kind = attempt ? AheadResult::Rerolled : AheadResult::Kept;
            return Next::Done;
        }
        if (reserve.empty())
            for (uint32_t i : bad)
                if (i < rules.size())
                    reserve.push_back({ i, rules[i].salt });
        return roll(engine);
    }
    out.failure = v.text;
    // Whose picks: the rules that wrote the bytes a landing blamed, or every rule that wrote.
    now_bad.clear();
    for (auto &e : plan)
        if (v.culprits.empty() || std::find(v.culprits.begin(), v.culprits.end(), e.write.offset) != v.culprits.end())
            now_bad.insert(e.rule_index);
    for (uint32_t i : now_bad)
        if (bad.insert(i).second && i < rules.size())
            bad_names += (bad_names.empty() ? "" : ", ") + rules[i].name;
    if (!last)
        return roll(engine);
    if (!reserve.empty())
    {
        // A pick that didn't crash, if untried, beats none.
        for (auto [i, salt] : reserve)
            engine.reroll_rule(i, salt);
        return Next::Reserve;
    }
    // Skip those rules' writes this time; the others go ahead.
    for (auto &e : plan)
        (now_bad.count(e.rule_index) ? out.skipped : out.written).push_back(e.write.offset);
    out.kind = AheadResult::Skipped;
    return Next::Done;
}

// Another pick: the guilty rules roll again, as the guard's re-roll does.
ChangeTrial::Next ChangeTrial::roll(Engine &engine)
{
    for (uint32_t i : bad)
    {
        Rng rng = Rng::for_firing(engine.recipe().seed ^ 0x7E57A11EADULL, i, key * 8 + attempt);
        engine.reroll_rule(i, rng.next_u64() | 1);
    }
    out.rerolls++;
    attempt++;
    return Next::Repick;
}

ChangeTrial::Next ChangeTrial::repicked(std::vector<LoggedEvent> planned)
{
    plan = std::move(planned);
    if (!plan.empty())
        return Next::Run;
    out.kind = AheadResult::Rerolled; // the new picks don't fire this time
    return Next::Done;
}

void ChangeTrial::reserved(std::vector<LoggedEvent> planned)
{
    plan = std::move(planned);
    out.written = out.untried = offsets();
    out.kind = AheadResult::Rerolled;
}

AheadResult ChangeTrial::result() const
{
    AheadResult r = out;
    if (r.kind == AheadResult::Rerolled)
    {
        r.summary = "Tested ahead: " + bad_names + " crashed the game (" + r.failure + "), so it rolled again" +
                    (r.written.empty()                     ? ""
                     : r.untried.size() < r.written.size() ? " and the new pick holds up"
                                                           : " (the new pick isn't used yet, so it goes in untried)");
        r.headline = "Tested ahead: " + bad_names + " would crash, so it picked again";
    }
    else if (r.kind == AheadResult::Skipped)
    {
        r.summary = "Tested ahead: every pick of " + bad_names + " crashed the game (the last " + r.failure +
                    "), so it's skipped this time";
        r.headline = "Tested ahead: " + bad_names + " would crash every time, so it's skipped this time";
    }
    return r;
}

} // namespace corrupt
