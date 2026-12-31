#include "corrupt/selves.h"

#include "doctest/doctest.h"

using namespace corrupt;

namespace
{
CastMember at(uint32_t x, uint32_t y)
{
    CastMember c;
    c.x = { { x, 1, false, true, {} } }, c.y = { { y, 1, true, true, {} } };
    return c;
}
} // namespace

TEST_SUITE("selves (#130)")
{
    TEST_CASE("the bytes around a position that are read, not the places, not a neighbour's")
    {
        std::vector<CastMember> cast{ at(0x111, 0x114), at(0x151, 0x154) };
        std::vector<uint32_t> reads{ 0x10, 0xD0, 0xD1, 0x10A, 0x111, 0x112, 0x114, 0x130, 0x131, 0x132, 0x14A, 0x1D0, 0x1D1, 0x112 };
        CHECK(fields_of(cast, 0, reads, 0x20000) == std::vector<uint32_t>{ 0xD1, 0x10A, 0x112, 0x130, 0x131 });
        CHECK(fields_of(cast, 1, reads, 0x20000) == std::vector<uint32_t>{ 0x131, 0x132, 0x14A, 0x1D0 });
        CHECK(fields_of(cast, 0, reads, 0x112) == std::vector<uint32_t>{ 0xD1, 0x10A });
        CHECK(fields_of(cast, 9, reads, 0x20000).empty());
        CHECK(fields_of({ CastMember{} }, 0, reads, 0x20000).empty());
    }

    TEST_CASE("what the others hold comes first, then a step, then chance; nothing twice, nothing it is already")
    {
        std::vector<CastMember> cast{ at(0x111, 0x114), at(0x211, 0x214) };
        std::vector<uint8_t> ram(0x400, 7);
        ram[0x206] = 99;
        std::vector<uint32_t> reads{ 0x106, 0x107 };
        SelvesPicker p(5);
        p.start(cast, 0, reads, ram);
        CHECK(p.fields() == 2);
        auto first = p.next();
        REQUIRE(first);
        CHECK(first->from == SelfTry::Theirs);
        CHECK(first->offset == 0x106);
        CHECK(first->value == 99);
        CHECK(first->was == 7);
        CHECK(first->whose == 1);
        std::set<std::pair<uint32_t, uint8_t>> had{ { first->offset, first->value } };
        for (int i = 0; i < 4; i++)
        {
            auto t = p.next();
            REQUIRE(t);
            CHECK(t->from == SelfTry::Step);
            CHECK((t->value == 6 || t->value == 8));
            CHECK(had.insert({ t->offset, t->value }).second);
        }
        p.was_new(*first);
        size_t there = 0, all = 0;
        for (; all < 200; all++)
        {
            auto t = p.next();
            REQUIRE(t);
            CHECK(t->from == SelfTry::Chance);
            CHECK(t->value != 7);
            CHECK(had.insert({ t->offset, t->value }).second);
            there += t->offset == 0x106;
        }
        CHECK(there > all / 2);
        while (p.next()) // it ends
            ;
        SelvesPicker none;
        none.start(cast, 0, {}, ram);
        CHECK_FALSE(none.next());
    }
}
