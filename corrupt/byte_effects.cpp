#include "byte_effects.h"
#include "rng.h"

#include <algorithm>
#include <cmath>

namespace corrupt
{

uint8_t byte_flip(uint32_t offset)
{
    uint32_t h = (offset + 1) * 0x9E3779B1u;
    return uint8_t(1 + (h >> 16) % 255);
}

void ByteProbe::stop()
{
    probe.stop();
    waiting.clear();
    asked = known = 0;
}

void ByteProbe::ask(const std::vector<Group> &groups)
{
    std::vector<FunctionToTry> next;
    for (auto &g : groups)
    {
        FunctionToTry t{ g[0], { byte_flip(g[0]) }, {}, true };
        for (size_t i = 1; i < g.size(); i++)
            t.also.push_back({ g[i], { byte_flip(g[i]) } });
        next.push_back(std::move(t));
    }
    waiting.insert(waiting.end(), groups.rbegin(), groups.rend());
    probe.try_next(std::move(next));
}

bool ByteProbe::start(CoreAccess &core, std::span<uint8_t> ram, std::span<const uint8_t> rom, uint32_t first, uint32_t last)
{
    stop();
    probe = EffectProbe();
    probe.ram = ram;
    probe.all_frames = true; // which ROM bytes are used doesn't matter here
    probe.on_base = [this, first, last] {
        // Those read first at about the same time go together: all are changed just before.
        std::vector<Group> groups;
        std::vector<Group> open{ EffectProbe::kNotRead, Group{} };
        for (uint32_t o = first; o <= last && o < probe.first_read.size(); o++)
        {
            if (probe.first_read[o] == EffectProbe::kNotRead)
                continue;
            asked++;
            auto &g = open[probe.first_read[o]];
            g.push_back(o);
            if (g.size() == together)
                groups.push_back(std::exchange(g, {}));
        }
        for (auto &g : open)
            if (!g.empty())
                groups.push_back(std::move(g));
        Rng rng(1); // all over the memory from the start
        for (size_t i = groups.size(); i > 1; i--)
            std::swap(groups[i - 1], groups[size_t(rng.range(0, int64_t(i) - 1))]);
        ask(groups);
    };
    return probe.start(core, {}, rom);
}

bool ByteProbe::step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames, std::vector<ByteEffect> &into)
{
    into.resize(probe.ram.size());
    probe.on_effect = [&](FunctionEffect &e) {
        auto g = std::move(waiting.back());
        waiting.pop_back();
        e.with = e.without = {}; // thousands of pictures otherwise
        if (g.size() > 1 && e.kind != FunctionEffect::Nothing)
        {
            // Both halves are tried, also when the first does nothing: guessing that it was the other one then
            // was wrong for one byte in 25 on two of six games.
            auto half = g.begin() + long(g.size() / 2);
            return ask({ Group(g.begin(), half), Group(half, g.end()) });
        }
        ByteEffect is;
        is.does = e.kind == FunctionEffect::Nothing   ? ByteDoes::Nothing
                  : e.kind == FunctionEffect::Shows   ? ByteDoes::Shows
                  : e.kind == FunctionEffect::Sound   ? ByteDoes::Sound
                  : e.kind == FunctionEffect::Freezes ? ByteDoes::Stops
                                                      : ByteDoes::Crashes;
        is.apart = uint8_t(std::ceil(std::clamp(e.apart, 0.0, 1.0) * 255));
        for (uint32_t o : g)
            into[o] = is;
        known += g.size();
    };
    bool done = probe.step(core, rom, flags, frames);
    probe.on_effect = {};
    return done;
}

} // namespace corrupt
