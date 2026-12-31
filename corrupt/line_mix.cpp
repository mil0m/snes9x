#include "line_mix.h"
#include "function_change.h"

#include <algorithm>

namespace corrupt
{

namespace
{
FunctionToTry patch_of(const Change &c)
{
    return { c.at, c.value };
}
} // namespace

// The ROM the tries start from: the game's as it is now, less what `beneath` takes off it.
std::vector<uint8_t> LineMix::base(std::span<const uint8_t> rom) const
{
    std::vector<uint8_t> out(rom.begin(), rom.end());
    if (beneath)
        beneath(out);
    return out;
}

bool LineMix::start(CoreAccess &core, std::vector<Change> asked, std::span<const uint8_t> rom)
{
    stop();
    chosen.clear();
    std::erase_if(asked, [&](const Change &c) { return c.value.empty() || c.at >= rom.size() || c.value.size() > rom.size() - c.at; });
    lines = std::move(asked);
    std::vector<FunctionToTry> patches;
    for (auto &c : lines)
        patches.push_back(patch_of(c));
    probe = EffectProbe();
    probe.take_derail = take_derail;
    if (!probe.start(core, std::move(patches), base(rom)))
        return false;
    phase = Phase::Alone;
    return true;
}

void LineMix::stop()
{
    probe.stop();
    lines.clear(), good.clear(), sets.clear();
    alone = looked = 0;
    fallback.reset();
    phase = Phase::Idle;
}

// Sets of different lines, those that show the most first, short of covering the picture.
bool LineMix::begin_sets(CoreAccess &core, std::span<const uint8_t> rom)
{
    std::stable_sort(good.begin(), good.end(), [&](auto &a, auto &b) {
        bool gentle_a = a.second <= cfg.drowned, gentle_b = b.second <= cfg.drowned;
        return gentle_a != gentle_b ? gentle_a : gentle_a ? a.second > b.second : a.second < b.second;
    });
    size_t gentle = size_t(std::count_if(good.begin(), good.end(), [&](auto &g) { return g.second <= cfg.drowned; }));
    size_t pool = std::max(gentle, std::min(good.size(), cfg.many));
    // The first set is the first lines, the next one starts one further on and takes bigger steps.
    for (size_t s = 0; s < cfg.sets && pool; s++)
    {
        std::vector<size_t> set;
        for (size_t i = 0, at = s; i < pool && set.size() < cfg.many; i++, at += 1 + s / pool)
        {
            size_t line = good[at % pool].first;
            if (std::none_of(set.begin(), set.end(), [&](size_t o) { return o == line || changes_overlap(lines[o], lines[line]); }))
                set.push_back(line);
        }
        std::sort(set.begin(), set.end());
        if (std::find(sets.begin(), sets.end(), set) == sets.end())
            sets.push_back(std::move(set));
    }
    // Lines that can't be together at all: one of them alone is still something.
    for (size_t i = 0; i < std::min<size_t>(pool, 2) && cfg.many > 1 && pool > 1; i++)
        sets.push_back({ good[i].first });
    std::vector<FunctionToTry> patches;
    for (auto &set : sets)
    {
        FunctionToTry t = patch_of(lines[set[0]]);
        for (size_t i = 1; i < set.size(); i++)
            t.also.push_back({ lines[set[i]].at, lines[set[i]].value });
        patches.push_back(std::move(t));
    }
    EffectConfig longer;
    longer.frames = cfg.together;
    probe = EffectProbe(longer);
    probe.take_derail = take_derail;
    looked = 0;
    phase = Phase::Together;
    return !patches.empty() && probe.start(core, std::move(patches), base(rom));
}

bool LineMix::step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames)
{
    if (phase == Phase::Idle)
        return true;
    bool done = probe.step(core, rom, flags, frames);
    auto take = [&](size_t set) {
        for (size_t line : sets[set])
            chosen.push_back(lines[line]);
    };
    if (phase == Phase::Alone)
    {
        for (; alone < probe.effects.size(); alone++)
            if (auto &e = probe.effects[alone]; shows_and_goes_on(e) && !e.lands)
                good.push_back({ alone, e.apart });
        if (!done && good.size() < cfg.enough && alone < cfg.most && !(good.empty() && alone >= cfg.hopeless))
            return false;
        if (begin_sets(core, rom))
            return false;
        phase = Phase::Idle;
        return true;
    }
    for (; looked < probe.effects.size() && chosen.empty(); looked++)
    {
        auto &e = probe.effects[looked];
        if (!shows_and_goes_on(e) || e.lands)
            continue;
        if (e.apart <= cfg.drowned)
            take(looked);
        else if (!fallback && !cfg.gentle_only)
            fallback = looked;
    }
    if (chosen.empty() && !done)
        return false;
    if (chosen.empty() && fallback)
        take(*fallback);
    probe.stop();
    phase = Phase::Idle;
    return true;
}

} // namespace corrupt
