#include "corrupt/moment_mix.h"
#include "doctest/doctest.h"

#include <numeric>

using namespace corrupt;

TEST_SUITE("a kept moment mixed in (#132)")
{
    TEST_CASE("pieces hold what was there then, differ where the game reads, come once each, and leave the stack alone")
    {
        std::vector<uint8_t> now(0x20000, 1), then(0x20000, 1);
        for (uint32_t o = 0x1D00; o < 0x2100; o++)
            then[o] = 9;
        for (uint32_t o = 0x10000; o < 0x10040; o++)
            then[o] = 7;
        std::vector<uint32_t> reads(0x11000);
        std::iota(reads.begin(), reads.end(), 0u);
        MixPicker p(5);
        CHECK_FALSE(p.next());
        p.start(now, then, reads);
        CHECK(p.differing() == 0x100 + 0x100 + 0x40);
        std::set<std::pair<uint32_t, size_t>> seen;
        size_t pieces = 0, around_stack = 0;
        while (auto m = p.next())
        {
            pieces++;
            REQUIRE(m->was.size() == m->value.size());
            CHECK(m->at % m->value.size() == 0);
            CHECK(seen.insert({ m->at, m->value.size() }).second);
            size_t differ = 0;
            for (uint32_t i = 0; i < m->value.size(); i++)
            {
                uint32_t o = m->at + i;
                bool stack = o >= 0x1E00 && o < 0x2000;
                CHECK(m->was[i] == now[o]);
                CHECK(m->value[i] == (stack ? now[o] : then[o]));
                differ += m->value[i] != m->was[i];
                around_stack += stack && m->value.size() >= 4096;
            }
            CHECK(differ > 0);
        }
        CHECK(pieces > 20);
        CHECK(around_stack > 0);
        // The same moment: nothing to put in.
        p.start(now, now, reads);
        CHECK_FALSE(p.next());
    }

    TEST_CASE("half the tries stay with a piece that gave something")
    {
        std::vector<uint8_t> now(0x20000, 1), then(0x20000, 2);
        std::vector<uint32_t> reads(0x20000);
        std::iota(reads.begin(), reads.end(), 0u);
        MixPicker p(5);
        p.start(now, then, reads);
        p.was_new({ 0x8000, std::vector<uint8_t>(1024), std::vector<uint8_t>(1024) });
        int near = 0;
        for (int i = 0; i < 40; i++)
        {
            auto m = p.next();
            REQUIRE(m);
            near += m->at < 0x8400 && m->at + m->value.size() > 0x8000;
        }
        CHECK(near >= 5);
        CHECK(near <= 32);
    }
}
