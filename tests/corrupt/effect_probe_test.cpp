#include "doctest/doctest.h"

#include "corrupt/effect_probe.h"

#include <cstring>

using namespace corrupt;

namespace
{
constexpr uint8_t kOn = 0xA5, kReturn = 0x60;

// A game of six functions, each at 16 times its number: 0 moves a dot, 1 draws a square, 2 plays a
// note every eighth frame, 3 does nothing, 4 keeps the frame going, 5 reboots the console when it's missing.
struct Toy : CoreAccess
{
    std::span<uint8_t> marks; // what watch_rom_use was given
    bool can_watch = false;
    int seen = 0; // unseen frames played
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x100, 0xEA);
    struct State
    {
        int dot = 0, frame = 0;
        bool square = false;
    } s;
    std::vector<Note> notes;
    uint32_t reboots = 7;
    int running = 0; // frames the game that plays on had
    bool unseen = false, can_save = true, broken = false;
    Pads now{};

    Toy()
    {
        for (int f = 0; f < 6; f++)
            rom[size_t(f) * 16] = kOn;
    }
    bool on(int f) const { return rom[size_t(f) * 16] == kOn; }
    std::vector<uint8_t> save_state() override
    {
        std::vector<uint8_t> out(can_save ? sizeof s : 0);
        if (can_save)
            std::memcpy(out.data(), &s, sizeof s);
        return out;
    }
    bool load_state(const std::vector<uint8_t> &from) override
    {
        std::memcpy(static_cast<void *>(&s), from.data(), sizeof s);
        return true;
    }
    bool watch_rom_use(std::span<uint8_t> m) override
    {
        marks = can_watch ? m : std::span<uint8_t>{};
        return can_watch || m.empty();
    }
    void mark(int f)
    {
        if (!marks.empty())
            marks[size_t(f) * 16] = 1;
    }
    void frame()
    {
        for (int f : { 1, 4, 5 })
            mark(f);
        if (now[0])
            mark(0);
        if ((s.frame + 1) % 8 == 0)
            mark(2);
        if (!on(4))
            return;
        s.frame++;
        s.dot += on(0) && now[0];
        s.square = on(1);
        if (on(2) && s.frame % 8 == 0)
            notes.push_back({ 1, 4 });
        if (!on(5) || broken)
            reboots += s.frame % 50 == 0;
    }
    FrameSignals sample() override
    {
        FrameSignals f;
        f.picture_hash = uint64_t(s.dot) * 2 + s.square + (uint64_t(s.frame) << 32);
        f.reboots = reboots;
        return f;
    }
    bool picture(Picture &out, bool) override
    {
        out.w = 64, out.h = 64;
        out.rgb.assign(64 * 64 * 3, 0);
        auto paint = [&](int x, int y, int side) {
            for (int j = y; j < y + side; j++)
                for (int i = x; i < x + side; i++)
                    std::memset(&out.rgb[size_t(j % 64 * 64 + i % 64) * 3], 255, 3);
        };
        paint(s.dot, 2, 2);
        if (s.square)
            paint(30, 30, 16);
        return true;
    }
    void begin_unseen() override { unseen = true, notes.clear(); }
    void end_unseen() override { unseen = false; }
    void run_unseen_frame(bool) override { frame(), seen++; }
    std::vector<Note> notes_waiting() override { return notes; }
    void set_notes_waiting(std::vector<Note> n) override { notes = std::move(n); }
    Pads pads() override { return now; }
    void set_pads(const Pads &p) override { now = p; }
};

std::vector<FunctionToTry> all()
{
    std::vector<FunctionToTry> f;
    for (uint32_t i = 0; i < 6; i++)
        f.push_back({ i * 16, { kReturn } });
    return f;
}
} // namespace

