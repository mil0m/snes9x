#include "doctest/doctest.h"

#include "corrupt/cast_probe.h"
#include "corrupt/cast_rules.h"
#include "corrupt/rule_text.h"

#include <cstring>

using namespace corrupt;

namespace
{

// A game that draws from its work RAM: a player of two sprites at 0x10 (x) and 0x11 (y), another
// at 0x20/0x21 that is only drawn while 0x22 isn't touched, one kept in sixteenths at 0x30, a
// copy of the player's x at 0x40, and a camera at 0x50 that moves them all.
struct Stage : CoreAccess
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x100, 0);
    std::array<uint8_t, 544> oam{};
    Pads now{};
    bool can_save = true, unseen = false;
    int seen_frames = 0, floor = 220;
    std::vector<uint8_t> rom = { 0xA5, 0xA5 }; // its first byte: the player is drawn where they are

    Stage()
    {
        ram[0x10] = 100, ram[0x11] = 80;
        ram[0x20] = 50, ram[0x21] = 60, ram[0x22] = 1;
        ram[0x30] = 0x40, ram[0x31] = 0x0C; // 196 sixteenths: x 196
        for (int i = 0; i < 128; i++)
            oam[size_t(i) * 4 + 1] = 240;
    }
    std::vector<uint8_t> save_state() override { return can_save ? ram : std::vector<uint8_t>{}; }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        std::memcpy(ram.data(), s.data(), s.size());
        return true;
    }
    FrameSignals sample() override { return {}; }
    void begin_unseen() override { unseen = true; }
    void end_unseen() override { unseen = false; }
    Pads pads() override { return now; }
    void set_pads(const Pads &p) override { now = p; }
    void sprite(int i, int x, int y) { oam[size_t(i) * 4] = uint8_t(x), oam[size_t(i) * 4 + 1] = uint8_t(y); }
    void run_unseen_frame(bool) override
    {
        seen_frames += !unseen;
        ram[0x60]++;
        ram[0x40] = ram[0x10];
        if (ram[0x11] > floor)
            ram[0x11] = uint8_t(floor);
        int cam = ram[0x50] + (rom[0] == 0xA5 ? 0 : 7);
        sprite(0, ram[0x40] - cam, ram[0x11]);
        sprite(1, ram[0x40] - cam, ram[0x11] + 8);
        sprite(2, ram[0x20] - cam, ram[0x22] == 1 ? ram[0x21] : 240);
        sprite(3, ((ram[0x30] | ram[0x31] << 8) >> 4) - cam, 30);
    }
};

CastProbe look(Stage &core, uint32_t slice = 1000000)
{
    std::vector<uint32_t> read;
    for (uint32_t o = 0; o < 0x80; o++)
        read.push_back(o);
    CastProbe probe;
    REQUIRE(probe.start(core, read, core.ram.size()));
    auto before = core.ram;
    while (!probe.step(core, core.ram, [&] { return std::span<const uint8_t>(core.oam); }, {}, slice))
        CHECK(core.ram == before);
    CHECK(core.ram == before);
    return probe;
}

const CastMember *with_x(const CastProbe &p, uint32_t o)
{
    for (auto &c : p.cast)
        for (auto &m : c.x)
            if (m.offset == o)
                return &c;
    return nullptr;
}

} // namespace

