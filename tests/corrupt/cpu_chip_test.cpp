#include "corrupt/cpu_chip.h"
#include "corrupt/recipe_json.h"
#include "doctest/doctest.h"
#include "fake_memory.h"

#include <set>

using namespace corrupt;

namespace
{
std::set<uint32_t> places(const CpuBytes &s, int kind, int &off)
{
    std::set<uint32_t> out;
    for (uint32_t pc = 0x808000; pc < 0x80A800; pc++)
        if (int n = cpu_slip(s, pc, kind))
            out.insert(pc), off = n;
    return out;
}
} // namespace

TEST_SUITE("the processor's mistakes (#138)")
{
    TEST_CASE("nothing is wrong at 0, and how many or which places alone say nothing")
    {
        CpuBytes s{};
        s[cpu::SumsPlaces] = 255, s[cpu::Arrangement] = 7;
        int off = 0;
        CHECK_FALSE(cpu_slips(s));
        CHECK(places(s, 0, off).empty());
    }

    TEST_CASE("always the same places, about as many as asked, others for each arrangement, and only that kind")
    {
        CpuBytes s{};
        s[cpu::ComparesOff] = uint8_t(-3);
        CHECK(cpu_slips(s));
        int off = 0;
        auto few = places(s, 1, off);
        CHECK(off == -3);
        CHECK(few == places(s, 1, off));
        CHECK(few.size() > 10240 * 0.04);
        CHECK(few.size() < 10240 * 0.06);
        for (int kind : { 0, 2, 3 })
            CHECK(places(s, kind, off).empty());
        s[cpu::ComparesPlaces] = 128;
        auto half = places(s, 1, off);
        CHECK(half.size() > 4900);
        CHECK(half.size() < 5350);
        CHECK(std::includes(half.begin(), half.end(), few.begin(), few.end())); // more of the same
        s[cpu::ComparesPlaces] = 0;
        s[cpu::Arrangement] = 1;
        auto other = places(s, 1, off);
        size_t both = 0;
        for (auto pc : other)
            both += few.count(pc);
        CHECK(both < few.size() / 5);
    }

    TEST_CASE("a memory like the other chips: names, words, and it can crash")
    {
        CHECK(parse_target("cpu") == Target::CPU);
        CHECK(is_chip(Target::CPU));
        CHECK(can_crash(Target::CPU));
        CHECK(nominal_size(Target::CPU) == kCpuBytes);
        REQUIRE(chip_settings(Target::CPU).size() == kCpuBytes);
        uint32_t next = 0;
        for (auto &h : chip_headings(Target::CPU))
        {
            CHECK(h.first == next);
            next = h.last + 1;
        }
        CHECK(next == kCpuBytes);
        for (auto &s : chip_settings(Target::CPU))
            CHECK(find_chip_region(s.name)->target == Target::CPU);
        CHECK(chip_value_text(Target::CPU, cpu::SumsOff, 0) == "right");
        CHECK(chip_value_text(Target::CPU, cpu::SumsOff, 2) == "2 too high");
        CHECK(chip_value_text(Target::CPU, cpu::ComparesOff, 255) == "1 too low");
        CHECK(chip_value_text(Target::CPU, cpu::CountsOff, 1) == "1 more with every step");
        CHECK(chip_value_text(Target::CPU, cpu::CountsOff, -1) == "doesn't count");
        CHECK(chip_value_text(Target::CPU, cpu::CountsOff, -2) == "1 the other way with every step");
        CHECK(chip_value_text(Target::CPU, cpu::SumsPlaces, 26) == "10% of the places");
        CHECK(chip_value_text(Target::CPU, cpu::SumsPlaces, 0) == "a few of the places");
        CHECK(chip_value_text(Target::CPU, cpu::Arrangement, 9) == "arrangement 9");
        FakeMemory mem;
        mem.write(Target::CPU, cpu::SumsOff, 1);
        CHECK(clear_chips(mem) == 1);
    }

    TEST_CASE("a recipe names a setting")
    {
        auto r = parse_recipe(R"({"format": 1, "name": "x", "rules": [{"name": "a", "target": "cpu", "range": "Wrong places",
            "op": {"type": "random", "min": 1, "max": 255}, "when": {"every_frames": 600}, "count": 1}]})", {});
        REQUIRE(r.recipe);
        CHECK(r.recipe->rules[0].range.first == cpu::Arrangement);
        auto again = parse_recipe(write_recipe(*r.recipe), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->rules[0].range.target == Target::CPU);
    }
}
