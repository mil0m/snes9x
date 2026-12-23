#include "doctest/doctest.h"
#include "corrupt/state_vars.h"

#include <random>

using namespace corrupt;

namespace
{

StateObservation jump(uint32_t index, std::vector<StateRead> reads, bool through_pointer = false)
{
    StateObservation o;
    o.index = index;
    o.through_pointer = through_pointer;
    o.target = 0x808000 + index * 0x10;
    for (auto &r : reads)
        o.read[o.reads++] = r;
    return o;
}

} // namespace

TEST_CASE("a game mode is found with the values it held (#28)")
{
    StateLog log;
    std::mt19937 rng{ 3 };
    for (int i = 0; i < 200; i++)
    {
        uint16_t mode = uint16_t(std::vector<int>{ 0, 1, 2, 7 }[size_t(i / 50)]);
        log.note(0x1000, jump(mode * 2u, { { 0x0100, mode, false, true },          // the mode
                                           { 0x0042, uint16_t(i & 0xFF), false, false }, // a counter
                                           { 0x0050, 1, false, true },              // a constant
                                           { 0x0060, uint16_t(rng() % 4), false, true } })); // unrelated
    }
    auto vars = find_state_variables(log);
    REQUIRE(vars.size() == 1);
    CHECK(vars[0].site == 0x1000);
    CHECK(vars[0].stride == 2);
    CHECK(vars[0].bias == 0);
    CHECK(vars[0].runs == 200);
    REQUIRE(vars[0].places.size() == 1);
    CHECK(vars[0].places[0].address == 0x0100);
    REQUIRE(vars[0].values.size() == 4);
    CHECK(vars[0].values.at(7).runs == 50);
    CHECK(vars[0].values.at(7).target == 0x808000 + 14 * 0x10);
}

TEST_CASE("the slots of many objects are one variable, and share what they held")
{
    StateLog log;
    // Eight enemies; each only ever does two of the behaviours.
    for (int i = 0; i < 400; i++)
    {
        uint32_t slot = uint32_t(i % 8);
        uint16_t behaviour = uint16_t((slot + uint32_t(i / 200)) % 5);
        log.note(0x2000, jump(0x20 + behaviour * 2u, { { 0x0D00 + slot, behaviour, false, true } }));
    }
    auto vars = find_state_variables(log);
    REQUIRE(vars.size() == 1);
    CHECK(vars[0].bias == 0x20);
    CHECK(vars[0].places.size() == 8);
    CHECK(vars[0].places[3].held.size() == 2);
    CHECK(vars[0].values.size() == 5);
}

TEST_CASE("a copy made just before the jump isn't a state variable")
{
    StateLog log;
    for (int i = 0; i < 90; i++)
    {
        uint16_t mode = uint16_t(i / 30);
        log.note(0x1000, jump(mode * 2u, { { 0x0000, uint16_t(mode * 2), false, false }, // the scratch copy, doubled
                                           { 0x0100, mode, false, true } }));
    }
    auto vars = find_state_variables(log);
    REQUIRE(vars.size() == 1);
    CHECK(vars[0].places[0].address == 0x0100);
}

TEST_CASE("two dispatchers through one trampoline are two variables")
{
    StateLog log;
    for (int i = 0; i < 300; i++)
    {
        uint16_t mode = uint16_t(i / 100), sub = uint16_t(i / 10 % 4);
        // The submode's dispatch still has the mode among its older reads.
        log.note(0x0700, jump(0x8000 + mode * 2u, { { 0x0010, mode, false, true } }, true));
        log.note(0x0700, jump(0x9000 + sub * 3u, { { 0x0011, sub, false, true }, { 0x0010, mode, false, true } }, true));
    }
    auto vars = find_state_variables(log);
    REQUIRE(vars.size() == 2);
    for (auto &v : vars)
    {
        CHECK(v.through_pointer);
        REQUIRE(v.places.size() == 1);
        CHECK(v.places[0].address == (v.bias == 0x8000 ? 0x0010u : 0x0011u));
        CHECK(v.stride == (v.bias == 0x8000 ? 2 : 3));
    }
}

TEST_CASE("an index counted down from the end wraps at 64 K, and a wide read is one place")
{
    StateLog log;
    for (int i = 0; i < 60; i++)
    {
        uint16_t v = uint16_t(4 + i % 3);
        log.note(0x1000, jump((2u * v - 8) & 0xFFFF, { { 0x0200, v, true, true } }));
    }
    auto vars = find_state_variables(log);
    REQUIRE(vars.size() == 1);
    CHECK(vars[0].bias == 0xFFF8);
    CHECK(vars[0].places[0].wide);
}

TEST_CASE("only the newest read of a place counts")
{
    StateLog log;
    for (int i = 0; i < 60; i++)
    {
        uint16_t v = uint16_t(i % 3);
        log.note(0x1000, jump(2u * v, { { 0x0200, v, false, true }, { 0x0200, uint16_t((v + 1) % 3), false, true } }));
    }
    CHECK(find_state_variables(log).size() == 1);
}

TEST_CASE("two state logs merged say what one fed both would, and a busy site stays bounded")
{
    StateLog a, b, both;
    for (int i = 0; i < 80; i++)
    {
        uint16_t v = uint16_t(i % 4);
        auto o = jump(2u * v, { { 0x0200, v, false, i % 5 != 0 } });
        (i % 2 ? a : b).note(0x1000, o);
        both.note(0x1000, o);
    }
    a.merge(b);
    auto x = find_state_variables(a), y = find_state_variables(both);
    REQUIRE(x.size() == 1);
    REQUIRE(y.size() == 1);
    CHECK(x[0].runs == y[0].runs);
    CHECK(x[0].values.size() == y[0].values.size());

    std::mt19937 rng{ 5 };
    for (int i = 0; i < 60000; i++)
        a.note(0x1000, jump(2u * uint32_t(i % 4), { { 0x0200, uint16_t(i % 4), false, true },
                                                   { rng() % 0x20000, uint16_t(rng() % 256), false, true } }));
    CHECK(a.all().at(0x1000).seen.size() <= StateLog::kPrune);
    auto z = find_state_variables(a);
    REQUIRE_FALSE(z.empty());
    CHECK(z[0].places[0].address == 0x0200);
}