TEST_SUITE("cast probe")
{
    TEST_CASE("everyone on the screen, each with the places of their own")
    {
        Stage core;
        core.now[0] = 0x0100;
        auto r = look(core);
        REQUIRE(r.cast.size() == 3);
        auto player = with_x(r, 0x10);
        REQUIRE(player);
        CHECK(player->sprites == std::vector<uint8_t>{ 0, 1 });
        CHECK(player->x.size() == 1); // not the copy, not the camera
        CHECK(player->x[0].sure);
        REQUIRE(player->y.size() == 1);
        CHECK(player->y[0].offset == 0x11);
        CHECK(player->left == 100);
        CHECK(player->bottom == 88);
        auto other = with_x(r, 0x20);
        REQUIRE(other); // though 0x22, beside it, switches it off
        CHECK(other->y[0].offset == 0x21);
        auto fine = with_x(r, 0x30);
        REQUIRE(fine);
        CHECK(fine->x[0].width == 2);
        CHECK(fine->y.empty());
        CHECK(core.now[0] == 0x0100);
        CHECK_FALSE(core.unseen);
        CHECK(core.seen_frames == 0);
        CHECK_FALSE(r.looking());
        CHECK(r.done() == 1);
    }

    TEST_CASE("a little at a time finds the same, while the game plays on")
    {
        Stage core;
        auto whole = look(core), slices = look(core, 8);
        REQUIRE(slices.cast.size() == whole.cast.size());
        CHECK(slices.played == whole.played);
        for (size_t i = 0; i < whole.cast.size(); i++)
            CHECK(slices.cast[i].sprites == whole.cast[i].sprites);
    }

    TEST_CASE("rules that change the ROM between two steps don't change the answer")
    {
        Stage core;
        std::vector<uint32_t> read;
        for (uint32_t o = 0; o < 0x80; o++)
            read.push_back(o);
        CastProbe probe;
        REQUIRE(probe.start(core, read, core.ram.size(), core.rom));
        for (int i = 0; !probe.step(core, core.ram, [&] { return std::span<const uint8_t>(core.oam); }, {}, 8, core.rom); i++)
        {
            CHECK(core.rom[1] == (i ? i & 0xFF : 0xA5)); // the running game's stays
            core.rom[0] = i % 2 ? 0xA5 : 0x60;
            core.rom[1] = uint8_t(i + 1);
        }
        CHECK(probe.cast.size() == 3);
        CHECK(with_x(probe, 0x10));
    }

    TEST_CASE("standing on the floor, up is enough, and it is marked as less sure")
    {
        Stage core;
        core.floor = 80;
        auto r = look(core);
        auto player = with_x(r, 0x10);
        REQUIRE(player);
        REQUIRE(player->y.size() == 1);
        CHECK(player->y[0].offset == 0x11);
        CHECK_FALSE(player->y[0].sure);
    }

    TEST_CASE("no state to be had: it doesn't start")
    {
        Stage core;
        core.can_save = false;
        CastProbe probe;
        std::vector<uint32_t> read = { 1, 2 };
        CHECK_FALSE(probe.start(core, read, core.ram.size()));
        CHECK(probe.step(core, core.ram, [&] { return std::span<const uint8_t>(core.oam); }, {}, 100));
        CHECK_FALSE(probe.looking());
    }

    TEST_CASE("cut out of the screen, inside its edges")
    {
        Picture screen;
        screen.w = 256, screen.h = 224;
        screen.rgb.assign(256 * 224 * 3, 0);
        screen.rgb[(41 * 256 + 30) * 3] = 200;
        SpriteSpots where{};
        where[3] = { 30, 40, false };
        where[4] = { 250, 40, true };
        auto p = cut_out(screen, where, { 3 }, { 8, 8, 16, 16 });
        CHECK(p.w == 8);
        CHECK(p.h == 8);
        CHECK(p.at(0, 0)[0] == 200);
        CHECK(cut_out(screen, where, { 4 }, { 8, 8, 16, 16 }).w == 6);
        CHECK(cut_out({}, where, { 4 }, { 8, 8, 16, 16 }).empty());
    }

    TEST_CASE("sprites as the table has them: the ninth bit of x and the size")
    {
        std::vector<uint8_t> oam(544, 0);
        oam[4] = 250, oam[5] = 10;
        oam[512] = 0b1100; // sprite 1: x 256 less, large
        auto s = read_sprites(oam);
        CHECK(s[1].x == -6);
        CHECK(s[1].y == 10);
        CHECK(s[1].large);
        CHECK(s[1].shown());
        CHECK_FALSE(s[2].large);
    }
}

namespace
{
    CastMember someone(uint32_t x, uint32_t y, int width)
    {
        CastMember c;
        c.sprites = { 1 };
        c.x = { { x + 0x100, width, false, false, { 1 } }, { x, width, false, true, { 1 } } }; // the surer one counts
        c.y = { { y, width, true, true, { 1 } } };
        return c;
    }
} // namespace

TEST_SUITE("cast rules")
{
    TEST_CASE("every one gives rules that can be added, on the places of who it is about")
    {
        SizedMemory sizes;
        auto you = someone(0x10, 0x12, 1), other = someone(0x20, 0x24, 1), fine = someone(0x30, 0x34, 2);
        for (auto what : { CastDo::Steps, CastDo::Mirrors, CastDo::Sticks, CastDo::Still, CastDo::Trembles })
            for (auto *who : { &other, &fine })
            {
                auto rules = cast_rules(what, *who, &you, "character 2");
                if (what == CastDo::Sticks && who == &fine)
                {
                    CHECK(rules.empty()); // pixels aren't sixteenths
                    continue;
                }
                REQUIRE(rules.size() >= 2);
                for (auto &r : rules)
                {
                    CAPTURE(r.name);
                    CHECK_FALSE(validate_rule(r, sizes));
                    CHECK(r.name.find("character 2") == 0);
                    CHECK((r.range.first == who->x[1].offset || r.range.first == who->x[1].offset + 1 ||
                           r.range.first == who->y[0].offset || r.range.first == who->y[0].offset + 1));
                }
            }
    }

    TEST_CASE("steps are as long on both sides, and a mirror turns only left and right")
    {
        auto you = someone(0x10, 0x12, 1), fine = someone(0x30, 0x34, 2);
        auto steps = cast_rules(CastDo::Steps, fine, &you, "it");
        CHECK(steps[0].op.amount == 16);
        CHECK(cast_rules(CastDo::Steps, you, &fine, "it")[0].op.amount == 1.0 / 16);
        auto mirror = cast_rules(CastDo::Mirrors, fine, &you, "it");
        CHECK(mirror[0].op.amount == -16);
        CHECK(mirror[1].op.amount == 16);
    }

    TEST_CASE("without you, only what doesn't need you")
    {
        auto other = someone(0x20, 0x24, 1);
        CHECK(cast_rules(CastDo::Steps, other, nullptr, "it").empty());
        CHECK(cast_rules(CastDo::Trembles, other, nullptr, "it").size() == 2);
        other.y.clear(); // only across is known
        CHECK(cast_rules(CastDo::Still, other, nullptr, "it").size() == 1);
    }
}
