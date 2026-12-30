#include "doctest/doctest.h"
#include "corrupt/value_search.h"

#include <vector>

using namespace corrupt;

TEST_SUITE("find a value (#89)")
{
    TEST_CASE("a search starts with every place and nothing answered")
    {
        std::vector<uint8_t> ram(1000, 7);
        ValueSearch s;
        CHECK(!s.started());
        CHECK(s.left() == 0);
        s.start(ram, 1);
        CHECK(s.started());
        CHECK(s.left() == 1000);
        CHECK(s.answers() == 0);
        CHECK(s.last_answer().empty());
        CHECK(s.max_value() == 255);
        s.clear();
        CHECK(!s.started());
    }

    TEST_CASE("each answer keeps the places that fit, and compares with the answer before")
    {
        std::vector<uint8_t> ram(100, 0);
        ram[10] = 3; // lives
        ram[20] = 3; // something that follows it for a while
        ram[30] = 9; // a timer going up
        ValueSearch s;
        s.start(ram, 1);
        ram[10] = 2, ram[20] = 2, ram[30] = 10;
        CHECK(s.answer(ValueTest::Down, ram) == 2);
        CHECK(s.holds(10));
        CHECK(s.holds(20));
        CHECK(!s.holds(30));
        CHECK(s.last_answer() == "went down");
        ram[20] = 5;
        CHECK(s.answer(ValueTest::Same, ram) == 1); // 20 changed since the last answer
        CHECK(s.holds(10));
        ram[10] = 3;
        CHECK(s.answer(ValueTest::Up, ram) == 1);
        CHECK(s.answer(ValueTest::Changed, ram) == 0); // it didn't
        CHECK(s.answers() == 4);
    }

    TEST_CASE("Changed and Up are measured from the last answer, not from the start")
    {
        std::vector<uint8_t> ram(4, 5);
        ValueSearch s;
        s.start(ram, 1);
        ram[1] = 6;
        CHECK(s.answer(ValueTest::Changed, ram) == 1);
        ram[1] = 5; // back where it started, but down since the last answer
        CHECK(s.answer(ValueTest::Down, ram) == 1);
    }

    TEST_CASE("Is: the number it shows now; the list has what it was and what it is")
    {
        std::vector<uint8_t> ram(50, 0);
        ram[5] = 3, ram[6] = 3, ram[40] = 3;
        ValueSearch s;
        s.start(ram, 1);
        CHECK(s.answer(ValueTest::Is, ram, 3) == 3);
        CHECK(s.last_answer() == "is 3");
        ram[6] = 4;
        auto hits = s.hits(ram, 10);
        REQUIRE(hits.size() == 3);
        CHECK(hits[0].offset == 5);
        CHECK(hits[1].offset == 6);
        CHECK(hits[1].was == 3);
        CHECK(hits[1].now == 4);
        CHECK(hits[2].offset == 40);
        CHECK(s.hits(ram, 2).size() == 2);
    }

    TEST_CASE("Is as the very first answer starts the search")
    {
        std::vector<uint8_t> ram(50, 0);
        ram[7] = 99;
        ValueSearch s;
        CHECK(s.answer(ValueTest::Up, ram) == 0); // nothing to compare with
        CHECK(!s.started());
        CHECK(s.answer(ValueTest::Is, ram, 99) == 1);
        CHECK(s.started());
        CHECK(s.width() == 1);
        CHECK(s.holds(7));
    }

    TEST_CASE("a number too big for a byte starts a two-byte search")
    {
        std::vector<uint8_t> ram(50, 0);
        ram[9] = 0xE8, ram[10] = 0x03; // 1000
        ValueSearch s;
        CHECK(s.answer(ValueTest::Is, ram, 1000) == 1);
        CHECK(s.width() == 2);
        CHECK(s.holds(9));
    }

    TEST_CASE("two bytes: low byte first, on any address, and a carry counts as going up")
    {
        std::vector<uint8_t> ram(64, 0);
        ram[11] = 0xFF, ram[12] = 0x00; // 255 at an odd address
        ValueSearch s;
        s.start(ram, 2);
        CHECK(s.left() == 63); // the last byte has no second one
        CHECK(s.max_value() == 65535);
        ram[11] = 0x00, ram[12] = 0x01; // 256: the low byte went down, the value went up
        s.answer(ValueTest::Up, ram);
        CHECK(s.holds(11));
        CHECK(s.holds(12));  // 0x0000 -> 0x0001, the pair starting at its high byte
        CHECK(!s.holds(10)); // 0xFF00 -> 0x0000 went down
        ram[11] = 0x2C; // 300
        auto hits = s.hits(ram, 10);
        REQUIRE(!hits.empty());
        CHECK(hits[0].offset == 11);
        CHECK(hits[0].was == 256); // at the last answer
        CHECK(hits[0].now == 300);
    }

    TEST_CASE("Undo takes the last answer back, with the values of before it")
    {
        std::vector<uint8_t> ram(10, 1);
        ValueSearch s;
        s.start(ram, 1);
        CHECK(!s.undo()); // nothing answered yet
        ram[3] = 2;
        CHECK(s.answer(ValueTest::Up, ram) == 1);
        CHECK(s.answer(ValueTest::Down, ram) == 0); // a slip: it stayed
        CHECK(s.undo());
        CHECK(s.left() == 1);
        CHECK(s.answers() == 1);
        CHECK(s.last_answer() == "went up");
        CHECK(s.hits(ram, 1)[0].was == 2);
        CHECK(s.undo());
        CHECK(s.left() == 10);
        CHECK(s.hits(ram, 10)[3].was == 1); // compared with the start again
        CHECK(!s.undo());
        CHECK(s.started());
    }

    TEST_CASE("a memory that got smaller leaves the places past its end out")
    {
        std::vector<uint8_t> ram(10, 1);
        ValueSearch s;
        s.start(ram, 2);
        ram.resize(4);
        CHECK(s.answer(ValueTest::Same, ram) == 3);
        CHECK(s.hits({}, 10).size() == 3); // no memory at all: the values of the last answer
    }

    TEST_CASE("the words of each answer")
    {
        CHECK(std::string(value_test_words(ValueTest::Same)) == "stayed the same");
        CHECK(std::string(value_test_words(ValueTest::Changed)) == "changed");
        CHECK(std::string(value_test_words(ValueTest::Up)) == "went up");
        CHECK(std::string(value_test_words(ValueTest::Down)) == "went down");
    }
}

