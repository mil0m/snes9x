#include "doctest/doctest.h"
#include "corrupt/cause.h"

#include <algorithm>
#include <set>

using namespace corrupt;

TEST_SUITE("what did that (#98)")
{
    TEST_CASE("one cause among a thousand is found in a few questions")
    {
        for (size_t want : { size_t(0), size_t(617), size_t(999) })
        {
            auto r = reduce(1000, [&](auto &s) { return std::find(s.begin(), s.end(), want) != s.end(); }, 1000);
            CHECK(r.left == std::vector<size_t>{ want });
            CHECK(r.finished);
            CHECK(r.asked <= 20);
        }
    }

    TEST_CASE("causes that need each other are kept together, and nothing else is")
    {
        std::set<size_t> need{ 3, 250, 251, 700 };
        auto holds = [&](const std::vector<size_t> &s) {
            return std::all_of(need.begin(), need.end(), [&](size_t n) { return std::find(s.begin(), s.end(), n) != s.end(); });
        };
        auto r = reduce(800, holds, 1000);
        CHECK(std::set<size_t>(r.left.begin(), r.left.end()) == need);
        CHECK(r.finished);
    }

    TEST_CASE("a budget or a stop gives what's left so far")
    {
        auto holds = [](const std::vector<size_t> &s) { return std::find(s.begin(), s.end(), 5) != s.end(); };
        auto r = reduce(1024, holds, 4);
        CHECK(r.asked == 4);
        CHECK_FALSE(r.finished);
        CHECK(r.left.size() < 1024);
        CHECK(holds(r.left));
        CHECK(reduce(10, holds, 100, [] { return true; }).left.size() == 10);
        CHECK(reduce(0, holds, 100).left.empty());
        CHECK(reduce(1, holds, 100).left.size() == 1);
    }

    TEST_CASE("a moment's changes: neighbours written together are one")
    {
        Moment m;
        m.rom = { { 0x10, 1 }, { 0x11, 2 }, { 0x40, 3 } };
        m.frames.resize(5);
        m.frames[1].before = { { Target::ROM, 0x11, 9 }, { Target::ROM, 0x12, 9 } };
        m.frames[2].during = { { Target::WRAM, 7, 1 }, { Target::WRAM, 8, 1 } };
        m.frames[3].during = { { Target::WRAM, 7, 2 }, { Target::WRAM, 9, 2 } };
        m.after = { { Target::WRAM, 7, 3 } };
        auto us = cause_units(m);
        auto has = [&](CauseUnit u) { return std::find(us.begin(), us.end(), u) != us.end(); };
        CHECK(us.size() == 5);
        CHECK(has({ Target::ROM, 0x10, 2, true, 0, 1 }));
        CHECK(has({ Target::ROM, 0x40, 1, true, 0, 0 }));
        CHECK(has({ Target::ROM, 0x12, 1, false, 1, 1 }));
        CHECK(has({ Target::WRAM, 7, 2, false, 2, 3 }));
        CHECK(has({ Target::WRAM, 9, 1, false, 3, 1 }));

        auto only = only_units(m, { { Target::WRAM, 7, 2, false, 2, 3 }, { Target::ROM, 0x40, 1, true, 0, 0 } });
        CHECK(only.rom.size() == 1);
        CHECK(only.frames.size() == 5);
        CHECK(only.frames[1].before.empty());
        CHECK(only.frames[2].during.size() == 2);
        CHECK(only.frames[3].during == std::vector<MomentWrite>{ { Target::WRAM, 7, 2 } });
        CHECK(only.after.size() == 1);
        CHECK(only_units(m, us).frames[3].during == m.frames[3].during);
        CHECK(only_units(m, {}).rom.empty());
    }
}

TEST_SUITE("what did that (#98): the answer")
{
    TEST_CASE("a change in code reads as instructions, in data and memory as bytes")
    {
        std::vector<uint8_t> clean(0x2000, 0);
        clean[0x100] = 0xA9, clean[0x101] = 0x04, clean[0x102] = 0x60; // LDA #$04; RTS
        std::vector<uint8_t> flags(0x2000, 0);
        flags[0x100] = codeflag::Opcode | codeflag::Op8;
        flags[0x101] = codeflag::Operand;
        flags[0x102] = codeflag::Opcode | codeflag::Op8;
        RomAddresses where;
        where.chunks = { 0x808000, 0x809000 };
        Moment m;
        m.name = "fast";
        m.rom = { { 0x101, 0xC4 } };
        m.frames.resize(120);
        m.frames[60].during = { { Target::ROM, 0x800, 9 }, { Target::WRAM, 0x41, 7 } };
        m.frames[61].during = { { Target::WRAM, 0x41, 8 } };
        auto units = cause_units(m);
        REQUIRE(units.size() == 3);
        FunctionBodies bodies;
        bodies[0x0F0].code = { { 0x100, 2, false } };
        auto lines = cause_lines(units, m, clean, flags, where, bodies);
        std::string all;
        for (auto &l : lines)
            all += l.where + " | " + l.change + " | " + l.when + "\n";
        CHECK(all.find("$80:8100, in the function at $80:80F0 | LDA #$04 became LDA #$C4 | from the start") != std::string::npos);
        CHECK(all.find("$80:8800 | data: $00 became $09 | 1.0 s in") != std::string::npos);
        CHECK(all.find("last set to $08, written 2 times | 1.0 s in") != std::string::npos);

        CHECK_FALSE(cause_recipe(units, m)); // one is in work RAM
        std::erase_if(units, [](auto &u) { return u.target != Target::ROM; });
        auto r = cause_recipe(units, m);
        REQUIRE(r);
        CHECK(patch_byte(r->patches, Target::ROM, 0x101) == uint8_t(0xC4));
        CHECK(patch_byte(r->patches, Target::ROM, 0x800) == uint8_t(9));
        CHECK_FALSE(r->reset_at_start);
        CHECK(r->name == "fast: what did it");

        CauseAnswer a;
        a.report = { .played = true, .effect = 0.5, .off = 0.05, .units = 30, .used = 9, .runs = 7, .finished = true };
        a.lines = lines;
        a.moment_file = "m.s9xmoment";
        std::string error;
        auto back = decode_cause(encode_cause(a), error);
        REQUIRE(back);
        CHECK(back->lines.size() == 3);
        CHECK(back->lines[1].change == a.lines[1].change);
        CHECK(back->text() == "3 changes did it together, of 30. With only that, the moment ends 90% like it did.");
        CHECK(back->moment_file == "m.s9xmoment");
        a.lines.assign(300, lines[0]);
        a.report.units = 4643;
        CHECK(a.text() == "No single change did it: many small ones add up. The look is still there with 300 of the 4643.");
        for (auto bad : { "", "[]", "{}", R"({"version":1,"cause":3})", R"({"version":"x","cause":[]})" })
            CHECK_FALSE(decode_cause(bad, error));
        CHECK(decode_cause(R"({"version":1,"cause":[1,{"where":2}],"runs":-1e300,"played":true})", error));
    }
}
