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
            REQUIRE(t.set.size() == cpu::OnePlaces); // the single places are left as they are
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

    TEST_CASE("one place at a time (#140): each that ran by one, then by eight, then the other way; beside those there are")
    {
        PlacePicker p;
        CHECK_FALSE(p.next());
        std::map<uint32_t, uint8_t> ran{ { 0x808468, 0 }, { 0x80AB66, 2 }, { 0x7E2000, 1 } };
        p.start(ran, 5);
        std::vector<int> offs;
        std::set<std::pair<uint32_t, int>> all;
        while (auto one = p.next())
        {
            CHECK(ran.at(one->pc) == one->kind);
            offs.push_back(one->off);
            all.insert({ one->pc, one->off });
        }
        CHECK(offs == std::vector<int>{ 1, 1, 1, 8, 8, 8, -1, -1, -1, -8, -8, -8 });
        CHECK(all.size() == 12);

        CpuBytes now{};
        auto put = [&](uint32_t pc, int off) {
            auto s = beside(PlacePicker::settings({ pc, 0, off }), now);
            for (auto [at, v] : s.set)
                now[at] = v;
            return s.set[0].first;
        };
        for (uint32_t k = 0; k < kOnePlaces; k++)
            CHECK(put(0x808000 + k, 1) == cpu::OnePlaces + 4 * k);
        CHECK(put(0x808003, 8) == cpu::OnePlaces + 12); // the same place again: wrong by another
        CHECK(cpu_slip(now, 0x808003, 0) == 8);
        now[cpu::OnePlaces + 8] = 0; // taken out
        CHECK(put(0x809000, -1) == cpu::OnePlaces + 8);
        CHECK(put(0x80A000, 1) == cpu::Count - 4); // full: the last gives way
        CHECK(cpu_slip(now, 0x809000, 1) == -1);
        CHECK(cpu_slip(now, 0x808007, 1) == 0);
        SettingsTry wear{ { { 0, 1 } }, "" };
        CHECK(beside(wear, now).set == wear.set);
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
