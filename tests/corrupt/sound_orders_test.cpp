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
        CHECK(g.o.pack(g.frame).empty());
    }

    TEST_CASE("music moved over many frames goes as it is, and takes no sound off the list")
    {
        Game g;
        for (int n : { 5, 40, 90, 200 })
            g.say({ { 0, uint8_t(n) } }), g.say({ { 0, 0 } });
        g.o.set_swaps({ { 0, 40, 9 }, { 1, 0x40, 0x41 } });
        std::vector<uint8_t> got, sent;
        uint8_t n = 0;
        auto frame = [&](int pairs) { // the data on one port, a count on another, as the usual loader does
            std::vector<std::pair<int, uint8_t>> w;
            for (int i = 0; i < pairs; i++)
                w.push_back({ 1, 0x40 }), w.push_back({ 0, n++ });
            for (auto &[p, b] : w)
                sent.push_back(b);
            for (auto b : g.say(w))
                got.push_back(b);
        };
        frame(20);
        size_t began = 6; // the first writes can't be told from orders
        for (int i = 0; i < 30; i++)
            frame(i % 7 == 3 ? 4 : 60); // a frame the game was busy in
        CHECK(Bytes(got.begin() + long(began), got.end()) == Bytes(sent.begin() + long(began), sent.end()));
        g.say({});
        CHECK(g.numbers(0) == Bytes{ 40, 90, 200 }); // 5 was among its first writes
        CHECK(g.say({ { 0, 40 } }) == Bytes{ 9 }); // and orders are orders again
    }

    TEST_CASE("what looks like a transfer doesn't go on forever: a count left standing, something new every frame")
    {
        for (bool counted : { true, false })
        {
            CAPTURE(counted);
            Game g;
            for (int n : { 40, 90 })
                g.say({ { 1, uint8_t(n) } }), g.say({ { 1, 0 } });
            g.o.set_swaps({ { 1, 40, 9 } });
            std::vector<std::pair<int, uint8_t>> data;
            for (int i = 0; i < 40; i++)
                data.push_back({ 0, uint8_t(i) });
            g.say(data);
            // From here a word every frame: on another port than the count's, or one that changes each time.
            for (int i = 0; i < 40; i++)
                g.say({ { counted ? 2 : 3, uint8_t(counted ? 7 : 30 + i * 3) } });
            CHECK(g.say({ { 1, 40 } }) == Bytes{ 9 });
            size_t before = g.numbers(1).size();
            g.say({ { 1, 55 } });
            CHECK(g.numbers(1).size() == before + 1); // and it learns again
        }
    }

    TEST_CASE("a state taken in the middle of a transfer goes on as one")
    {
        Game g;
        g.o.set_swaps({ { 0, 5, 9 } });
        g.say(std::vector<std::pair<int, uint8_t>>(50, { 0, 7 }));
        auto kept = g.o.pack(g.frame);
        SoundOrders other;
        CHECK(other.unpack(kept.data(), kept.size(), 700)); // the core's count is another by then
        CHECK(other.write(0, 5, 701) == 5);
        CHECK(other.unpack(kept.data(), kept.size(), 700));
        CHECK(other.write(0, 5, 703) == 9);
    }

    TEST_CASE("swaps taken off while the game waits for its answer: it still gets its own")
    {
        Game g;
        g.o.set_swaps({ { 0, 5, 9 } });
        g.say({ { 0, 5 } });
        g.o.set_swaps({});
        CHECK(g.o.read(0, 9) == 5);
        auto kept = g.o.pack(g.frame);
        SoundOrders other;
        CHECK(other.unpack(kept.data(), kept.size(), 1));
        CHECK(other.read(0, 9) == 5);
        CHECK(g.say({ { 0, 9 } }) == Bytes{ 9 });
        CHECK(g.o.read(0, 9) == 9);
        CHECK(g.o.pack(g.frame).empty());
    }

    TEST_CASE("a list in any order becomes the one there is of it")
    {
        CHECK(tidy_swaps({ { 2, 9, 4 }, { 0, 7, 8 }, { 2, 9, 5 }, { 1, 3, 3 }, { 0, 6, 1 }, { 9, 1, 2 } }) ==
              std::vector<SoundSwap>{ { 0, 6, 1 }, { 0, 7, 8 }, { 2, 9, 5 } });
        auto r = parse_recipe(R"({"format": 1, "name": "x", "rules": [], "sounds": [{"port": 1, "asked": 4, "plays": 2}, {"port": 0, "asked": 1, "plays": 2}]})", {});
        REQUIRE(r.recipe);
        SoundOrders o;
        o.set_swaps(r.recipe->sounds);
        CHECK(o.swaps() == r.recipe->sounds);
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
        auto kept = g.o.pack(g.frame);
        SoundOrders other;
        CHECK(other.unpack(kept.data(), kept.size(), 1));
        CHECK(other.swaps() == g.o.swaps());
        CHECK(other.read(0, 2) == 1);
        CHECK_FALSE(other.unpack(kept.data(), kept.size() - 1, 1));
        CHECK(other.swaps().empty());
        CHECK(other.unpack(nullptr, 0, 1));
    }

    TEST_CASE("a recipe keeps them")
    {
        Recipe r;
        r.name = "door jump";
        r.sounds = { { 2, 0x21, 0x2B }, { 2, 0x2B, 0x21 } };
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
