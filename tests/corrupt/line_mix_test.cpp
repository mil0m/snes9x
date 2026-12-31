#include "doctest/doctest.h"

#include "corrupt/line_mix.h"

#include <cstring>
#include <set>

using namespace corrupt;

namespace
{
// A game whose lines are the bytes 0x10 to 0x1F: a changed one paints a square of its own, except that
// line 3 does nothing, line 4 crashes it, line 5 stops the picture, line 6 covers it all, and lines
// 0 and 1 crash it when both are changed.
struct Lines : CoreAccess
{
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x40, 0xEA);
    int frame = 0;
    bool lonely = false; // any two together crash it
    bool on(int l) const { return rom[size_t(0x10 + l)] == 0xEA; }
    std::vector<uint8_t> save_state() override
    {
        std::vector<uint8_t> out(sizeof frame);
        std::memcpy(out.data(), &frame, sizeof frame);
        return out;
    }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        std::memcpy(&frame, s.data(), sizeof frame);
        return true;
    }
    int changed() const
    {
        int n = 0;
        for (int l = 0; l < 16; l++)
            n += !on(l);
        return n;
    }
    void run_unseen_frame(bool) override { frame += on(5); }
    FrameSignals sample() override
    {
        FrameSignals f;
        f.cpu_halted = !on(4) || (!on(0) && !on(1)) || (lonely && changed() > 1);
        uint64_t look = uint64_t(frame) << 16;
        for (int l = 0; l < 16; l++)
            look |= uint64_t(!on(l) && l != 3) << l;
        f.picture_hash = look;
        return f;
    }
    bool picture(Picture &out, bool) override
    {
        out.w = 64, out.h = 64;
        out.rgb.assign(64 * 64 * 3, uint8_t(on(6) ? 0 : 90));
        for (int l = 0; l < 16; l++)
            if (!on(l) && l != 3)
                std::memset(&out.rgb[size_t(l) * 64 * 4 * 3], 255, 64 * 3);
        return true;
    }
};

std::vector<Change> all_lines(std::vector<int> which)
{
    std::vector<Change> out;
    for (int l : which)
    {
        Change c;
        c.function = 0x10;
        c.at = uint32_t(0x10 + l);
        c.was = { 0xEA };
        c.value = { 1 };
        out.push_back(c);
    }
    return out;
}

std::set<int> run(Lines &game, LineMix &mix, uint32_t slice)
{
    auto rom = game.rom;
    int frame = game.frame, steps = 0;
    while (!mix.step(game, game.rom, {}, slice))
    {
        REQUIRE(++steps < 100000);
        CHECK(game.rom == rom);
        CHECK(game.frame == frame);
    }
    CHECK(game.rom == rom);
    CHECK_FALSE(mix.looking());
    std::set<int> out;
    for (auto &c : mix.chosen)
        out.insert(int(c.at) - 0x10);
    return out;
}
} // namespace

TEST_SUITE("line mix")
{
    TEST_CASE("three lines that do something, and go on together")
    {
        for (uint32_t slice : { 1000000u, 11u })
        {
            Lines game;
            LineMix mix;
            REQUIRE(mix.start(game, all_lines({ 4, 0, 3, 1, 5, 6, 7, 8 }), game.rom));
            auto got = run(game, mix, slice);
            CHECK(got.size() == 3);
            for (int l : got)
                CHECK((l == 0 || l == 1 || l == 7 || l == 8)); // not the ones that stop it, nor the one that covers all
            CHECK_FALSE((got.count(0) && got.count(1)));
        }
    }
    TEST_CASE("it gives up when none of the first ones does anything")
    {
        Lines game;
        LineMixConfig cfg;
        cfg.hopeless = 3;
        LineMix mix(cfg);
        REQUIRE(mix.start(game, all_lines({ 3, 3, 3, 3, 3, 3, 3, 7 }), game.rom));
        CHECK(run(game, mix, 10).empty());
        CHECK(mix.tried() < 7);
        REQUIRE(mix.start(game, all_lines({ 3, 3, 7, 3, 3, 3 }), game.rom)); // one is enough to go on
        CHECK(run(game, mix, 10) == std::set<int>{ 7 });
    }
    TEST_CASE("it stops trying lines once enough do something")
    {
        Lines game;
        LineMixConfig cfg;
        cfg.enough = 3;
        LineMix mix(cfg);
        REQUIRE(mix.start(game, all_lines({ 7, 8, 9, 10, 11, 12, 13 }), game.rom));
        while (!mix.together())
            REQUIRE_FALSE(mix.step(game, game.rom, {}, 10));
        CHECK(mix.tried() == 3);
        CHECK(run(game, mix, 100) == std::set<int>{ 7, 8, 9 });
    }
    TEST_CASE("where little shows it stops trying after a while")
    {
        Lines game;
        LineMixConfig cfg;
        cfg.most = 4;
        LineMix mix(cfg);
        REQUIRE(mix.start(game, all_lines({ 7, 3, 3, 3, 3, 3, 3, 8 }), game.rom));
        while (!mix.together())
            REQUIRE_FALSE(mix.step(game, game.rom, {}, 10));
        CHECK(mix.tried() == 4);
        CHECK(run(game, mix, 100) == std::set<int>{ 7 });
    }
    TEST_CASE("what covers the picture only when there's nothing gentler")
    {
        Lines game;
        LineMix mix;
        REQUIRE(mix.start(game, all_lines({ 6, 3 }), game.rom));
        CHECK(run(game, mix, 1000000) == std::set<int>{ 6 });
        LineMixConfig cfg;
        cfg.gentle_only = true; // Slow Rot: rather nothing this time
        LineMix gentle(cfg);
        REQUIRE(gentle.start(game, all_lines({ 6, 3 }), game.rom));
        CHECK(run(game, gentle, 1000000).empty());
    }
    TEST_CASE("not what the instant revert would take back")
    {
        Lines game;
        std::vector<uint8_t> flags(game.rom.size(), 0);
        LineMix mix;
        // Line 7 lands by itself, 8 and 9 only together.
        mix.take_derail = [&]() -> std::optional<DerailWatch::Note> {
            if (!game.on(7) || (!game.on(8) && !game.on(9)))
                return DerailWatch::Note{ Landing::Brk, 0x8000, { 0x17, 0x18 } };
            return std::nullopt;
        };
        REQUIRE(mix.start(game, all_lines({ 7, 8, 9, 10, 11 }), game.rom));
        while (!mix.step(game, game.rom, flags, 1000000))
            ;
        std::set<uint32_t> got;
        for (auto &c : mix.chosen)
            got.insert(c.at - 0x10);
        CHECK(got.size() == 3);
        CHECK_FALSE(got.count(7));
        CHECK_FALSE((got.count(8) && got.count(9)));
    }
    TEST_CASE("nothing does anything: nothing; nothing goes together: one alone")
    {
        Lines game;
        LineMix mix;
        REQUIRE(mix.start(game, all_lines({ 3, 4, 5 }), game.rom));
        CHECK(run(game, mix, 1000000).empty());
        game.lonely = true;
        REQUIRE(mix.start(game, all_lines({ 7, 8, 9, 10 }), game.rom));
        CHECK(run(game, mix, 1000000) == std::set<int>{ 7 });
        REQUIRE(mix.start(game, {}, game.rom));
        CHECK(run(game, mix, 1000000).empty());
    }
}
