#include "ram_behaviour.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace corrupt
{

namespace
{
constexpr const char *kNames[kRamKinds] = { "still", "flag", "counter", "smooth", "jumpy" };
}

const char *ram_kind_name(RamKind kind)
{
    return kNames[size_t(kind)];
}

std::optional<RamKind> parse_ram_kind(const std::string &name)
{
    for (int i = 0; i < kRamKinds; i++)
        if (name == kNames[i])
            return RamKind(i);
    return std::nullopt;
}

void RamBehaviour::note(Seen &s, uint8_t from, uint8_t to)
{
    if (!s.changes)
    {
        s.first = from;
        s.second = to;
    }
    else if ((from != s.first && from != s.second) || (to != s.first && to != s.second))
        s.more = true;
    s.changes++;
    uint8_t step = uint8_t(to - from);
    s.small += std::abs(int(int8_t(step))) <= kSmallStep;
    if (step == s.step && s.vote)
    {
        s.vote++;
        s.same++;
    }
    else if (!s.vote)
    {
        s.step = step;
        s.vote = s.same = 1;
    }
    else
        s.vote--;
}

void RamBehaviour::look(std::span<const uint8_t> ram)
{
    if (now.size() != ram.size())
    {
        forget();
        now.assign(ram.size(), {});
        older.assign(ram.size(), {});
        return;
    }
    if (!have_last)
        return;
    constexpr size_t kBlock = 64; // most of it stands still
    for (size_t at = 0; at < ram.size(); at += kBlock)
    {
        size_t n = std::min(kBlock, ram.size() - at);
        if (!std::memcmp(&ram[at], &last[at], n))
            continue;
        for (size_t i = at; i < at + n; i++)
            if (ram[i] != last[i])
                note(now[i], last[i], ram[i]);
    }
    if (++frames < kWindow)
        return;
    frames = 0;
    older_full = true;
    std::swap(now, older);
    std::fill(now.begin(), now.end(), Seen{});
}

void RamBehaviour::wrote(std::span<const uint8_t> ram)
{
    last.assign(ram.begin(), ram.end());
    have_last = true;
}

void RamBehaviour::forget()
{
    now.clear();
    older.clear();
    last.clear();
    have_last = older_full = false;
    frames = 0;
}

RamKind RamBehaviour::judge(const Seen &a, const Seen &b)
{
    int changes = a.changes + b.changes;
    if (!changes)
        return RamKind::Still;
    auto within = [](const Seen &s, uint8_t v) { return !s.changes || v == s.first || v == s.second; };
    if (!a.more && !b.more && (!b.changes || (within(a, b.first) && within(a, b.second))))
        return RamKind::Flag;
    if (changes < kMinChanges)
        return RamKind::Jumpy;
    int same = a.changes && b.changes && a.step != b.step ? std::max(a.same, b.same) : a.same + b.same;
    if (same * 10 >= changes * 9)
        return RamKind::Counter;
    if ((a.small + b.small) * 10 >= changes * 9)
        return RamKind::Smooth;
    return RamKind::Jumpy;
}

std::vector<uint8_t> RamBehaviour::kinds() const
{
    std::vector<uint8_t> out;
    if (!older_full)
        return out;
    out.resize(now.size());
    for (size_t i = 0; i < now.size(); i++)
        out[i] = uint8_t(judge(older[i], now[i]));
    return out;
}

} // namespace corrupt
