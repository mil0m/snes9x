#include "effect_probe.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace corrupt
{

Pads effect_buttons(uint32_t f)
{
    static constexpr uint16_t kParts[] = { kPadRight, uint16_t(kPadRight | kPadB), kPadDown, uint16_t(kPadLeft | kPadY),
                                           kPadLeft,  kPadA,                       kPadUp,   0 };
    Pads p{};
    uint32_t part = f / 18;
    // Let go between two: many games only see a button go down.
    p[0] = f % 18 < 15 ? kParts[part % std::size(kParts)] : 0;
    return p;
}

bool EffectProbe::start(CoreAccess &core, std::vector<FunctionToTry> asked, std::span<const uint8_t> rom)
{
    stop();
    if (!core.save_state_into(origin) || origin.empty())
        return false;
    origin_rom.assign(rom.begin(), rom.end());
    std::erase_if(asked, [&](const FunctionToTry &f) {
        if (f.ram)
            return f.entry >= ram.size() || f.bytes.size() > ram.size() - f.entry ||
                   std::any_of(f.also.begin(), f.also.end(), [&](auto &a) { return a.first >= ram.size() || a.second.size() > ram.size() - a.first; });
        auto fits = [&](uint32_t at, size_t n) { return at < rom.size() && n <= rom.size() - at; };
        return !fits(f.entry, f.bytes.size()) || !std::all_of(f.also.begin(), f.also.end(), [&](auto &a) { return fits(a.first, a.second.size()); });
    });
    functions = std::move(asked);
    rom_first.assign(rom.size(), kNotRead);
    first_read.assign(ram.size(), kNotRead);
    ram_reads.assign(ram.size(), 0);
    started = true;
    now = {};
    return true;
}

void EffectProbe::stop()
{
    origin.clear(), origin_rom.clear(), functions.clear(), clean.clear(), effects.clear();
    stops.clear(), marks.clear(), rom_first.clear(), first_read.clear(), ram_reads.clear();
    base = now = {};
    found = {};
    started = have_base = watching = begun = false;
    played = 0;
    unused = 0;
}

void EffectProbe::try_next(std::vector<FunctionToTry> these)
{
    if (these.empty())
        return;
    functions.insert(functions.begin() + long(effects.size()), these.begin(), these.end());
}

void EffectProbe::see_used()
{
    for (size_t o = 0; o < ram_reads.size(); o++)
        if (ram_reads[o] && first_read[o] == kNotRead)
            first_read[o] = uint8_t(stops.size() - 1);
    if (marks.empty())
        return;
    size_t n = std::min(marks.size(), rom_first.size());
    for (size_t o = 0; o < n;)
    {
        uint64_t eight = 1;
        if (o + 8 <= n)
            std::memcpy(&eight, &marks[o], 8); // nearly all of it is never used
        size_t end = eight ? std::min(o + 8, n) : o + 8;
        for (; eight && o < end; o++)
            if (marks[o] && rom_first[o] == kNotRead)
                rom_first[o] = uint8_t(stops.size() - 1);
        o = end;
    }
}

bool EffectProbe::begin(const FunctionToTry &f)
{
    found = { .entry = f.entry };
    now = {};
    begun = true, poked = false;
    if (!f.settings.empty() || (!f.ram && marks.empty())) // the core can't tell: from the start
    {
        now.state = origin;
        return true;
    }
    uint32_t stop = kNever;
    auto &first = f.ram ? first_read : rom_first;
    auto see = [&](uint32_t at, size_t n, const std::vector<bool> &stays = {}) {
        for (size_t o = at; o < at + n && o < first.size(); o++)
            if (first[o] != kNotRead && (o - at >= stays.size() || !stays[o - at]))
                stop = std::min<uint32_t>(stop, first[o]);
    };
    see(f.entry, f.bytes.size(), f.stays);
    for (auto &[at, bytes] : f.also)
        see(at, bytes.size());
    if (stop == kNever)
        return false;
    now.state = stops[stop].state;
    now.frame = stop * cfg.look;
    now.looks.assign(base.looks.begin(), base.looks.begin() + stop);
    now.notes.assign(base.notes.begin(), base.notes.begin() + long(stops[stop].notes));
    return true;
}

void EffectProbe::finish(FunctionEffect &e)
{
    // A tune that starts a frame later isn't another tune: one list may only end sooner.
    size_t both = std::min(now.notes.size(), base.notes.size());
    size_t longest = std::max(now.notes.size(), base.notes.size());
    e.sound = longest > both + 1 || !std::equal(now.notes.begin(), now.notes.begin() + long(both), base.notes.begin(),
                                               [](const Note &a, const Note &b) { return a.voice == b.voice && a.instrument == b.instrument; });
    auto still = [&](const std::vector<uint64_t> &looks) {
        return looks.size() >= cfg.still &&
               std::all_of(looks.end() - cfg.still, looks.end(), [&](uint64_t h) { return h == looks.back(); });
    };
    if (now.crashed)
    {
        e.kind = FunctionEffect::Crashes;
        e.from = now.crashed_at;
    }
    else if (still(now.looks) && !still(base.looks))
        e.kind = FunctionEffect::Freezes;
    else
        e.kind = e.apart >= cfg.least ? FunctionEffect::Shows : e.sound ? FunctionEffect::Sound : FunctionEffect::Nothing;
}

bool EffectProbe::step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames)
{
    if (!started)
        return true;
    std::vector<uint8_t> live;
    if (rom.size() != origin_rom.size() || !core.save_state_into(live))
    {
        started = false;
        return true;
    }
    std::vector<uint8_t> flags_before(flags.begin(), flags.end()), live_rom;
    // Rules may have changed the ROM since: every run gets the one it started with.
    if (std::memcmp(rom.data(), origin_rom.data(), rom.size()) != 0)
    {
        live_rom.assign(rom.begin(), rom.end());
        std::memcpy(rom.data(), origin_rom.data(), rom.size());
    }
    Pads held = core.pads();
    core.begin_unseen();
    auto mark = [&](const FunctionToTry &f, bool on) { // as changed bytes, for the watch
        auto one = [&](uint32_t at, size_t n) {
            for (size_t i = at; i < at + n && i < flags.size(); i++)
                flags[i] = on ? uint8_t(flags[i] | codeflag::Changed) : flags_before[i];
        };
        one(f.entry, f.bytes.size());
        for (auto &[at, bytes] : f.also)
            one(at, bytes.size());
    };
    auto is_in = [](const FunctionToTry &f, uint32_t offset) {
        auto in = [&](uint32_t at, size_t n) { return offset >= at && offset - at < n; };
        return in(f.entry, f.bytes.size()) || std::any_of(f.also.begin(), f.also.end(), [&](auto &a) { return in(a.first, a.second.size()); });
    };
    bool done = false;
    for (uint32_t left = frames; left && !done;)
    {
        const FunctionToTry *f = have_base ? &functions[effects.size()] : nullptr;
        if (f && !begun && !begin(*f))
        {
            effects.push_back(std::move(found)); // Nothing
            unused++;
            begun = false;
            if (on_effect)
                on_effect(effects.back());
            done = effects.size() == functions.size();
            continue;
        }
        if (!f && !now.frame)
        {
            now.state = origin;
            marks.assign(all_frames ? 0 : rom.size(), 0);
        }
        core.load_state(now.state);
        if (!f && !marks.empty() && !(watching = core.watch_rom_use(marks)))
            marks.clear();
        bool counting = !f && !ram.empty() && core.count_ram_reads(ram_reads);
        uint32_t reboots = core.sample().reboots; // the running game's count goes on between two steps
        if (f && f->ram && !std::exchange(poked, true))
        {
            auto flip = [&](uint32_t at, const std::vector<uint8_t> &bits, const std::vector<bool> &stays = {}) {
                for (size_t i = 0; i < bits.size(); i++)
                    if (i >= stays.size() || !stays[i])
                        ram[at + i] = f->set ? bits[i] : uint8_t(ram[at + i] ^ bits[i]);
            };
            flip(f->entry, f->bytes, f->stays);
            for (auto &[at, bytes] : f->also)
                flip(at, bytes);
        }
        if (f && !f->settings.empty() && set_setting && !std::exchange(poked, true))
            for (auto [at, value] : f->settings)
                set_setting(at, value);
        bool in_rom = f && !f->ram && f->settings.empty();
        if (in_rom)
        {
            std::copy(f->bytes.begin(), f->bytes.end(), rom.begin() + f->entry);
            for (auto &[at, bytes] : f->also)
                std::copy(bytes.begin(), bytes.end(), rom.begin() + at);
        }
        if (in_rom && take_derail)
        {
            mark(*f, true);
            take_derail(); // one from before
        }
        core.set_notes_waiting({});
        while (left && now.frame < cfg.frames && !now.crashed)
        {
            if ((watching || counting) && now.frame % cfg.look == 0)
            {
                stops.emplace_back().notes = now.notes.size();
                core.save_state_into(stops.back().state);
            }
            core.set_pads(effect_buttons(now.frame));
            bool look = now.frame % cfg.look == cfg.look - 1;
            core.run_unseen_frame(look);
            now.frame++, played++, left--;
            auto notes = core.notes_waiting(); // each frame: the list holds only so many
            now.notes.insert(now.notes.end(), notes.begin(), notes.end());
            core.set_notes_waiting({});
            if (in_rom && take_derail)
                if (auto note = take_derail())
                    found.lands |= std::any_of(note->culprits.begin(), note->culprits.end(), [&](uint32_t c) { return is_in(*f, c); });
            auto s = core.sample();
            if ((watching || counting) && (look || now.frame == cfg.frames))
                see_used();
            if (s.cpu_halted || s.emulation_stopped || s.reboots != reboots)
            {
                now.crashed = true;
                now.crashed_at = now.frame;
                break;
            }
            if (!look)
                continue;
            now.looks.push_back(s.picture_hash);
            size_t i = now.looks.size() - 1;
            if (f && i < base.looks.size() && s.picture_hash == base.looks[i])
                continue;
            Picture p;
            core.picture(p, false);
            if (!f)
                clean.push_back(std::move(p));
            else if (i < clean.size())
            {
                double apart = differing_share(clean[i], p);
                if (apart >= cfg.least && !found.from)
                    found.from = now.frame;
                if (apart > found.apart)
                {
                    found.apart = apart;
                    found.with = std::move(p);
                    found.without = clean[i];
                }
            }
        }
        if (in_rom && take_derail)
            mark(*f, false);
        if (in_rom)
        {
            std::copy_n(origin_rom.begin() + f->entry, f->bytes.size(), rom.begin() + f->entry);
            for (auto &[at, bytes] : f->also)
                std::copy_n(origin_rom.begin() + at, bytes.size(), rom.begin() + at);
        }
        if (std::exchange(watching, false))
            core.watch_rom_use({});
        if (counting)
            core.count_ram_reads({});
        if (now.frame < cfg.frames && !now.crashed)
        {
            core.save_state_into(now.state);
            continue; // no frames left in this step
        }
        if (f)
        {
            finish(found);
            effects.push_back(std::move(found));
            begun = false;
            if (on_effect)
                on_effect(effects.back());
        }
        else
        {
            base = std::move(now);
            have_base = true;
            if (on_base && !base.crashed)
                on_base();
        }
        now = {};
        // When it goes wrong with everything on, no answer means anything.
        done = base.crashed || effects.size() == functions.size();
    }
    core.load_state(live);
    core.end_unseen();
    core.set_pads(held);
    if (!live_rom.empty())
        std::memcpy(rom.data(), live_rom.data(), rom.size());
    std::copy(flags_before.begin(), flags_before.end(), flags.begin());
    if (done)
    {
        started = false;
        origin.clear(), origin_rom.clear(), clean.clear(), stops.clear(), marks.clear();
    }
    return done;
}

} // namespace corrupt