TEST_SUITE("effect probe")
{
    TEST_CASE("each function's part in the game is told, however the frames are dealt out")
    {
        for (uint32_t slice : { 1000000u, 7u, 1u })
        {
            Toy toy;
            for (int i = 0; i < 20; i++)
                toy.frame();
            EffectProbe probe;
            REQUIRE(probe.start(toy, all(), toy.rom));
            auto state = toy.save_state();
            auto rom = toy.rom;
            int steps = 1;
            while (!probe.step(toy, toy.rom, {}, slice))
            {
                steps++;
                REQUIRE(steps < 100000);
                CHECK(toy.save_state() == state);
                CHECK(toy.rom == rom);
                CHECK_FALSE(toy.unseen);
            }
            CHECK(toy.save_state() == state);
            CHECK(toy.rom == rom);
            CHECK(toy.now == Pads{});
            REQUIRE(probe.effects.size() == 6);
            CHECK(probe.effects[0].kind == FunctionEffect::Shows);
            CHECK_FALSE(probe.effects[0].sound);
            CHECK(probe.effects[1].kind == FunctionEffect::Shows);
            CHECK(probe.effects[1].apart == doctest::Approx(256.0 / 4096));
            CHECK(probe.effects[1].from == 10);
            CHECK(probe.effects[2].kind == FunctionEffect::Sound);
            CHECK(probe.effects[2].with.empty());
            CHECK(probe.effects[3].kind == FunctionEffect::Nothing);
            CHECK(probe.effects[4].kind == FunctionEffect::Freezes);
            CHECK(probe.effects[5].kind == FunctionEffect::Crashes);
            CHECK(probe.effects[5].from == 30); // it had 20 behind it
            auto box = differing_box(probe.effects[1].with, probe.effects[1].without);
            CHECK(box.left == 30);
            CHECK(box.bottom == 46);
            auto square = cut(probe.effects[1].without, box);
            CHECK(square.w == 16);
            CHECK(square.at(0, 0)[0] == 255);
        }
    }

    TEST_CASE("a patch of several bytes is put in whole and taken out whole (#108)")
    {
        Toy toy;
        auto rom = toy.rom;
        EffectProbe probe;
        // Over function 1 and up to the last byte; one that doesn't fit isn't tried.
        REQUIRE(probe.start(toy, { { 15, { 1, 2, 3 } }, { 0xFE, { 9, 9 } }, { 0xFF, { 9, 9 } } }, toy.rom));
        CHECK(probe.of() == 2);
        while (!probe.step(toy, toy.rom, {}, 7))
            CHECK(toy.rom == rom);
        CHECK(toy.rom == rom);
        CHECK(probe.effects[0].entry == 15);
        CHECK(probe.effects[0].kind == FunctionEffect::Shows);
        CHECK(probe.effects[1].kind == FunctionEffect::Nothing);
    }

    TEST_CASE("bytes the game doesn't use are skipped, others start where they are first used; the answers are the same")
    {
        for (uint32_t slice : { 1000000u, 7u, 1u })
        {
            Toy plain, watched;
            watched.can_watch = true;
            EffectProbe a, b;
            // 3 is never run; 0x35 neither.
            auto ask = all();
            ask.push_back({ 0x35, { 1, 2 } });
            ask.push_back({ 0x36, { 1 }, { { 16, { kReturn } } } }); // not here, but at its second place
            REQUIRE(a.start(plain, ask, plain.rom));
            REQUIRE(b.start(watched, ask, watched.rom));
            auto rom = watched.rom;
            while (!a.step(plain, plain.rom, {}, slice))
                ;
            while (!b.step(watched, watched.rom, {}, slice))
            {
                CHECK(watched.marks.empty()); // the game that plays on isn't watched
                CHECK(watched.rom == rom);
            }
            CHECK(watched.marks.empty());
            CHECK(a.unused == 0);
            CHECK(b.unused == 2);
            CHECK(b.played < a.played);
            CHECK(watched.seen < plain.seen);
            REQUIRE(a.effects.size() == ask.size());
            REQUIRE(b.effects.size() == ask.size());
            for (size_t i = 0; i < ask.size(); i++)
            {
                CAPTURE(i);
                CHECK(a.effects[i].entry == b.effects[i].entry);
                CHECK(a.effects[i].kind == b.effects[i].kind);
                CHECK(a.effects[i].apart == b.effects[i].apart);
                CHECK(a.effects[i].from == b.effects[i].from);
                CHECK(a.effects[i].sound == b.effects[i].sound);
                CHECK(a.effects[i].with.rgb == b.effects[i].with.rgb);
                CHECK(a.effects[i].without.rgb == b.effects[i].without.rgb);
            }
        }
    }

    TEST_CASE("the game and its ROM go on changing between two steps; the answers stay the same")
    {
        Toy toy;
        EffectProbe probe;
        REQUIRE(probe.start(toy, all(), toy.rom));
        int steps = 0;
        while (!probe.step(toy, toy.rom, {}, 40))
        {
            toy.set_pads({ 1 });
            toy.frame();
            toy.reboots++;                                     // the player reset it
            toy.rom[0x10] = steps++ % 2 ? kOn : kReturn;       // a rule turns the square off and on
            toy.rom[0x55] = uint8_t(steps);
            uint8_t before = toy.rom[0x10];
            CHECK((before == kOn || before == kReturn));
        }
        CHECK(toy.now == Pads{ 1 });
        CHECK(toy.rom[0x55] == uint8_t(steps));
        REQUIRE(probe.effects.size() == 6);
        CHECK(probe.effects[1].kind == FunctionEffect::Shows);
        CHECK(probe.effects[3].kind == FunctionEffect::Nothing);
        CHECK(probe.effects[5].kind == FunctionEffect::Crashes);
    }

    TEST_CASE("what the instant revert would take back: a landing while these bytes are changed, and theirs")
    {
        Toy toy;
        std::vector<uint8_t> flags(toy.rom.size(), codeflag::Opcode);
        EffectProbe probe;
        int asked = 0;
        // The tracer: it lands each time the square's function is off, and blames whatever is marked.
        uint32_t blamed = 0x10;
        probe.take_derail = [&]() -> std::optional<DerailWatch::Note> {
            asked++;
            for (uint32_t f = 0; f < 6; f++) // only the one that's off is marked
                CHECK(((flags[f * 16] & codeflag::Changed) != 0) == (toy.rom[f * 16] == kReturn));
            if (toy.rom[0x10] != kReturn)
                return std::nullopt;
            CHECK((flags[0x10] & codeflag::Changed));
            return DerailWatch::Note{ Landing::Brk, 0x8000, { blamed } };
        };
        for (uint32_t slice : { 1000000u, 7u })
            for (uint32_t at : { 0x10u, 0x3Fu })
            {
                blamed = at;
                REQUIRE(probe.start(toy, all(), toy.rom));
                while (!probe.step(toy, toy.rom, flags, slice))
                    CHECK(std::count(flags.begin(), flags.end(), codeflag::Opcode) == long(flags.size()));
                CHECK(std::count(flags.begin(), flags.end(), codeflag::Opcode) == long(flags.size()));
                for (auto &e : probe.effects)
                    CHECK(e.lands == (e.entry == 0x10 && at == 0x10));
            }
        CHECK(asked > 0);
    }

    TEST_CASE("no answers when it can't start, or goes wrong with every function on")
    {
        Toy toy;
        toy.can_save = false;
        EffectProbe probe;
        CHECK_FALSE(probe.start(toy, all(), toy.rom));
        CHECK_FALSE(probe.looking());
        CHECK(probe.step(toy, toy.rom, {}, 100));
        toy.can_save = true;
        toy.broken = true;
        REQUIRE(probe.start(toy, all(), toy.rom));
        while (!probe.step(toy, toy.rom, {}, 100))
            ;
        CHECK(probe.effects.empty());
        CHECK_FALSE(probe.looking());
        toy.broken = false;
        CHECK(probe.start(toy, { { 0x9000, { kReturn } } }, toy.rom)); // past the end: nothing to try
        while (!probe.step(toy, toy.rom, {}, 1000))
            ;
        CHECK(probe.effects.empty());
    }
}
