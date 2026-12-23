#include "state_jump.h"
#include "crash_map.h"

#include <algorithm>
#include <set>

namespace corrupt
{

std::vector<StateTarget> state_targets(const std::vector<StateVariable> &variables, uint32_t first, uint32_t last,
                                       std::optional<uint32_t> site)
{
    std::vector<StateTarget> out;
    std::set<uint32_t> taken;
    for (size_t v = 0; v < variables.size(); v++) // busiest first
    {
        auto &var = variables[v];
        if ((site && var.site != *site) || var.values.empty())
            continue;
        bool big = var.values.rbegin()->first > 0xFF;
        for (auto &slot : var.places)
        {
            StateTarget t{ slot.address, slot.wide && big, v, var.values };
            if (t.address < first || t.address + t.two > last || !taken.insert(t.address).second)
                continue;
            out.push_back(std::move(t));
        }
    }
    std::sort(out.begin(), out.end(), [](auto &a, auto &b) { return a.address < b.address; });
    return out;
}

std::vector<uint32_t> pick_states(const std::vector<StateTarget> &targets, uint32_t n, Rng &rng,
                                  const std::function<bool(uint32_t)> &in_play)
{
    auto group = [&](bool live) {
        std::map<size_t, std::vector<uint32_t>> by;
        for (uint32_t i = 0; i < targets.size(); i++)
            if (!live || in_play(targets[i].address))
                by[targets[i].variable].push_back(i);
        return by;
    };
    std::map<size_t, std::vector<uint32_t>> by;
    if (in_play)
        by = group(true);
    if (by.empty())
        by = group(false);
    std::vector<uint32_t> out;
    std::vector<size_t> round; // the variables not picked from yet this time around
    while (out.size() < n && !by.empty())
    {
        if (round.empty())
            for (auto &[v, slots] : by)
                round.push_back(v);
        size_t r = size_t(rng.range(0, int64_t(round.size()) - 1));
        auto &slots = by[round[r]];
        size_t s = size_t(rng.range(0, int64_t(slots.size()) - 1));
        out.push_back(slots[s]);
        slots.erase(slots.begin() + std::ptrdiff_t(s));
        if (slots.empty())
            by.erase(round[r]);
        round.erase(round.begin() + std::ptrdiff_t(r));
    }
    return out;
}

std::vector<WriteEvent> apply_state_jump(const std::vector<StateTarget> &targets, const std::vector<uint32_t> &picks,
                                         MemoryAccess &mem, Rng &rng, const HotMask *skip)
{
    std::vector<WriteEvent> events;
    size_t size = mem.size(Target::WRAM);
    for (uint32_t pick : picks)
    {
        if (pick >= targets.size())
            continue;
        auto &t = targets[pick];
        if (t.address + t.two >= size)
            continue;
        uint16_t now = uint16_t(mem.read(Target::WRAM, t.address) | (t.two ? mem.read(Target::WRAM, t.address + 1) << 8 : 0));
        auto at = t.values.find(now);
        std::vector<uint16_t> others;
        for (auto &[value, held] : t.values)
            if (value != now && (at == t.values.end() || held.target != at->second.target))
                others.push_back(value);
        if (others.empty())
            continue;
        uint16_t next = others[size_t(rng.range(0, int64_t(others.size()) - 1))];
        // Both bytes or neither: half a value is one the game never held.
        if (skip && (skip->is_hot(Target::WRAM, t.address) || (t.two && skip->is_hot(Target::WRAM, t.address + 1))))
            continue;
        for (uint32_t b = 0; b <= uint32_t(t.two); b++)
        {
            uint8_t was = uint8_t(now >> (8 * b)), is = uint8_t(next >> (8 * b));
            if (was == is)
                continue;
            mem.write(Target::WRAM, t.address + b, is);
            events.push_back({ Target::WRAM, t.address + b, was, is });
        }
    }
    return events;
}

} // namespace corrupt
