#include "echo.h"
#include "crash_map.h"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace corrupt
{

bool echo_suits(Target t)
{
    switch (t)
    {
    case Target::WRAM:
    case Target::SRAM:
    case Target::VRAM:
    case Target::OAM:
    case Target::CGRAM:
    case Target::ARAM: return true;
    case Target::ROM: // only corruption changes these: an echo would only undo other rules
    case Target::PICTURE:
    case Target::SOUND:
    case Target::CPU: return false;
    }
    return false;
}

void EchoLog::observe(const MemoryAccess &mem, const AddressRange &range, uint64_t frame, uint32_t keep)
{
    bool same = place.target == range.target && place.first == range.first && place.last == range.last;
    if (!same || (!kept.empty() && kept.back()->frame + 1 != frame))
        kept.clear();
    place = range;

    auto now = std::make_shared<Past>();
    now->frame = frame;
    const Past *before = kept.empty() ? nullptr : kept.back().get();
    const uint8_t *raw = mem.data(range.target);
    size_t size = mem.size(range.target);
    for (uint64_t start = range.first; start <= range.last && start < size; start += kPage)
    {
        size_t n = size_t(std::min<uint64_t>({ kPage, range.last - start + 1, size - start }));
        size_t i = now->pages.size();
        const Page *old = before && i < before->pages.size() ? before->pages[i].get() : nullptr;
        if (raw && old && std::memcmp(raw + start, old->data(), n) == 0)
        {
            now->pages.push_back(before->pages[i]);
            continue;
        }
        Page page{};
        if (raw)
            std::memcpy(page.data(), raw + start, n);
        else
            for (size_t k = 0; k < n; k++)
                page[k] = mem.read(range.target, uint32_t(start + k));
        if (old && page == *old)
            now->pages.push_back(before->pages[i]);
        else
            now->pages.push_back(std::make_shared<const Page>(page));
    }
    kept.push_back(std::move(now));
    while (kept.size() > size_t(keep) + 1)
        kept.pop_front();
}

const EchoLog::Past *EchoLog::past(uint64_t frame) const
{
    if (kept.empty() || frame < kept.front()->frame || frame > kept.back()->frame)
        return nullptr;
    return kept[size_t(frame - kept.front()->frame)].get();
}

std::optional<uint8_t> EchoLog::at(uint64_t frame, uint32_t offset) const
{
    auto *p = past(frame);
    if (!p || offset < place.first || offset > place.last)
        return std::nullopt;
    uint32_t i = offset - place.first;
    if (i / kPage >= p->pages.size())
        return std::nullopt;
    return (*p->pages[i / kPage])[i % kPage];
}

size_t EchoLog::pages() const
{
    std::unordered_set<const Page *> different;
    for (auto &p : kept)
        for (auto &page : p->pages)
            different.insert(page.get());
    return different.size();
}

std::vector<WriteEvent> apply_echo(const EchoLog &log, uint64_t then, const Area &area, MemoryAccess &mem,
                                   const HotMask *skip, const Shape *within)
{
    std::vector<WriteEvent> events;
    if (!log.has(then))
        return events;
    size_t size = mem.size(area.target);
    for (uint32_t k = 0; k < area.cells(); k++)
    {
        uint32_t p = area.cell(k);
        if (p >= size || (skip && skip->is_hot(area.target, p)) || (within && !within->contains(p)))
            continue;
        auto was = log.at(then, p);
        uint8_t now = mem.read(area.target, p);
        if (!was || *was == now)
            continue;
        mem.write(area.target, p, *was);
        uint8_t stored = mem.read(area.target, p); // hardware can drop bits (CGRAM)
        if (stored != now)
            events.push_back({ area.target, p, now, stored });
    }
    return events;
}

} // namespace corrupt
