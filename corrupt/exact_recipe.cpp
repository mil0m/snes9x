#include "exact_recipe.h"

#include <algorithm>
#include <map>
#include <set>

namespace corrupt
{

ExactRecipe exact_recipe(const Recipe &recipe, const Moment &run, std::span<const uint8_t> clean, std::span<const uint8_t> flags,
                         const RomAddresses &where, const FunctionBodies &bodies, const std::function<bool(uint32_t)> &used)
{
    ExactRecipe out;
    out.recipe = recipe;
    for (auto &rule : out.recipe.rules)
        if (rule.range.target == Target::ROM) // off, not gone: the dice of the others go by their place in the list
            rule.enabled = false;

    // Each byte as the run left it, and the frames played before it got there.
    struct Byte
    {
        uint8_t value = 0;
        uint32_t after = 0;
    };
    std::map<uint32_t, Byte> bytes;
    auto put = [&](uint32_t at, uint8_t value, uint32_t after) {
        if (at >= clean.size())
            return;
        auto [it, fresh] = bytes.try_emplace(at, Byte{ value, after });
        if (!fresh && it->second.value != value)
            it->second = { value, after };
    };
    for (auto &[at, value] : run.rom)
        put(at, value, 0);
    for (uint32_t f = 0; f < run.frames.size(); f++)
        for (auto *writes : { &run.frames[f].before, &run.frames[f].during })
            for (auto &w : *writes)
                if (w.target == Target::ROM)
                    put(w.offset, w.value, f);

    // A change you put in with its button goes in by itself, at the same time.
    for (auto &c : out.recipe.changes)
        if (!c.start_on && c.gate.empty() && !c.every && !c.value.empty())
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
            if (in)
                c.start_on = true, c.after = when;
        }
    std::set<uint32_t> own; // what the recipe puts in without its rules is in it already
    for (auto &p : recipe.pins)
        own.insert(p.offset);
    for (auto &p : recipe.patches)
        for (size_t i = 0; p.target == Target::ROM && i < p.bytes.size(); i++)
            own.insert(uint32_t(p.at + i));
    for (auto &s : recipe.switches)
        own.insert(s.entry);
    for (auto &c : recipe.changes)
        for (auto [at, n] : { std::pair(c.at, c.value.size()), std::pair(c.stub_at, c.stub.size()) })
            for (size_t i = 0; i < n; i++)
                own.insert(uint32_t(at + i));
    std::erase_if(bytes, [&](auto &b) { return own.count(b.first) || clean[b.first] == b.second.value; });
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

    auto owner = [&](uint32_t at) -> std::optional<uint32_t> {
        for (auto &[entry, body] : bodies)
            if (body.contains(at))
                return entry;
        return std::nullopt;
    };
    while (!bytes.empty())
    {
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
