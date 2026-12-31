#pragma once
// A stand-in for the running game, for the Functions window and Change It… tests.
#include "FunctionSource.hpp"

#include <fstream>
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using namespace corrupt;

struct FakeFunctions : FunctionSource
{
    std::vector<FunctionRow> rows;
    bool on = true;
    std::vector<uint32_t> flipped, forgotten;
    struct Kept
    {
        uint32_t entry;
        int hotkey;
        bool start_off;
        std::string note;
        uint32_t every = 0, for_frames = 0;
        Gate gate;
    };
    std::vector<Kept> kept;
    std::vector<std::pair<uint32_t, std::string>> named;
    struct Protected
    {
        uint32_t entry;
        bool on, deep;
    };
    std::vector<Protected> protects;

    FakeFunctions()
    {
        FunctionRow busy;
        busy.f = { .entry = 0x0019EE, .type = CallType::Near, .calls = 17972, .callers = 1, .frames = 17972, .now = 300 };
        busy.address = 0x8099EE;
        busy.body_bytes = 46;
        busy.runs = { { 0x0019EE, 0x001A0F }, { 0x001A40, 0x001A4C } };
        busy.label = "scroll (erik)";
        FunctionRow lng;
        lng.f = { .entry = 0x000142, .type = CallType::Long, .calls = 31043, .callers = 8, .frames = 17779, .now = 150 };
        lng.address = 0x808142;
        lng.off = true;
        Switch s;
        s.entry = 0x000142;
        s.ret = kRtl;
        s.hotkey = 3;
        s.note = "gravity?";
        lng.kept = s;
        lng.label = "gravity";
        lng.my_name = "gravity";
        lng.body_bytes = 12;
        lng.runs = { { 0x000142, 0x00014D } };
        lng.guarded = true;
        lng.protect = Protect{ 0x000142, true };
        FunctionRow mixed;
        mixed.f = { .entry = 0x002000, .type = CallType::Mixed, .calls = 10, .callers = 2, .frames = 5, .now = 0 };
        mixed.address = 0x80A000;
        rows = { busy, lng, mixed };
    }
    std::vector<FunctionRow> functions() override { return rows; }
    // A function the game just started calling, busier than any (the session sorts busiest first).
    void add_busy(uint32_t entry)
    {
        FunctionRow r;
        r.f = { .entry = entry, .type = CallType::Near, .calls = 1, .callers = 1, .frames = 1, .now = 1000 };
        r.address = 0x800000 | entry;
        rows.insert(rows.begin(), r);
    }
    bool running() override { return on; }
    std::string flip(uint32_t entry) override
    {
        flipped.push_back(entry);
        return {};
    }
    std::vector<std::optional<uint32_t>> held; // each holdOff
    bool is_paused = false;
    std::string holdOff(std::optional<uint32_t> entry) override
    {
        held.push_back(entry);
        for (auto &r : rows)
            if (entry && r.f.entry == *entry && r.f.type == CallType::Mixed)
                return "it's called both near and long";
        return {};
    }
    bool paused() override { return is_paused; }
    TriggerList list; // #110
    TriggerList triggers() override { return list; }
    std::string keep(uint32_t entry, int hotkey, bool start_off, const std::string &note, uint32_t every,
                     uint32_t for_frames, const Gate &gate) override
    {
        kept.push_back({ entry, hotkey, start_off, note, every, for_frames, gate });
        return {};
    }
    EffectsState looking; // #106
    int looks_asked = 0;
    std::string findEffects() override
    {
        looks_asked++;
        looking = { .looking = true, .tried = 1, .of = 2, .looks = looking.looks };
        return {};
    }
    EffectsState effects() override { return looking; }
    // Both answered: without the first the game's picture has a black square, the second does nothing.
    void effects_found()
    {
        looking = { .tried = 2, .of = 2, .different = 1, .looks = looking.looks + 1 };
        FunctionEffect a{ .entry = rows[0].f.entry, .kind = FunctionEffect::Shows, .apart = 0.013, .from = 10, .sound = true };
        a.without.w = a.with.w = 256, a.without.h = a.with.h = 224;
        a.without.rgb.assign(256 * 224 * 3, 200);
        a.with.rgb = a.without.rgb;
        for (int y = 100; y < 130; y++)
            for (int x = 100; x < 120; x++)
                for (int c = 0; c < 3; c++)
                    a.with.rgb[size_t((y * 256 + x) * 3 + c)] = 0;
        rows[0].effect = std::make_shared<const FunctionEffect>(a);
        rows[1].effect = std::make_shared<const FunctionEffect>(FunctionEffect{ .entry = rows[1].f.entry });
    }
    SurpriseState surprise_now; // #109
    int surprises = 0;
    std::string surprise() override
    {
        surprises++;
        surprise_now = { .looking = true, .doing = "trying lines: 2 of 5 do something", .looks = surprise_now.looks };
        return {};
    }
    SurpriseState surprised() override { return surprise_now; }
    std::string rot(int seconds) override // #113
    {
        surprise_now.rot = seconds;
        return {};
    }
    std::string mendRot(bool all) override
    {
        if (!surprise_now.rotted)
            return "there's nothing to mend";
        surprise_now.rotted = all ? 0 : surprise_now.rotted - 1;
        surprise_now.rot = all ? 0 : surprise_now.rot;
        return {};
    }
    std::vector<std::vector<Change>> turned_to; // #126
    std::string game_key = "a", turn_error;
    std::string gameKey() override { return game_key; }
    std::string justPlayed(const std::filesystem::path &file, JustPlayed &out) override
    {
        std::ofstream(file) << "moment";
        out = { game_key, "/tmp/a.sfc", {}, "mikael" };
        return {};
    }
    GameKnobs known; // #127
    std::vector<KnobShown> knobs() override
    {
        std::vector<KnobShown> out;
        if (game_key == "a")
            for (auto &k : known_knobs(known))
                out.push_back({ k, k.knob.picture });
        return out;
    }
    std::string foundKnob(const Knob &k, const std::filesystem::path &) override
    {
        std::erase_if(known.mine, [&](const Knob &m) { return m.at == k.at; });
        known.mine.push_back(k);
        return {};
    }
    std::string nameKnob(const std::vector<uint32_t> &at, const std::string &name) override
    {
        for (auto &k : known.mine)
            if (std::find(at.begin(), at.end(), k.at) != at.end())
                k.name = name;
        return {};
    }
    std::string forgetKnob(const std::vector<uint32_t> &at) override
    {
        std::erase_if(known.mine, [&](const Knob &k) { return std::find(at.begin(), at.end(), k.at) != at.end(); });
        return {};
    }
    std::set<uint32_t> kept_at;
    std::set<uint32_t> keptChanges() override { return kept_at; }
    std::string turnTo(const std::vector<Change> &changes) override
    {
        turned_to.push_back(changes);
        if (turn_error.empty())
            for (auto &c : changes)
            {
                c.value == c.was ? void(kept_at.erase(c.at)) : void(kept_at.insert(c.at));
                for (size_t i = 0; i < c.value.size(); i++)
                    now[c.at + i] = c.value[i];
            }
        return turn_error;
    }
    WhatIfState what_if; // #117
    std::vector<size_t> what_if_picked;
    std::string what_if_error;
    std::string whatIf(bool more) override
    {
        if (!what_if_error.empty())
            return what_if_error;
        if (!more)
            what_if.found.clear(), what_if.gallery++;
        what_if.looking = true, what_if.tried = 0, what_if.news.clear();
        return {};
    }
    std::string whatIfAbout(std::optional<size_t> who) override
    {
        if (!what_if_error.empty())
            return what_if_error;
        what_if = { .gallery = what_if.gallery + 1, .about = who ? "character " + std::to_string(*who + 1) : std::string() };
        return {};
    }
    void stopWhatIf() override { what_if.looking = false; }
    WhatIfState whatIfs() override { return what_if; }
    std::string pickWhatIf(size_t i) override
    {
        if (!what_if_error.empty())
            return what_if_error;
        what_if_picked.push_back(i);
        what_if.in.push_back(what_if.found[i]->words);
        return whatIf(false);
    }
    std::string undoWhatIf() override
    {
        what_if.in.pop_back();
        return whatIf(false);
    }
    void could(const std::string &words, uint8_t shade)
    {
        FunctionEffect e{ .entry = 1, .kind = FunctionEffect::Shows, .apart = 0.3, .from = 20 };
        e.without.w = e.with.w = 256, e.without.h = e.with.h = 224;
        e.without.rgb.assign(256 * 224 * 3, 200);
        e.with.rgb.assign(256 * 224 * 3, shade);
        what_if.tried += 5;
        what_if.found.push_back(std::make_shared<const WhatIfPicture>(WhatIfPicture{ {}, std::make_shared<const FunctionEffect>(e), words }));
    }
    std::vector<FunctionToTry> patches; // #108
    TriesState lines_now;
    int tries_stopped = 0;
    std::string tryEach(std::vector<FunctionToTry> p) override
    {
        patches = std::move(p);
        lines_now = { .looking = true, .of = patches.size(), .looks = lines_now.looks, .ask = lines_now.ask + 1 };
        return {};
    }
    TriesState triedEach() override { return lines_now; }
    void stopTrying() override { tries_stopped++, lines_now = { .looks = lines_now.looks, .ask = lines_now.ask }; }
    // The next one's answer.
    void tried(FunctionEffect::Kind kind, double apart = 0)
    {
        FunctionEffect e{ .entry = patches[lines_now.found.size()].entry, .kind = kind, .apart = apart, .from = 20 };
        if (apart > 0)
        {
            e.without.w = e.with.w = 256, e.without.h = e.with.h = 224;
            e.without.rgb.assign(256 * 224 * 3, 200);
            e.with.rgb.assign(256 * 224 * 3, 60);
        }
        lines_now.found.push_back(std::make_shared<const FunctionEffect>(e));
        if (lines_now.found.size() == lines_now.of)
            lines_now.looking = false, lines_now.looks++;
    }
    std::vector<StandIn> stand_in_choices; // #116
    std::vector<uint64_t> stand_in_seeds;
    std::vector<StandIn> standIns(uint32_t, uint64_t seed, size_t, std::string &why) override
    {
        stand_in_seeds.push_back(seed);
        why = "no other function there is called the same way";
        return stand_in_choices;
    }
    std::vector<std::pair<uint32_t, int>> skipped; // each skip
    std::string skip(uint32_t entry, int percent) override
    {
        skipped.push_back({ entry, percent });
        for (auto &r : rows)
            if (r.f.entry == entry)
                r.skips = percent;
        return {};
    }
    void forget(uint32_t entry) override { forgotten.push_back(entry); }

