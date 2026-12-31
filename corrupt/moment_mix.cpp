#include "moment_mix.h"

#include <algorithm>

namespace corrupt
{

namespace
{
constexpr uint32_t kStackFrom = 0x1E00, kStackTo = 0x2000; // where games keep it: another moment's return addresses only crash
}

void MixPicker::start(std::span<const uint8_t> a, std::span<const uint8_t> b, std::span<const uint32_t> reads)
{
    now.assign(a.begin(), a.end()), then.assign(b.begin(), b.end());
    then.resize(now.size());
    places.clear();
    for (uint32_t o : reads)
        if (o < now.size() && now[o] != then[o] && (o < kStackFrom || o >= kStackTo))
            places.push_back(o);
}

std::optional<MixPiece> MixPicker::next()
{
    for (int i = 0; i < 400 && !places.empty(); i++)
    {
        uint32_t size = kSizes[size_t(rng.range(0, std::ssize(kSizes) - 1))], in = places[size_t(rng.range(0, int64_t(places.size()) - 1))];
        if (!hot.empty() && rng.range(0, 1)) // a part of one that showed something, or more around it
        {
            auto [at, was] = hot[size_t(rng.range(0, int64_t(hot.size()) - 1))];
            auto first = std::lower_bound(places.begin(), places.end(), at), last = std::lower_bound(places.begin(), places.end(), at + was);
            size = rng.range(0, 1) ? std::max<uint32_t>(was / 4, kSizes[0]) : std::min<uint32_t>(was * 4, kSizes[std::size(kSizes) - 1]);
            if (first != last)
                in = first[rng.range(0, last - first - 1)];
        }
        uint32_t at = in / size * size, end = std::min<uint32_t>(at + size, uint32_t(now.size()));
        if (!tried.insert({ at, size }).second)
            continue;
        MixPiece p{ at, { now.begin() + at, now.begin() + end }, { then.begin() + at, then.begin() + end } };
        for (uint32_t o = std::max(at, kStackFrom); o < std::min(end, kStackTo); o++) // a big one goes around the stack
            p.value[o - at] = p.was[o - at];
        return p;
    }
    return std::nullopt;
}

} // namespace corrupt
