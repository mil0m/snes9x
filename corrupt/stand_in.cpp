#include "stand_in.h"

#include "opcodes.h"
#include "rng.h"

#include <algorithm>

namespace corrupt
{

EntryWidths entry_widths(std::span<const uint8_t> rom, std::span<const uint8_t> flags, uint32_t entry)
{
    int found[2] = { -1, -1 }; // A, X and Y
    for (uint32_t at = entry, n = 0; n < 24 && at + 1 < rom.size() && at < flags.size() && (found[0] < 0 || found[1] < 0); n++)
    {
        uint8_t f = flags[at], op = rom[at];
        if (!(f & codeflag::Opcode))
            break;
        auto by = op_width(op);
        bool ran8 = f & codeflag::Op8, ran16 = f & codeflag::Op16;
        if (op == 0xC2 || op == 0xE2) // REP, SEP
        {
            for (int i = 0; i < 2; i++)
                if (found[i] < 0 && (rom[at + 1] & (i ? 0x10 : 0x20)))
                    found[i] = 0;
        }
        else if (by != WidthBy::None && ran8 != ran16 && found[by == WidthBy::X] < 0)
            found[by == WidthBy::X] = ran16 ? 16 : 8;
        else if (by != WidthBy::None && ran8 && ran16)
            break; // called with both
        auto mode = op_info(op).mode;
        if (mode == Mode::Relative || mode == Mode::RelLong || op == 0x20 || op == 0x22 || op == 0xFC || op == 0x4C || op == 0x5C ||
            op == 0x6C || op == 0x7C || op == 0xDC || op == 0x60 || op == 0x6B || op == 0x40 || op == 0x28 || op == 0xFB)
            break; // elsewhere, or PLP and XCE: no telling
        bool wide = ran16 && !ran8;
        at += uint32_t(op_length(op, !(wide && by == WidthBy::M), !(wide && by == WidthBy::X)));
    }
    return { std::max(found[0], 0), std::max(found[1], 0) };
}

std::vector<StandIn> stand_ins(const Function &f, const std::vector<Function> &functions, const FunctionBodies &bodies,
                               std::span<const uint8_t> clean, std::span<const uint8_t> flags, const RomAddresses &where,
                               const HotMask &locked, uint64_t seed, size_t most, std::string &why)
{
    why.clear();
    auto no = [&](const char *because) {
        why = because;
        return std::vector<StandIn>{};
    };
    if (f.type != CallType::Near && f.type != CallType::Long)
        return no("the game calls it both near and long");
    auto here = where.cpu_address(f.entry);
    uint32_t size = f.type == CallType::Long ? 4 : 3;
    if (!here || f.entry + size > clean.size())
        return no("it is at the end of the ROM");
    for (uint32_t i = 0; i < size; i++)
        if (locked.is_hot(Target::ROM, f.entry + i))
            return no("its first bytes can't be changed");
    for (auto &g : functions)
        if (g.entry > f.entry && g.entry < f.entry + size)
            return no("another function begins right after its first bytes");
    auto own = entry_widths(clean, flags, f.entry);
    std::vector<StandIn> away, running, far_off;
    for (auto &g : functions)
    {
        auto there = where.cpu_address(g.entry);
        auto body = bodies.find(g.entry);
        if (g.entry == f.entry || g.type != f.type || !there || body == bodies.end() || body->second.code.empty())
            continue;
        bool same_bank = (*there >> 16) == (*here >> 16);
        if ((!same_bank && f.type == CallType::Near) || !own.fits(entry_widths(clean, flags, g.entry)))
            continue;
        bool calls_it = std::any_of(body->second.code.begin(), body->second.code.end(), [&](const BodyInstruction &i) {
            uint8_t op = clean[i.at];
            return (op == 0x20 || op == 0x22) && i.at + i.length <= clean.size() && clean[i.at + 1] == uint8_t(*here) &&
                   clean[i.at + 2] == uint8_t(*here >> 8);
        });
        if (calls_it)
            continue;
        StandIn s{ g.entry, g.now > 0, {} };
        auto &c = s.change;
        c.function = c.at = f.entry;
        c.kind = ChangeKind::StandIn;
        c.value = { uint8_t(size == 4 ? 0x5C : 0x4C), uint8_t(*there), uint8_t(*there >> 8) };
        if (size == 4)
            c.value.push_back(uint8_t(*there >> 16));
        c.was.assign(clean.begin() + f.entry, clean.begin() + f.entry + size);
        if (c.value != c.was)
            (!same_bank ? far_off : s.here ? running : away).push_back(std::move(s));
    }
    Rng rng(seed);
    for (auto *list : { &away, &running, &far_off })
        for (size_t i = list->size(); i > 1; i--)
            std::swap((*list)[i - 1], (*list)[size_t(rng.range(0, int64_t(i) - 1))]);
    std::vector<StandIn> out;
    for (size_t a = 0, r = 0, o = 0; out.size() < most && (a < away.size() || r < running.size() || o < far_off.size());)
    {
        // Of every five: three that aren't running, one that is, one from another bank.
        size_t turn = out.size() % 5;
        auto *from = turn == 3 ? &running : turn == 4 ? &far_off : &away;
        auto at = [&](const std::vector<StandIn> *l) -> size_t & { return l == &running ? r : l == &far_off ? o : a; };
        for (auto *other : { &away, &far_off, &running })
            if (at(from) >= from->size())
                from = other;
        out.push_back(std::move((*from)[at(from)++]));
    }
    return out.empty() ? no("no other function there is called the same way") : out;
}

std::optional<uint32_t> stands_in(const Change &c, const std::vector<Function> &functions, const RomAddresses &where)
{
    if (c.kind != ChangeKind::StandIn || c.value.size() < 3)
        return std::nullopt;
    uint32_t to = uint32_t(c.value[1] | (c.value[2] << 8));
    if (c.value.size() > 3)
        to |= uint32_t(c.value[3]) << 16;
    else if (auto at = where.cpu_address(c.at))
        to |= *at & 0xFF0000;
    for (auto &f : functions)
        if (where.cpu_address(f.entry) == to)
            return f.entry;
    return std::nullopt;
}

bool another_way(const FunctionEffect &e, const FunctionEffect &off)
{
    return shows_and_goes_on(e) && !e.lands && (e.kind != off.kind || e.apart != off.apart || e.from != off.from);
}

} // namespace corrupt
