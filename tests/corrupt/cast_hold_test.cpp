#include "corrupt/cast_hold.h"

#include "doctest/doctest.h"

using namespace corrupt;

TEST_SUITE("cast hold (#129)")
{
    TEST_CASE("every place of one direction goes along, each from what it held; one kept another way or in the way doesn't")
    {
        std::vector<uint8_t> ram(0x100, 0);
        ram[0x10] = 100, ram[0x20] = 40, ram[0x12] = 250, ram[0x30] = 0x80, ram[0x31] = 0x02;
        CastMember who;
        who.x = { { 0x20, 1, false, false, {} }, { 0x10, 1, false, true, {} }, { 0x30, 2, false, true, {} }, { 0x10, 1, false, true, {} } };
        who.y = { { 0x12, 1, true, true, {} }, { 0xFF, 2, true, true, {} } };
        CHECK(best_place(who.x)->offset == 0x10); // a sure one first
        auto held = take_hold(who, ram);
        REQUIRE(held.size() == 3);
        CHECK(held[0].offset == 0x10);
        auto bytes = moved_bytes(held, 24, 16);
        CHECK(bytes == std::vector<std::pair<uint32_t, uint8_t>>{ { 0x10, 124 }, { 0x20, 64 }, { 0x12, 255 } }); // stops at its end
        CHECK(moved_bytes(held, -200, 0)[0].second == 0);
        who.x = { { 0x30, 2, false, true, {} } }, who.y.clear();
        auto fine = moved_bytes(take_hold(who, ram), 1.5, 9);
        CHECK(fine == std::vector<std::pair<uint32_t, uint8_t>>{ { 0x30, 0x98 }, { 0x31, 0x02 } }); // sixteenths
        auto at = position_of(who, ram);
        CHECK(at.x == 0x280u);
        CHECK_FALSE(at.y);
        CHECK(take_hold({}, ram).empty());
    }

    TEST_CASE("where it stands now: with the camera or without, whichever has sprites there")
    {
        CastMember who;
        who.x = { { 0, 1, false, true, {} } }, who.y = { { 1, 1, true, true, {} } };
        who.left = 50, who.top = 60, who.right = 58, who.bottom = 76;
        SpriteSpots sprites;
        sprites.fill({ 0, 240, false });
        sprites[7] = { 70, 60, false }, sprites[9] = { 78, 76, false };
        CastPosition then{ 100, 100 }, now{ 120, 100 };
        std::array<uint16_t, 8> a{}, b{};
        auto s = spot_of(who, then, now, a, b, sprites);
        CHECK(s.shown);
        CHECK(s.left == 70);
        CHECK(s.top == 60);
        a[2] = 1020, b[2] = 16; // the second background went 20 on, past its end: it stands where it stood
        sprites[7] = { 50, 60, false }, sprites[9] = { 58, 76, false };
        s = spot_of(who, then, now, a, b, sprites);
        CHECK(s.shown);
        CHECK(s.left == 50);
        sprites.fill({ 0, 240, false });
        CHECK_FALSE(spot_of(who, then, now, a, b, sprites).shown);
    }

    TEST_CASE("a throw ends by itself")
    {
        Flight f{ 8, -6 };
        double x = 0;
        int frames = 0;
        for (; !f.over() && frames < 1000; frames++)
            x += f.vx, f.next();
        CHECK(frames < 90);
        CHECK(x > 60);
        CHECK(x < 120);
        CHECK(Flight{}.over());
    }
}
