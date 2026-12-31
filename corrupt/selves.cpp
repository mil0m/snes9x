#include "selves.h"
#include "cast_hold.h"

#include <algorithm>

namespace corrupt
{

namespace
{
constexpr long kBefore = 64, kAfter = 128; // bytes around the position: the largest records seen are 256 long, with it near the start

const Mover *place_of(const CastMember &c, bool down)
{
    return best_place(down ? c.y : c.x);
}
} // namespace

std::vector<uint32_t> fields_of(const std::vector<CastMember> &cast, size_t who, std::span<const uint32_t> reads, size_t ram_size)
{
    std::vector<uint32_t> out;
    bool down = who < cast.size() && cast[who].x.empty();
    auto mine = who < cast.size() ? place_of(cast[who], down) : nullptr;
    if (!mine)
        return out;
    std::set<uint32_t> places;
    std::vector<long> others;
    for (auto &c : cast)
    {
        for (auto *list : { &c.x, &c.y })
            for (auto &m : *list)
                for (int i = 0; i < m.width; i++)
                    places.insert(m.offset + uint32_t(i));
        if (auto p = place_of(c, down); p && p->offset != mine->offset)
            others.push_back(long(p->offset));
    }
    long here = long(mine->offset);
    for (uint32_t o : reads)
        if (o < ram_size && long(o) >= here - kBefore && long(o) < here + kAfter && !places.count(o) &&
            std::none_of(others.begin(), others.end(), [&](long p) { return std::abs(long(o) - p) < std::abs(long(o) - here); }))
            out.push_back(o);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void SelvesPicker::start(const std::vector<CastMember> &cast, size_t who, std::span<const uint32_t> reads, std::span<const uint8_t> ram)
{
    at = fields_of(cast, who, reads, ram.size());
    is.clear();
    planned.clear();
    bool down = who < cast.size() && cast[who].x.empty();
    std::vector<SelfTry> theirs, steps;
    for (uint32_t o : at)
    {
        uint8_t now = ram[o];
        is.push_back(now);
        long far = long(o) - long(place_of(cast[who], down)->offset);
        for (size_t i = 0; i < cast.size(); i++)
            if (auto p = place_of(cast[i], down); p && i != who && long(p->offset) + far >= 0 && size_t(long(p->offset) + far) < ram.size())
                theirs.push_back({ SelfTry::Theirs, o, now, ram[size_t(long(p->offset) + far)], i });
        steps.push_back({ SelfTry::Step, o, now, uint8_t(now + 1), 0 });
        steps.push_back({ SelfTry::Step, o, now, uint8_t(now - 1), 0 });
    }
    for (auto *list : { &steps, &theirs }) // theirs come first: planned is taken from its end
    {
        for (size_t i = list->size(); i > 1; i--)
            std::swap((*list)[i - 1], (*list)[size_t(rng.range(0, int64_t(i) - 1))]);
        planned.insert(planned.end(), list->begin(), list->end());
    }
}

std::optional<SelfTry> SelvesPicker::next()
{
    while (!planned.empty())
    {
        auto t = planned.back();
        planned.pop_back();
        if (fresh(t))
            return t;
    }
    for (int i = 0; i < 200 && !at.empty(); i++)
    {
        size_t n = size_t(rng.range(0, int64_t(at.size()) - 1));
        if (!hot.empty() && rng.range(0, 1))
        {
            auto h = std::next(hot.begin(), long(rng.range(0, int64_t(hot.size()) - 1)));
            if (auto it = std::find(at.begin(), at.end(), *h); it != at.end())
                n = size_t(it - at.begin());
        }
        SelfTry t{ SelfTry::Chance, at[n], is[n], uint8_t(rng.range(0, 255)), 0 };
        if (fresh(t))
            return t;
    }
    return std::nullopt;
}

} // namespace corrupt
