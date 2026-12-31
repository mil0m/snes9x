#include "corrupt/looks.h"
#include "doctest/doctest.h"

using namespace corrupt;

TEST_SUITE("looks")
{
    TEST_CASE("never one twice, never nothing, and never further than there is")
    {
        LookPicker p(7);
        std::set<Look> all;
        int sprites = 0, near = 0;
        for (int i = 0; i < 400; i++)
        {
            auto l = p.next(16);
            CHECK(all.insert(l).second);
            CHECK(l != Look{});
            CHECK(l.sprite_far <= 16);
            CHECK(l.layer_far <= 16);
            sprites += l.sprite_near > 0;
            near += !l.sprite_far && !l.layer_far;
        }
        CHECK(sprites > 280);
        CHECK(near > 200);
        CHECK(LookPicker(3).next(0).sprite_far == 0);
    }

    TEST_CASE("wear: never one twice, always something wrong, one kind or two, all settings said")
    {
        WearPicker p(7);
        std::set<std::vector<std::pair<uint32_t, uint8_t>>> all;
        int sums = 0;
        for (int i = 0; i < 400; i++)
        {
            auto t = p.next();
            CHECK(all.insert(t.set).second);
            REQUIRE(t.set.size() == kCpuBytes);
            CpuBytes s{};
            for (auto [at, v] : t.set)
                s[at] = v;
            CHECK(cpu_slips(s));
            CHECK(!t.words.empty());
            sums += s[cpu::SumsOff] != 0;
            for (size_t k = 0; k < 4; k++)
                CHECK((s[2 * k] != 0) == (s[2 * k + 1] != 0));
        }
        CHECK(sums > 260);
    }

    TEST_CASE("in words")
    {
        CHECK(Look{}.words() == "as the game has it");
        CHECK(Look{ 4, 0, 0, 0 }.words() == "sprites from 128 bytes further on");
        CHECK(Look{ 181, 0, 0, 0 }.words() == "sprites from 5.7 KB further on");
        CHECK(Look{ 0, 2, 0, 2 }.words() == "all from 16 KB further on");
        CHECK(Look{ 0, 0, 32, 0 }.words() == "layers from 1 KB further on");
        CHECK(Look{ 32, 0, 0, 1 }.words() == "sprites from 1 KB, layers from 8 KB further on");
    }

    TEST_CASE("how far the settings reach")
    {
        PictureBytes s{};
        s[picture::SpriteNear] = 181;
        s[picture::LayerFar] = 3;
        CHECK(picture_reach(s.data(), true) == 5792);
        CHECK(picture_reach(s.data(), false) == 3 * 8192);
    }
}
