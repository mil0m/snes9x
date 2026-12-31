#include "write_watch.h"

#include <algorithm>

namespace corrupt
{

void WriteWatch::wrote(uint32_t at, bool in_rom, uint32_t was, uint32_t now)
{
    auto it = std::find_if(list.begin(), list.end(), [&](const Writer &w) { return w.at == at && w.in_rom == in_rom; });
    if (it == list.end())
    {
        if (list.size() >= kMostWriters)
            return;
        list.push_back({ .at = at, .in_rom = in_rom });
        it = list.end() - 1;
    }
    it->times++;
    it->last = frames;
    if (was == now && it->changes)
        return; // the last real change says more
    it->changes += was != now;
    it->was = was, it->now = now;
    it->before.clear();
    size_t ran_so_far = std::min(ring_at, ring.size());
    for (size_t i = 1; i <= ran_so_far && it->before.size() < kBefore; i++)
    {
        uint32_t o = ring[(ring_at - i) % ring.size()];
        if (o != at && std::find(it->before.begin(), it->before.end(), o) == it->before.end())
            it->before.push_back(o);
    }
}

std::vector<Writer> WriteWatch::writers() const
{
    auto out = list;
    std::stable_sort(out.begin(), out.end(), [](const Writer &a, const Writer &b) {
        return a.changes != b.changes ? a.changes > b.changes : a.times > b.times;
    });
    return out;
}

} // namespace corrupt