    // Change a function (#60): the busy one has a line of each kind; ROM bytes live in `now`.
    std::vector<uint8_t> clean = std::vector<uint8_t>(0x3000, 0xEA), now = clean;
    std::vector<std::pair<Change, bool>> applied; // the change, and on or off
    std::vector<Change> kept_changes;
    bool placed = false;
    std::vector<uint32_t> forgotten_changes;
    std::vector<ChangeOption> busy_options()
    {
        auto put = [&](uint32_t at, std::vector<uint8_t> bytes) { // once: later calls keep what was applied
            for (size_t i = 0; i < bytes.size() && !placed; i++)
                clean[at + i] = now[at + i] = bytes[i];
        };
        put(0x19EE, { 0xA9, 0x04 });       // LDA #$04
        put(0x19F0, { 0x69, 0x01 });       // ADC #$01
        put(0x19F2, { 0xF0, 0x02 });       // BEQ +2
        put(0x19F4, { 0xE6, 0x20 });       // INC $20
        put(0x19F6, { 0x20, 0x3C, 0x9D }); // JSR $9D3C
        put(0x19F9, { 0x9D, 0x00, 0x0D }); // STA $0D00,X
        placed = true;
        std::vector<ChangeOption> os(5);
        os[0] = { .at = 0x19EE, .address = 0x8099EE, .length = 2, .opcode = 0xA9, .kind = ChangeKind::Number, .text = "LDA #$04", .width = 1, .value = 4 };
        os[1] = { .at = 0x19F0, .address = 0x8099F0, .length = 2, .opcode = 0x69, .kind = ChangeKind::Number, .text = "ADC #$01", .width = 1, .value = 1, .other = 0xE9 };
        os[2] = { .at = 0x19F2, .address = 0x8099F2, .length = 2, .opcode = 0xF0, .kind = ChangeKind::Branch, .text = "BEQ $99F6", .value = 2 };
        os[3] = { .at = 0x19F4, .address = 0x8099F4, .length = 2, .opcode = 0xE6, .kind = ChangeKind::Math, .text = "INC $20", .other = 0xC6 };
        os[4] = { .at = 0x19F6, .address = 0x8099F6, .length = 3, .opcode = 0x20, .kind = ChangeKind::Skip, .text = "JSR $9D3C", .target = 0x1D3C, .call = CallType::Near };
        if (stores)
            os.push_back({ .at = 0x19F9, .address = 0x8099F9, .length = 3, .opcode = 0x9D, .operand = { 0x00, 0x0D }, .kind = ChangeKind::Store, .text = "STA $0D00,X" });
        return os;
    }
    bool stores = false; // a line that writes to memory too (#111)
    // Who sets a value (#112).
    WritesState writing;
    std::string cant_watch;
    int watches = 0;
    std::string watchWrites(uint32_t first, uint32_t last) override
    {
        if (!cant_watch.empty())
            return cant_watch;
        watches++;
        writing.watching = true, writing.first = first, writing.last = last;
        return {};
    }
    void stopWatchingWrites() override { writing = {}; }
    WritesState writes() override { return writing; }
    std::optional<FunctionRow> functionAt(uint32_t at) override
    {
        return at >= 0x19EE && at <= 0x19FB ? std::optional(rows[0]) : std::nullopt;
    }
    std::vector<ChangeOption> changeOptions(uint32_t entry) override
    {
        return entry == 0x0019EE ? busy_options() : std::vector<ChangeOption>{};
    }
    std::vector<FeedReading> changeFeeds(uint32_t entry) override
    {
        if (entry != 0x0019EE)
            return {};
        std::vector<FeedReading> feeds{ { Feed::Variable, "stored into $7E:0020" },
                 { Feed::Argument, "the sum is handed to a call (JSR $9D3C)" },
                 { Feed::StackPath, "the skipped block leaves the stack deeper: a later pull or return finds the wrong value" },
                 { Feed::Variable, "changes the memory directly: stored into $7E:0020" },
                 { Feed::Unknown, "can't tell whether the caller uses the result" } };
        if (stores)
            feeds.push_back({ Feed::Variable, "stored into $7E:0D00 (an array)" });
        return feeds;
    }
    // Running it again (#97): a jump in its first four bytes, the stub outside the fake ROM.
    bool repeats = false;
    std::string cant_repeat;
    int runs = 1;
    std::optional<Change> repeatChange(uint32_t entry, int times, std::string &why) override
    {
        why = cant_repeat;
        if (!repeats || entry != 0x0019EE)
            return std::nullopt;
        Change c;
        c.function = c.at = entry;
        c.kind = ChangeKind::Repeat;
        c.value = { 0x4C, uint8_t(times), 0xFF, 0xEA };
        c.was = { 0xA9, 0x04, 0x69, 0x01 };
        c.stub_at = 0x7F00;
        c.stub = std::vector<uint8_t>(size_t(times), 0xEA);
        return c;
    }
    int runsNow(uint32_t) override { return runs; }
    std::vector<uint8_t> romNow(uint32_t at, size_t n) override { return { now.begin() + at, now.begin() + at + n }; }
    std::vector<uint8_t> romClean(uint32_t at, size_t n) override { return { clean.begin() + at, clean.begin() + at + n }; }
    std::optional<std::vector<uint8_t>> redirectBytes(const ChangeOption &o, uint32_t entry) override
    {
        for (auto &r : rows)
            if (r.f.entry == entry && r.address && o.address && (*r.address >> 16) == (*o.address >> 16))
                return std::vector<uint8_t>{ 0x20, uint8_t(*r.address), uint8_t(*r.address >> 8) };
        return std::nullopt;
    }
    std::string applyChange(const Change &c, bool on_) override
    {
        if (!on)
            return "corruption is off";
        applied.push_back({ c, on_ });
        auto &bytes = on_ ? c.value : c.was;
        for (size_t i = 0; i < bytes.size(); i++)
            now[c.at + i] = bytes[i];
        return {};
    }
    std::string keepChange(const Change &c) override
    {
        kept_changes.push_back(c);
        for (auto &r : rows)
            if (r.f.entry == c.function)
            {
                std::erase_if(r.changes, [&](const Change &k) { return k.at == c.at; });
                r.changes.push_back(c);
            }
        return {};
    }
    void forgetChange(uint32_t at) override
    {
        forgotten_changes.push_back(at);
        for (auto &r : rows)
            std::erase_if(r.changes, [&](const Change &k) { return k.at == at; });
    }
    // Trying ahead (#78): asked for here, answered by finish_try (as the session does between frames).
    std::vector<Change> tries;
    std::optional<TriedChange> last;
    std::string tryChange(const Change &c) override
    {
        if (!on)
            return "corruption is off";
        tries.push_back(c);
        return {};
    }
    std::optional<TriedChange> lastTry() override { return last; }
    void finish_try(TryResult::Kind kind, const std::string &text)
    {
        TryResult r;
        r.kind = kind;
        r.text = text;
        last = TriedChange{ last ? last->id + 1 : 1, tries.back(), r };
    }
    std::string protect(uint32_t entry, bool on, bool deep) override
    {
        protects.push_back({ entry, on, deep });
        return {};
    }
    std::string setName(uint32_t entry, const std::string &name) override
    {
        named.push_back({ entry, name });
        for (auto &r : rows)
            if (r.f.entry == entry)
            {
                r.my_name = name;
                r.label = name;
            }
        return {};
    }
};
