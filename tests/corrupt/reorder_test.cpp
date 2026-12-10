#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"

#include <string>

using namespace corrupt;

// Reordering (UX-16): rules fire top to bottom, so where they overlap the order matters.
// Moving a rule, or an area with its rules, is a live edit: no restart.

namespace
{

Rule named(const std::string &name, uint32_t at, const std::string &area = {})
{
    Rule r;
    r.name = name;
    r.range = { Target::WRAM, at, at };
    r.area = area;
    r.op = { .type = OpType::Add, .min = 1, .max = 1 };
    r.when = { .type = TriggerType::EveryFrames, .every = 1 };
    return r;
}

std::string names(const Engine &e)
{
    std::string out;
    for (auto &r : e.recipe().rules)
        out += (out.empty() ? "" : " ") + r.name;
    return out;
}

std::string area_names(const Engine &e)
{
    std::string out;
    for (auto &a : e.recipe().areas)
        out += (out.empty() ? "" : " ") + a.name;
    return out;
}

// Areas A at 0x10, B at 0x20, C at 0x30; rules a1 b1 a2 c1 x (x is on no area).
Recipe with_areas()
{
    Recipe r;
    r.name = "areas";
    for (auto [name, at] : { std::pair{ "A", 0x10u }, { "B", 0x20u }, { "C", 0x30u } })
        r.areas.push_back({ name, Region(Target::WRAM, at, at) });
    r.rules = { named("a1", 0x10, "A"), named("b1", 0x20, "B"), named("a2", 0x10, "A"), named("c1", 0x30, "C"),
                named("x", 0x40) };
    return r;
}

} // namespace

TEST_SUITE("reordering (UX-16)")
{
    TEST_CASE("a rule moves to the index it's given; the others keep their order")
    {
        Engine e;
        e.set_recipe(with_areas());
        e.move_rule(0, 3);
        CHECK(names(e) == "b1 a2 c1 a1 x");
        e.move_rule(4, 0);
        CHECK(names(e) == "x b1 a2 c1 a1");
        e.move_rule(2, 2); // nowhere
        e.move_rule(9, 0); // no such rule
        e.move_rule(0, 9); // past the end: the last place
        CHECK(names(e) == "b1 a2 c1 a1 x");
    }

    TEST_CASE("a moved rule keeps its runtime, its id and its log entries, and the run goes on")
    {
        FakeMemory mem;
        Engine e;
        Recipe r = with_areas();
        r.rules[1].pick = Pick::Sticky;
        e.set_recipe(r);
        e.set_active(true);
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        uint64_t b1 = e.rule_id(1), x = e.rule_id(4);
        size_t logged_b1 = 0;
        for (auto &ev : e.event_log())
            logged_b1 += ev.rule_index == 1;
        REQUIRE(logged_b1 > 0);

        e.move_rule(1, 4);
        CHECK(e.active());
        CHECK(e.status().frame == 5);
        CHECK(e.rule_id(4) == b1);
        CHECK(e.rule_id(3) == x);
        size_t logged_now = 0;
        for (auto &ev : e.event_log())
            if (ev.rule_index == 4)
            {
                logged_now++;
                CHECK(ev.write.offset == 0x20u); // b1's byte
            }
        CHECK(logged_now == logged_b1);

        // A rollback across the move still hands each rule its own runtime.
        auto snap = e.snapshot();
        e.move_rule(4, 0);
        e.restore(snap);
        CHECK(e.rule_id(0) == b1);
    }

    TEST_CASE("the order is the firing order: where two rules write the same byte, the later one wins")
    {
        FakeMemory mem;
        Rule set1 = named("one", 0x50), set2 = named("two", 0x50);
        set1.op = { .type = OpType::Random, .min = 1, .max = 1 };
        set2.op = { .type = OpType::Random, .min = 2, .max = 2 };
        Recipe r;
        r.rules = { set1, set2 };
        Engine e;
        e.set_recipe(r);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x50] == 2);
        e.move_rule(1, 0);
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x50] == 1);
    }

    TEST_CASE("an area moves among the recipe's areas, its rules as a block before the next area's first rule")
    {
        Engine e;
        e.set_recipe(with_areas());
        e.move_area("C", 0); // C above A: c1 goes before a1
        CHECK(area_names(e) == "C A B");
        CHECK(names(e) == "c1 a1 b1 a2 x");

        e.set_recipe(with_areas());
        e.move_area("A", 1); // A below B: a1 and a2 go before C's c1, after b1
        CHECK(area_names(e) == "B A C");
        CHECK(names(e) == "b1 a1 a2 c1 x");

        e.set_recipe(with_areas());
        e.move_area("A", 2); // last: after the last rule of the area above it (C)
        CHECK(area_names(e) == "B C A");
        CHECK(names(e) == "b1 c1 a1 a2 x");
    }

    TEST_CASE("an area without rules, or next to areas without rules, still moves in the list")
    {
        Recipe r = with_areas();
        r.areas.push_back({ "D", Region(Target::WRAM, 0x60, 0x60) }); // no rules
        Engine e;
        e.set_recipe(r);
        e.move_area("D", 0);
        CHECK(area_names(e) == "D A B C");
        CHECK(names(e) == "a1 b1 a2 c1 x"); // nothing to move

        e.move_area("C", 1); // below D, above A: before a1
        CHECK(area_names(e) == "D C A B");
        CHECK(names(e) == "c1 a1 b1 a2 x");

        e.move_area("nowhere", 0);
        e.move_area("A", 99); // past the end: the last place
        CHECK(area_names(e) == "D C B A");
        CHECK(names(e) == "c1 b1 a1 a2 x");
    }
}