TEST_SUITE("find one bit (#90)")
{
    TEST_CASE("every bit of every byte is a place")
    {
        std::vector<uint8_t> ram(100, 0);
        ValueSearch s;
        s.start(ram, ValueSearch::kBit);
        CHECK(s.bits());
        CHECK(s.width() == ValueSearch::kBit);
        CHECK(s.bytes_each() == 1);
        CHECK(s.left() == 800);
        CHECK(s.max_value() == 1);
    }

    TEST_CASE("turned on, turned off, stayed, changed: one flag among others in its byte")
    {
        std::vector<uint8_t> ram(64, 0);
        ram[20] = 0x41; // other flags in the same byte
        ValueSearch s;
        s.start(ram, ValueSearch::kBit);
        ram[20] |= 0x08; // the jump: bit 3 turns on
        ram[30] = 0x08;  // and a bit elsewhere with it
        ram[40] = 0xFF;  // noise
        CHECK(s.answer(ValueTest::Up, ram) == 10);
        CHECK(s.last_answer() == "turned on");
        CHECK(s.holds(20, 3));
        CHECK(!s.holds(20, 0)); // it was on before and still is: it didn't turn on
        ram[30] = 0x00;
        ram[40] = 0x0F;
        CHECK(s.answer(ValueTest::Same, ram) == 5); // 20.3 and the low four of 40
        ram[20] &= ~0x08; // landed
        ram[40] = 0x0E;
        CHECK(s.answer(ValueTest::Down, ram) == 2);
        CHECK(s.last_answer() == "turned off");
        ram[20] |= 0x08;
        CHECK(s.answer(ValueTest::Changed, ram) == 1);
        auto hits = s.hits(ram, 10);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].offset == 20);
        CHECK(hits[0].bit == 3);
        CHECK(hits[0].was == 1);
        ram[20] &= ~0x08;
        CHECK(s.hits(ram, 10)[0].now == 0); // live
        CHECK(s.hits(ram, 10)[0].was == 1);
    }

    TEST_CASE("is on and is off, also as the first answer, and undo")
    {
        std::vector<uint8_t> ram(10, 0);
        ram[4] = 0x80;
        ValueSearch s;
        s.start(ram, ValueSearch::kBit);
        s.clear();
        CHECK(s.answer(ValueTest::Is, ram, 1) == 1); // starts a search for a bit again
        CHECK(s.bits());
        CHECK(s.last_answer() == "is on");
        CHECK(s.holds(4, 7));
        CHECK(!s.holds(4)); // a bit search has no whole bytes
        CHECK(s.answer(ValueTest::Is, ram, 0) == 0);
        CHECK(s.last_answer() == "is off");
        CHECK(s.undo());
        CHECK(s.left() == 1);
    }

    TEST_CASE("a byte search's places have no bit")
    {
        std::vector<uint8_t> ram(10, 0);
        ValueSearch s;
        s.start(ram, 1);
        CHECK(!s.bits());
        CHECK(s.hits(ram, 1)[0].bit == -1);
    }

    TEST_CASE("only: the places given that are still in, in their order, as an answer that can be undone (#103)")
    {
        std::vector<uint8_t> ram(100, 0);
        ram[70] = 9;
        ValueSearch s;
        CHECK(s.only({ 70, 5, 400 }, "moves", ram, 1) == 2); // starts by itself
        CHECK(s.answers() == 1);
        CHECK(s.last_answer() == "moves");
        CHECK(s.hits(ram, 9)[0].offset == 70); // the likeliest first
        CHECK(s.hits(ram, 9)[0].was == 9);
        CHECK(s.holds(5));
        CHECK_FALSE(s.holds(6));
        ram[70] = 10, ram[5] = 1;
        CHECK(s.answer(ValueTest::Up, ram) == 2); // the order stays
        CHECK(s.hits(ram, 9)[0].offset == 70);
        CHECK(s.only({ 6, 5 }, "moves", ram, 1) == 1); // 6 was thrown out before
        CHECK(s.undo());
        CHECK(s.left() == 2);
        s.start(ram, 2);
        CHECK(s.only({ 99, 98 }, "moves", ram, 1) == 1); // two bytes don't fit at the end
        s.start(ram, ValueSearch::kBit);
        CHECK(s.only({ 5 }, "moves", ram, 1) == 800);
    }
}
