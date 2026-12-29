#include "rom_keeper.h"

#include <algorithm>
#include <cstring>
#include <unordered_set>

namespace corrupt
{

void RomKeeper::game_loaded(const std::vector<AddressRange> &locked_ranges)
{
    size_t n = inner.size(Target::ROM);
    clean_rom.resize(n);
    if (auto raw = inner.data(Target::ROM))
        std::memcpy(clean_rom.data(), raw, n);
    else
        for (size_t i = 0; i < n; i++)
            clean_rom[i] = inner.read(Target::ROM, uint32_t(i));
    locked = {};
    for (auto &r : locked_ranges)
        if (r.target == Target::ROM)
            for (uint64_t a = r.first; a <= r.last && a < n; a += CrashMap::kBlock)
                locked.add_block(Target::ROM, uint32_t(a));
    // add_block works in 16-byte blocks; ranges that don't start on one are widened.
    side = {};
    journal.clear();
    changed_bytes = 0;
    if (on_forget)
        on_forget();
}

void RomKeeper::game_closed()
{
    clean_rom = {};
    locked = {};
    side = {};
    journal.clear();
    changed_bytes = 0;
    if (on_forget)
        on_forget();
}

void RomKeeper::put(uint32_t offset, uint8_t value)
{
    uint8_t before = inner.read(Target::ROM, offset);
    if (before == value)
        return;
    if (side.open)
        side.other.emplace(offset, before); // the first time they part, the other keeps this
    inner.write(Target::ROM, offset, value);
    uint8_t c = clean_rom[offset];
    auto &notice = side.in ? on_side_change : on_change;
    if (before == c)
    {
        changed_bytes++;
        if (notice)
            notice(offset, true);
    }
    else if (value == c)
    {
        changed_bytes--;
        if (notice)
            notice(offset, false);
    }
}

void RomKeeper::settle(const std::vector<std::pair<uint32_t, uint8_t>> &bytes)
{
    if (!loaded() || bytes.empty())
        return;
    std::unordered_set<uint32_t> settled;
    for (auto [offset, value] : bytes)
        if (offset < clean_rom.size() && !locked.is_hot(Target::ROM, offset))
        {
            put(offset, value);
            settled.insert(offset);
        }
    std::erase_if(journal, [&](const Edit &e) { return settled.count(e.offset) != 0; });
}

void RomKeeper::write(Target t, uint32_t offset, uint8_t value)
{
    if (t != Target::ROM || !loaded())
        return inner.write(t, offset, value);
    if (offset >= clean_rom.size() || locked.is_hot(Target::ROM, offset))
        return;
    uint8_t before = inner.read(Target::ROM, offset);
    if (before == value)
        return;
    if (side.in)
    {
        side.edits.push_back({ offset, before });
        put(offset, value);
        return;
    }
    journal.push_back({ clock ? clock() : 0, offset, before });
    if (journal.size() > thin_at)
        thin();
    put(offset, value);
}

void RomKeeper::thin()
{
    constexpr uint64_t every = CrashGuard::kCheckpointInterval;
    constexpr uint64_t reach = every * (CrashGuard::kDefaultCheckpoints + 1);
    uint64_t now = journal.back().frame;
    // A rollback goes to a checkpoint, a multiple of `every`: of a byte's edits between two, only
    // the first says what it goes back to. The stretch being played is left whole (a run ahead
    // starts anywhere in it).
    auto stretch = [](uint64_t frame) { return (frame + every - 1) / every; };
    std::vector<uint64_t> had(clean_rom.size(), UINT64_MAX);
    std::deque<Edit> kept;
    for (auto &e : journal)
    {
        if (e.frame + reach < now)
            continue;
        uint64_t s = stretch(e.frame);
        if (s < stretch(now))
        {
            if (had[e.offset] == s)
                continue;
            had[e.offset] = s;
        }
        kept.push_back(e);
    }
    journal = std::move(kept);
    if (journal.size() > kJournalLimit)
        journal.erase(journal.begin(), journal.begin() + std::ptrdiff_t(journal.size() - kJournalLimit));
    thin_at = std::max(kThinAt, journal.size() + journal.size() / 2);
}

void RomKeeper::write_at_start(Target t, uint32_t offset, uint8_t value)
{
    if (t != Target::ROM || !loaded())
        return inner.write(t, offset, value);
    if (offset < clean_rom.size() && !locked.is_hot(Target::ROM, offset))
        put(offset, value);
}

void RomKeeper::revert_after(uint64_t frame)
{
    while (!journal.empty() && journal.back().frame > frame)
    {
        put(journal.back().offset, journal.back().old_value);
        journal.pop_back();
    }
}

void RomKeeper::restore_clean()
{
    journal.clear();
    if (!loaded() || !changed_bytes)
        return;
    const uint8_t *raw = inner.data(Target::ROM);
    for (size_t i = 0; i < clean_rom.size() && changed_bytes; i++)
    {
        uint8_t now = raw ? raw[i] : inner.read(Target::ROM, uint32_t(i));
        if (now != clean_rom[i])
            put(uint32_t(i), clean_rom[i]);
    }
}

size_t RomKeeper::clean_now()
{
    size_t before = changed_bytes;
    if (!loaded() || side.in)
        return 0;
    const uint8_t *raw = inner.data(Target::ROM);
    for (size_t i = 0; i < clean_rom.size() && changed_bytes; i++)
        if ((raw ? raw[i] : inner.read(Target::ROM, uint32_t(i))) != clean_rom[i])
            write(Target::ROM, uint32_t(i), clean_rom[i]);
    return before - changed_bytes;
}

void RomKeeper::open_side()
{
    side = {};
    side.open = loaded();
    side.other_changed = changed_bytes;
}

void RomKeeper::swap_side()
{
    if (!side.open)
        return;
    for (auto it = side.other.begin(); it != side.other.end();)
    {
        uint8_t now = inner.read(Target::ROM, it->first);
        if (now == it->second)
        {
            it = side.other.erase(it); // they agree again
            continue;
        }
        inner.write(Target::ROM, it->first, it->second);
        it->second = now;
        ++it;
    }
    std::swap(changed_bytes, side.other_changed);
    side.in = !side.in;
}

void RomKeeper::rewind_side()
{
    if (!side.open || side.in)
        return;
    for (auto e = side.edits.rbegin(); e != side.edits.rend(); ++e)
    {
        auto [offset, old] = *e;
        auto it = side.other.find(offset);
        uint8_t now = it != side.other.end() ? it->second : inner.read(Target::ROM, offset);
        uint8_t c = clean_rom[offset];
        side.other_changed += size_t(old != c) - size_t(now != c);
        side.other[offset] = old;
    }
    side.edits.clear();
}

void RomKeeper::close_side()
{
    if (side.in)
        swap_side(); // never leave the game with the test's ROM
    side = {};
}

void RomKeeper::after_guard(const GuardOutcome &out)
{
    if (out.kind == GuardOutcome::RolledBack)
        revert_after(out.restored_frame);
    else if (out.kind == GuardOutcome::GaveUp)
        restore_clean();
}

} // namespace corrupt
