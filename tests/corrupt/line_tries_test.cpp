#include "doctest/doctest.h"

#include "corrupt/line_tries.h"

using namespace corrupt;

namespace
{
ChangeOption number(uint32_t value, int width = 1, uint8_t opcode = 0xA9, uint8_t other = 0)
{
    ChangeOption o;
    o.opcode = opcode, o.length = uint8_t(1 + width), o.width = width, o.value = value, o.other = other;
    return o;
}
using Bytes = std::vector<uint8_t>;
} // namespace

TEST_SUITE("line tries")
{
    TEST_CASE("a number is tried smaller and larger, and its sum the other way")
    {
        auto t = line_tries(std::vector{ number(0x10, 1, 0x69, 0xE9) });
        REQUIRE(t.size() == 3);
        CHECK(t[0].bytes == Bytes{ 0x69, 0x04 });
        CHECK(t[1].bytes == Bytes{ 0x69, 0x32 });
        CHECK(t[2].bytes == Bytes{ 0xE9, 0x10 });
        CHECK(t[2].kind == ChangeKind::Math);
    }
    TEST_CASE("never the number that is there, nor one too large, nor one twice")
    {
        auto zero = line_tries(std::vector{ number(0) });
        REQUIRE(zero.size() == 2);
        CHECK(zero[0].bytes == Bytes{ 0xA9, 1 });
        CHECK(zero[1].bytes == Bytes{ 0xA9, 2 });
        auto top = line_tries(std::vector{ number(0xFF) });
        REQUIRE(top.size() == 1);
        CHECK(top[0].bytes == Bytes{ 0xA9, 0x3F });
        auto wide = line_tries(std::vector{ number(0x1234, 2) });
        REQUIRE(wide.size() == 2);
        CHECK(wide[0].bytes == Bytes{ 0xA9, 0x8D, 0x04 });
        CHECK(wide[1].bytes == Bytes{ 0xA9, 0x9E, 0x36 });
    }
    TEST_CASE("decisions, sums and calls get one each, the whole function none")
    {
        ChangeOption branch, math, call, all;
        branch.kind = ChangeKind::Branch, branch.opcode = 0xD0, branch.value = 5, branch.length = 2;
        math.kind = ChangeKind::Math, math.opcode = 0xE8, math.other = 0xCA, math.length = 1;
        call.kind = ChangeKind::Skip, call.opcode = 0x20, call.length = 3;
        all.kind = ChangeKind::Repeat;
        auto t = line_tries(std::vector{ all, branch, math, call });
        REQUIRE(t.size() == 3);
        CHECK(t[0].option == 1);
        CHECK(t[0].bytes == Bytes{ 0xF0, 5 });
        CHECK(t[1].bytes == Bytes{ 0xCA });
        CHECK(t[2].bytes == Bytes{ 0xEA, 0xEA, 0xEA });
        CHECK(t[2].kind == ChangeKind::Skip);
    }
    TEST_CASE("a write to memory: left out, and each other thing it could write (#111)")
    {
        ChangeOption store, count;
        store.kind = ChangeKind::Store, store.opcode = 0x8D, store.length = 3, store.operand = { 0x00, 0x21 };
        count.kind = ChangeKind::Math, count.opcode = 0xE6, count.other = 0xC6, count.length = 2, count.operand = { 0x20 };
        auto t = line_tries(std::vector{ store, count });
        REQUIRE(t.size() == 6);
        CHECK(t[0].bytes == Bytes{ 0x9C, 0x00, 0x21 });
        CHECK(t[1].bytes == Bytes{ 0x8E, 0x00, 0x21 });
        CHECK(t[2].bytes == Bytes{ 0x8C, 0x00, 0x21 });
        CHECK(t[3].bytes == Bytes{ 0xEA, 0xEA, 0xEA });
        CHECK(t[4].bytes == Bytes{ 0xC6 });
        CHECK(t[4].kind == ChangeKind::Math);
        CHECK(t[5].bytes == Bytes{ 0xEA, 0xEA });
        CHECK(t[5].kind == ChangeKind::Store);
    }
    TEST_CASE("the one that shows and goes on tells the most")
    {
        FunctionEffect little{ .kind = FunctionEffect::Shows, .apart = 0.01 }, much{ .kind = FunctionEffect::Shows, .apart = 0.3 };
        FunctionEffect sound{ .kind = FunctionEffect::Sound }, crash{ .kind = FunctionEffect::Crashes, .apart = 0.9 }, none;
        CHECK(tells_more(much, little));
        CHECK(tells_more(little, sound));
        CHECK(tells_more(sound, crash));
        CHECK(tells_more(crash, none));
        CHECK_FALSE(tells_more(none, none));
    }
}
