#include "exact_recipe.h"

#include <algorithm>
#include <map>
#include <set>

namespace corrupt
{

ExactRecipe exact_recipe(const Recipe &recipe, const Moment &run, std::span<const uint8_t> clean, std::span<const uint8_t> flags,
                         const RomAddresses &where, const FunctionBodies &bodies, const std::function<bool(uint32_t)> &used, size_t most)
{
    ExactRecipe out;
    out.recipe = recipe;
    bool for_good = false; // a rule that turns functions off and leaves them off
    for (auto &rule : out.recipe.rules)
        if (rule.range.target == Target::ROM) // off, not gone: the dice of the others go by their place in the list
        {
            // One that turns functions off and on again can't be written as changes that go in once.
            if (rule.enabled && is_function_op(rule.op.type) && rule.op.put_back)
                out.rolls = true;
            else
                for_good |= rule.enabled && is_function_op(rule.op.type), rule.enabled = false;
        }

    // Each byte as the run left it, and the frames played before it got there.
    struct Byte
    {
        uint8_t value = 0;
        uint32_t after = 0;
        bool came_back = false; // to the game's own, at some time
    };
    std::map<uint32_t, Byte> bytes;
    auto put = [&](uint32_t at, uint8_t value, uint32_t after) {
        if (at >= clean.size())
            return;
        auto [it, fresh] = bytes.try_emplace(at, Byte{ value, after });
        if (!fresh && it->second.value != value)
            it->second = { value, after, it->second.came_back || value == clean[at] };
    };
    for (auto &[at, value] : run.rom)
        put(at, value, 0);
    for (uint32_t f = 0; f < run.frames.size(); f++)
        for (auto *writes : { &run.frames[f].before, &run.frames[f].during })
            for (auto &w : *writes)
                if (w.target == Target::ROM)
                    put(w.offset, w.value, f);

    // The recipe's own go in by themselves when they did in the run (its button, or a time counted from
    // another start), and one that wasn't in at the end stays out: the crash guard, or you, took it out.
    for (auto &c : out.recipe.changes)
        if (c.gate.empty() && !c.every && !c.value.empty())
        {
            uint32_t when = 0;
            bool in = true;
            for (size_t i = 0; i < c.value.size(); i++)
            {
                auto it = bytes.find(uint32_t(c.at + i));
                uint8_t is = it != bytes.end() ? it->second.value : i < c.was.size() ? c.was[i] : 0;
                in &= is == c.value[i];
                when = std::max(when, it != bytes.end() ? it->second.after : 0);
            }
            c.start_on = in;
            c.after = in ? when : 0;
        }
    std::erase_if(out.recipe.switches, [&](Switch &s) {
        if (!s.gate.empty() || s.every)
            return false;
        auto it = bytes.find(s.entry);
        bool off = it != bytes.end() && it->second.value == s.ret;
        s.start_off = off && !it->second.after;
        return off && !s.start_off; // turned off on the way: a switch has no such time, a change does
    });
    std::set<uint32_t> own; // what the recipe puts in without its rules is in it already
    for (auto &p : recipe.pins)
        own.insert(p.offset);
    for (auto &p : recipe.patches)
        for (size_t i = 0; p.target == Target::ROM && i < p.bytes.size(); i++)
            own.insert(uint32_t(p.at + i));
    for (auto &s : out.recipe.switches)
        own.insert(s.entry);
    for (auto &c : recipe.changes)
        for (auto [at, n] : { std::pair(c.at, c.value.size()), std::pair(c.stub_at, c.stub.size()) })
            for (size_t i = 0; i < n; i++)
                own.insert(uint32_t(at + i));
    std::erase_if(bytes, [&](auto &b) { return own.count(b.first) || clean[b.first] == b.second.value; });
    // What that rule had off as the run ended comes back on by itself. With another beside it that leaves them off, only
    // those that went back and forth are surely its.
    if (out.rolls)
        std::erase_if(bytes, [&](auto &b) {
            return (b.second.value == 0x60 || b.second.value == 0x6B) && bodies.count(b.first) && (!for_good || b.second.came_back);
        });
    out.written = bytes.size();
    std::erase_if(bytes, [&](auto &b) {
        bool idle = used && !used(b.first);
        out.unused += idle;
        return idle;
    });

    // A whole painting there from the start is a painting again, not a list of lines.
    std::vector<std::pair<uint32_t, uint8_t>> painted;
    for (auto &[at, b] : bytes)
        if (!b.after)
            painted.emplace_back(at, b.value);
    if (painted.size() > kMostLines)
    {
        add_patch_bytes(out.recipe.patches, Target::ROM, painted);
        for (auto &[at, value] : painted)
            bytes.erase(at), own.insert(at);
    }

    // The function a line is in. The function guard keeps such a function clean but for its changes, so where the
    // recipe paints in it too, the line stands alone.
    auto painted_in = [&](const FunctionBody &body) {
        for (auto &p : out.recipe.patches)
            for (size_t i = 0; p.target == Target::ROM && i < p.bytes.size(); i++)
                if (body.contains(uint32_t(p.at + i)))
                    return true;
        return false;
    };
    std::map<uint32_t, bool> with_paint;
    auto owner = [&](uint32_t at) -> std::optional<uint32_t> {
        for (auto &[entry, body] : bodies)
            if (body.contains(at))
            {
                auto [it, fresh] = with_paint.try_emplace(entry, false);
                if (fresh)
                    it->second = painted_in(body);
                if (!it->second)
                    return entry;
            }
        return std::nullopt;
    };
    while (!bytes.empty())
    {
        if (most && out.recipe.changes.size() >= most)
        {
            out.too_many = true;
            break;
        }
        auto [first, b] = *bytes.begin();
        Change c;
        c.at = c.function = first;
        c.kind = ChangeKind::Data;
        uint32_t end = first + 1;
        // Code: the whole line, so it reads as one ("LDA #$04 became LDA #$C4"), when nothing else is in it.
        auto line = instruction_at(clean, flags, first, where);
        auto free = [&](uint32_t from, uint32_t to) {
            for (uint32_t at = from; at < to; at++)
                if (own.count(at) || (bytes.count(at) && bytes[at].after != b.after))
                    return false;
            return true;
        };
        if (line && line->length >= 1 && line->length <= 4 && line->start + uint32_t(line->length) <= clean.size() && free(line->start, line->start + uint32_t(line->length)))
        {
            c.at = line->start;
            end = line->start + uint32_t(line->length);
        }
        else
            while (end < first + 4 && bytes.count(end) && bytes[end].after == b.after && !instruction_at(clean, flags, end, where))
                end++;
        if (line)
        {
            c.kind = ChangeKind::Bytes;
            c.function = owner(line->start).value_or(line->start);
        }
        for (uint32_t at = c.at; at < end; at++)
        {
            auto it = bytes.find(at);
            c.was.push_back(clean[at]);
            c.value.push_back(it == bytes.end() ? clean[at] : it->second.value);
            if (it != bytes.end())
                bytes.erase(it);
        }
        c.after = b.after;
        out.recipe.changes.push_back(std::move(c));
    }
    std::sort(out.recipe.changes.begin(), out.recipe.changes.end(), [](const Change &a, const Change &b) { return a.at < b.at; });
    return out;
}

} // namespace corrupt
