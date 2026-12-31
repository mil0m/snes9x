#include "corrupt/recipe_json.h"
#include "corrupt/sound_orders.h"
#include "doctest/doctest.h"

#include <set>

using namespace corrupt;

namespace
{
struct Game
{
    SoundOrders o;
    uint32_t frame = 0;
    std::vector<uint8_t> say(std::vector<std::pair<int, uint8_t>> writes)
    {
        std::vector<uint8_t> got;
        frame++;
        o.begin_frame();
        for (auto [p, b] : writes)
            got.push_back(o.write(p, b, frame));
        o.end_frame();
        return got;
    }
    std::vector<uint8_t> numbers(int port)
    {
        std::vector<uint8_t> n;
        for (auto &s : o.orders())
            if (s.port == port)
                n.push_back(s.number);
        return n;
    }
};
using Bytes = std::vector<uint8_t>;
} // namespace

TEST_SUITE("sound orders")
{
    TEST_CASE("learns the numbers of each port, but not nothing, commands, counters or what opens a transfer")
    {
        Game g;
        for (int i = 0; i < 8; i++)
            g.say({ { 0, 0 }, { 0, uint8_t(0x20 + i % 3) }, { 1, uint8_t(i) }, { 2, 0xFE } });
        CHECK(g.numbers(0) == Bytes{ 0x20, 0x21, 0x22 });
        CHECK(g.o.counts(1));
        CHECK(g.numbers(1).empty());
        CHECK(g.numbers(2).empty());
        CHECK(g.o.orders()[0] == SoundOrder{ 0, 0x20, 3, 1 });

        g.say({ { 3, 0x11 } });
        g.say({ { 3, 0x12 } });
        CHECK(g.numbers(3) == Bytes{ 0x11, 0x12 });
        std::vector<std::pair<int, uint8_t>> upload;
        for (int i = 0; i < 400; i++)
            upload.push_back({ 0, uint8_t(i) });
        g.say(upload);
        CHECK(g.numbers(3) == Bytes{ 0x11 });  // 12 came right before it
        CHECK(g.numbers(0) == Bytes{ 0x20, 0x21, 0x22 }); // and nothing was learned from the data
    }

    TEST_CASE("a swapped number goes to the chip as the other, and its answer comes back as the game's own")
    {
        Game g;
        g.o.set_swaps({ { 2, 0x2B, 0x21 }, { 2, 0x21, 0x2B } });
        CHECK(g.say({ { 2, 0x2B }, { 2, 0x30 }, { 1, 0x2B }, { 2, 0x2B } }) == Bytes{ 0x21, 0x30, 0x2B, 0x21 });
        CHECK(g.o.read(2, 0x21) == 0x2B);
        CHECK(g.o.read(2, 0x00) == 0x00); // the chip says something of its own
        CHECK(g.o.read(1, 0x21) == 0x21);
        g.say({ { 2, 0 } });
        CHECK(g.o.read(2, 0x21) == 0x21);

        // Data moved over goes as it is.
        std::vector<std::pair<int, uint8_t>> upload(100, { 2, 0x2B });
        auto got = g.say(upload);
        CHECK(std::count(got.begin(), got.end(), 0x2B) == 100 - SoundOrders::kTransfer);
        CHECK(g.o.read(2, 0x21) == 0x21);
        g.o.set_swaps({});
        CHECK(g.say({ { 2, 0x2B } }) == Bytes{ 0x2B });
        CHECK(g.o.pack().empty());
    }

    TEST_CASE("mixing gives everyone another of the same port, once each; one alone stays")
    {
        Game g;
        for (int n : { 3, 9, 4, 30, 5 })
            g.say({ { 0, uint8_t(n) }, { 3, 0x50 } });
        for (uint64_t seed = 1; seed < 30; seed++)
        {
            Rng rng(seed);
            auto swaps = g.o.mix(rng);
            CHECK(swaps.size() == 5);
            std::set<int> to;
            for (auto &s : swaps)
            {
                CHECK(s.port == 0);
                CHECK(s.asked != s.plays);
                to.insert(s.plays);
            }
            CHECK(to == std::set<int>{ 3, 4, 5, 9, 30 });
        }
    }

    TEST_CASE("runs nobody sees teach nothing, and a save state brings the swaps and the open answer along")
    {
        Game g;
        g.o.write(0, 0x44, 900);
        g.say({ { 0, 1 } });
        CHECK(g.numbers(0) == Bytes{ 1 });
        g.o.set_swaps({ { 0, 1, 2 }, { 3, 7, 8 } });
        g.say({ { 0, 1 } });
        auto kept = g.o.pack();
        SoundOrders other;
        CHECK(other.unpack(kept.data(), kept.size()));
        CHECK(other.swaps() == g.o.swaps());
        CHECK(other.read(0, 2) == 1);
        CHECK_FALSE(other.unpack(kept.data(), kept.size() - 1));
        CHECK(other.swaps().empty());
        CHECK(other.unpack(nullptr, 0));
    }

    TEST_CASE("a recipe keeps them")
    {
        Recipe r;
        r.name = "door jump";
        r.sounds = { { 2, 0x2B, 0x21 }, { 2, 0x21, 0x2B } };
        auto again = parse_recipe(write_recipe(r), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->sounds == r.sounds);
        for (const char *bad : { R"({"port": 4, "asked": 1, "plays": 2})", R"({"port": 1, "asked": 0, "plays": 2})",
                                 R"({"port": 1, "asked": 1, "plays": 256})", R"({"port": 1, "asked": "x", "plays": 2})", "7" })
        {
            CAPTURE(bad);
            CHECK_FALSE(parse_recipe(std::string(R"({"format": 1, "name": "x", "rules": [], "sounds": [)") + bad + "]}", {}).recipe);
        }
        CHECK_FALSE(parse_recipe(R"({"format": 1, "name": "x", "rules": [], "sounds": 5})", {}).recipe);
    }
}
