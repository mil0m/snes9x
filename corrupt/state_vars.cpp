#include "state_vars.h"

#include <algorithm>
#include <set>

namespace corrupt
{

namespace
{

struct Pair
{
    uint16_t value = 0;
    uint32_t index = 0;
    StateSeen seen;
};

using Place = std::pair<uint32_t, bool>; // address, wide
using Rule = std::pair<int, uint32_t>;   // stride, bias

// X wraps at 64 K; a ROM offset doesn't in practice.
uint32_t wrap(uint32_t v, bool through_pointer)
{
    return v & (through_pointer ? 0xFFFFFFu : 0xFFFFu);
}

} // namespace

void StateLog::note(uint32_t site, const StateObservation &o)
{
    auto &s = sites[site];
    s.through_pointer = o.through_pointer;
    auto &i = s.indexes[o.index];
    i.count++;
    i.target = o.target;
    for (int n = 0; n < o.reads; n++)
    {
        const auto &r = o.read[n];
        // Only the newest read of a place counts: what it held before isn't what picked this.
        bool again = false;
        for (int k = 0; k < n && !again; k++)
            again = o.read[k].address == r.address && o.read[k].wide == r.wide;
        if (again)
            continue;
        auto &seen = s.seen[key(r, o.index)];
        seen.count++;
        seen.steady += r.steady;
    }
    if (s.seen.size() > kPrune)
        make_room(s);
}

void StateLog::make_room(StateSite &s)
{
    for (uint32_t least = 1; s.seen.size() > kPrune / 2; least *= 2)
        std::erase_if(s.seen, [&](const auto &e) { return e.second.count <= least; });
}

void StateLog::merge(const StateLog &other)
{
    for (auto &[site, from] : other.sites)
    {
        auto &to = sites[site];
        to.through_pointer = from.through_pointer;
        for (auto &[index, seen] : from.indexes)
        {
            auto &i = to.indexes[index];
            i.count += seen.count;
            i.target = seen.target;
        }
        for (auto &[k, seen] : from.seen)
        {
            auto &p = to.seen[k];
            p.count += seen.count;
            p.steady += seen.steady;
        }
        if (to.seen.size() > kPrune)
            make_room(to);
    }
}

std::vector<StateVariable> find_state_variables(const StateLog &log, const StateRules &rules)
{
    std::vector<StateVariable> out;
    for (auto &[site, s] : log.all())
    {
        std::map<Place, std::vector<Pair>> places;
        for (auto &[k, seen] : s.seen)
        {
            auto r = StateLog::read_of(k);
            places[{ r.address, r.wide }].push_back({ r.value, StateLog::index_of(k), seen });
        }

        // Which rules each place votes for: those at least two of its values fit.
        std::map<Rule, std::vector<Place>> votes;
        for (auto &[place, pairs] : places)
            for (int stride = 1; stride <= kStateMaxStride; stride++)
            {
                std::map<uint32_t, std::set<uint16_t>> by_bias;
                for (auto &p : pairs)
                    by_bias[wrap(p.index - uint32_t(stride) * p.value, s.through_pointer)].insert(p.value);
                for (auto &[bias, values] : by_bias)
                    if (values.size() >= rules.min_slot_values)
                        votes[{ stride, bias }].push_back(place);
            }

        for (auto &[rule, voters] : votes)
        {
            auto [stride, bias] = rule;
            auto fits = [&, stride = stride, bias = bias](const Pair &p) {
                return wrap(bias + uint32_t(stride) * p.value, s.through_pointer) == p.index;
            };
            // The table the rule's values reach: a jump elsewhere through a shared trampoline
            // says nothing about them.
            uint32_t reach = 0;
            for (auto &place : voters)
                for (auto &p : places.at(place))
                    if (fits(p))
                        reach = std::max(reach, uint32_t(stride) * p.value);
            StateVariable v;
            v.site = site;
            v.through_pointer = s.through_pointer;
            v.stride = stride;
            v.bias = bias;
            for (auto &place : voters)
            {
                StateSlot slot;
                slot.address = place.first;
                slot.wide = place.second;
                uint32_t within = 0, steady = 0;
                for (auto &p : places.at(place))
                {
                    if (wrap(p.index - bias, s.through_pointer) <= reach)
                        within += p.seen.count;
                    if (!fits(p))
                        continue;
                    slot.runs += p.seen.count;
                    slot.held[p.value] += p.seen.count;
                    steady += p.seen.steady;
                }
                if (slot.runs < rules.min_slot_runs || slot.runs < rules.fit * within || steady < rules.steady * slot.runs)
                    continue;
                v.runs += slot.runs;
                for (auto &[value, runs] : slot.held)
                {
                    auto &held = v.values[value];
                    held.runs += runs;
                    if (auto at = s.indexes.find(wrap(bias + uint32_t(stride) * value, s.through_pointer)); at != s.indexes.end())
                        held.target = at->second.target;
                }
                v.slots.push_back(std::move(slot));
            }
            if (v.runs >= rules.min_runs && v.values.size() >= rules.min_values)
                out.push_back(std::move(v));
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.runs > b.runs; });
    return out;
}

} // namespace corrupt
