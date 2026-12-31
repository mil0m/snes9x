#include "revert_log.h"

#include <algorithm>

namespace corrupt
{

void RevertLog::record(const std::vector<WriteEvent> &firing)
{
    Firing f{ next_id, {} };
    for (auto &w : firing)
    {
        auto k = key(w.target, w.offset);
        auto it = changed.find(k);
        if (it == changed.end())
        {
            if (w.old_value == w.new_value)
                continue; // changed nothing
            changed.emplace(k, Byte{ w.old_value, w.new_value, f.id });
        }
        else
        {
            it->second.last = w.new_value;
            if (it->second.firing == f.id)
                continue; // already listed under this firing
            it->second.firing = f.id;
        }
        f.keys.push_back(k);
    }
    if (f.keys.empty())
        return;
    next_id++;
    entries += f.keys.size();
    history.push_back(std::move(f));
    if (entries > 2 * changed.size() + 64)
        sweep();
}

bool RevertLog::put_back(uint64_t k, MemoryAccess &mem)
{
    auto it = changed.find(k);
    if (it == changed.end())
        return false;
    auto t = Target(k >> 32);
    auto offset = uint32_t(k);
    bool ours = offset < mem.size(t) && mem.read(t, offset) == it->second.last;
    if (ours)
        mem.write(t, offset, it->second.original);
    changed.erase(it); // put back, or changed since by someone else: either way not ours now
    return ours;
}

size_t RevertLog::revert_firings(size_t count, MemoryAccess &mem)
{
    size_t back = 0;
    while (count > 0 && !history.empty())
    {
        auto f = std::move(history.back());
        history.pop_back();
        entries -= f.keys.size();
        size_t here = 0;
        for (auto k : f.keys)
        {
            auto it = changed.find(k);
            if (it != changed.end() && it->second.firing == f.id && put_back(k, mem))
                here++;
        }
        back += here;
        if (here)
            count--; // a firing that put nothing back (all changed since) doesn't count
    }
    return back;
}

size_t RevertLog::revert_bytes(size_t count, MemoryAccess &mem)
{
    size_t back = 0;
    while (back < count && !history.empty())
    {
        auto &f = history.back();
        if (f.keys.empty())
        {
            history.pop_back();
            continue;
        }
        auto k = f.keys.back();
        f.keys.pop_back();
        entries--;
        auto it = changed.find(k);
        if (it != changed.end() && it->second.firing == f.id && put_back(k, mem))
            back++;
    }
    while (!history.empty() && history.back().keys.empty())
        history.pop_back();
    return back;
}

size_t RevertLog::firings() const
{
    size_t n = 0;
    for (auto &f : history)
        for (auto k : f.keys)
        {
            auto it = changed.find(k);
            if (it != changed.end() && it->second.firing == f.id)
            {
                n++;
                break;
            }
        }
    return n;
}

size_t RevertLog::kept_entries() const
{
    return entries;
}

void RevertLog::sweep()
{
    std::vector<Firing> kept;
    entries = 0;
    for (auto &f : history)
    {
        Firing g{ f.id, {} };
        for (auto k : f.keys)
        {
            auto it = changed.find(k);
            if (it != changed.end() && it->second.firing == f.id) // live (record lists each once)
                g.keys.push_back(k);
        }
        if (!g.keys.empty())
        {
            entries += g.keys.size();
            kept.push_back(std::move(g));
        }
    }
    history = std::move(kept);
}

void RomExtent::record(uint64_t rule_id, const std::vector<WriteEvent> &events)
{
    for (auto &w : events)
    {
        if (w.target != Target::ROM || w.old_value == w.new_value)
            continue;
        if (w.offset >= writer.size())
        {
            writer.resize(w.offset + 1);
            original.resize(w.offset + 1);
        }
        if (!writer[w.offset])
            original[w.offset] = w.old_value;
        writer[w.offset] = uint32_t(rule_id);
    }
}

size_t RomExtent::put_back(uint64_t rule_id, MemoryAccess &mem)
{
    size_t back = 0, size = mem.size(Target::ROM);
    for (uint32_t o = 0; o < writer.size() && o < size; o++)
        if (writer[o] == uint32_t(rule_id))
        {
            if (mem.read(Target::ROM, o) == original[o])
                continue;
            mem.write(Target::ROM, o, original[o]);
            back++;
        }
    return back;
}

void RomExtent::rename(uint64_t rule_id, uint64_t to)
{
    std::replace(writer.begin(), writer.end(), uint32_t(rule_id), uint32_t(to));
}

void RomExtent::forget(uint32_t offset)
{
    if (offset < writer.size())
        writer[offset] = 0;
}

void RomExtent::clear()
{
    writer.clear();
    original.clear();
}

bool revert_suits(Target t)
{
    switch (t)
    {
    case Target::ROM:
    case Target::PICTURE:
    case Target::SOUND:
    case Target::CPU:
    case Target::VRAM:
    case Target::CGRAM:
    case Target::OAM: return true;
    default: return false;
    }
}

} // namespace corrupt
