#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/area_ops.h"
#include "corrupt/code_aim.h"
#include "corrupt/code_map.h"
#include "corrupt/recipe_areas.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule.h"
#include "corrupt/rule_text.h"

#include <set>
#include <string>

using namespace corrupt;

// Areas that aren't rectangles, step 1 (UX-17): a shape of any bytes in one memory, held as
// sorted runs, that rules, a recipe's areas and a game's named areas can be.

namespace
{

using Run = Shape::Run;

// An L in rows of 8: two bytes of row 0, then four of row 1.
//   . . X X . . . .     0x100..0x107
//   . . X X X X . .     0x108..0x10F
Shape ell()
{
    return Shape::of_runs({ { 0x102, 0x103 }, { 0x10A, 0x10D } }, 8);
}

Rule rule_on(const Shape &shape, Op op)
{
    Rule r;
    r.name = "on the shape";
    set_shape(r, Target::WRAM, shape);
    r.op = op;
    r.when = { .type = TriggerType::EveryFrames, .every = 1 };
    return r;
}

std::string first_error(const ParseResult &r)
{
    return r.errors.empty() ? std::string() : r.errors[0];
}

} // namespace

TEST_SUITE("shapes (UX-17)")
{
    TEST_CASE("a shape is its bytes as sorted runs: given in any order, overlapping or touching, they are joined")
    {
        auto s = Shape::of_runs({ { 0x20, 0x2F }, { 0x10, 0x13 }, { 0x12, 0x15 }, { 0x16, 0x16 }, { 0x30, 0x31 } }, 16);
        CHECK(s.runs() == std::vector<Run>{ { 0x10, 0x16 }, { 0x20, 0x31 } });
        CHECK(s.row() == 16u);
        CHECK(s.first() == 0x10u);
        CHECK(s.last() == 0x31u);
        CHECK(s.bytes() == 7u + 18u);
        CHECK_FALSE(s.empty());
        CHECK(Shape().empty());
        CHECK(Shape().bytes() == 0u);

        auto from_bytes = Shape::of_offsets({ 0x31, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x13 }, 16);
        CHECK(from_bytes.runs() == std::vector<Run>{ { 0x10, 0x16 }, { 0x31, 0x31 } });
    }

    TEST_CASE("it knows its bytes: which are in it, and the k-th in address order")
    {
        auto s = ell();
        std::vector<uint32_t> in;
        for (uint32_t o = 0xF0; o < 0x120; o++)
            if (s.contains(o))
                in.push_back(o);
        CHECK(in == std::vector<uint32_t>{ 0x102, 0x103, 0x10A, 0x10B, 0x10C, 0x10D });
        for (uint32_t k = 0; k < s.bytes(); k++)
            CHECK(s.nth(k) == in[k]);
    }

    TEST_CASE("a rectangle is one run a row, the same bytes as its cells")
    {
        Rect rect{ 64, 16, 4 };
        auto s = Shape::of_rect(0x1000, rect);
        CHECK(s.runs().size() == 4);
        CHECK(s.row() == 64u);
        Region boxed = rect_region(Target::WRAM, 0x1000, rect);
        CHECK(s.bytes() == boxed.bytes());
        for (uint32_t o = 0x1000; o <= boxed.last + 1; o++)
            CHECK(s.contains(o) == boxed.contains(o));
        // Rows that touch (as wide as the row) join into one run.
        CHECK(Shape::of_rect(0x200, Rect{ 8, 8, 3 }).runs() == std::vector<Run>{ { 0x200, 0x217 } });
    }

    TEST_CASE("its bounding rectangle is in the row width it was drawn at, or one row without one")
    {
        Area a = ell().bounds(Target::WRAM);
        CHECK(a.start == 0x102u);
        CHECK(a.row == 8u);
        CHECK(a.width == 4u);
        CHECK(a.height == 2u);

        Area flat = Shape::of_runs({ { 0x10, 0x11 }, { 0x20, 0x2F } }).bounds(Target::WRAM);
        CHECK(flat.start == 0x10u);
        CHECK(flat.width == 0x20u);
        CHECK(flat.height == 1u);

        // A run that crosses rows covers every column.
        Area wide = Shape::of_runs({ { 0x106, 0x109 } }, 8).bounds(Target::WRAM);
        CHECK(wide.start == 0x100u);
        CHECK(wide.width == 8u);
        CHECK(wide.height == 2u);
    }

    TEST_CASE("a region can be a shape: its ends are the shape's, and it holds only the shape's bytes")
    {
        Region r = shape_region(Target::WRAM, ell());
        CHECK(r.first == 0x102u);
        CHECK(r.last == 0x10Du);
        CHECK(r.bytes() == 6u);
        CHECK(r.contains(0x103));
        CHECK_FALSE(r.contains(0x104)); // inside its ends, outside the shape
        CHECK(r.same_place(shape_region(Target::WRAM, ell())));
        CHECK_FALSE(r.same_place(Region(Target::WRAM, 0x102, 0x10D)));
        CHECK_FALSE(r.same_place(shape_region(Target::WRAM, Shape::of_runs({ { 0x102, 0x103 }, { 0x10A, 0x10D } }, 16))));

        FakeMemory mem;
        CHECK_FALSE(validate_region(r, mem));
        Region lying = r;
        lying.last += 1;
        CHECK(validate_region(lying, mem));
        CHECK(validate_region(shape_region(Target::WRAM, Shape()), mem));
        uint32_t oam = uint32_t(mem.size(Target::OAM));
        CHECK(validate_region(shape_region(Target::OAM, Shape::of_runs({ { 0, 1 }, { oam - 1, oam } })), mem));
        Region both = r;
        both.rect = Rect{ 8, 4, 2 };
        CHECK(validate_region(both, mem));
    }

    TEST_CASE("a rule's place can be a shape: set_place and place_of carry it, set_rect drops it")
    {
        Rule r;
        set_shape(r, Target::WRAM, ell());
        CHECK(r.range.first == 0x102u);
        CHECK(r.range.last == 0x10Du);
        REQUIRE(r.shape);
        CHECK_FALSE(r.rect);
        CHECK(place_of(r).same_place(shape_region(Target::WRAM, ell())));

        Rule other;
        set_place(other, place_of(r));
        CHECK(other.shape == r.shape);

        set_rect(r, Target::WRAM, 0x200, Rect{ 8, 2, 2 });
        CHECK_FALSE(r.shape);
        set_place(other, Region(Target::WRAM, 0, 9));
        CHECK_FALSE(other.shape);
        CHECK(describe_range(rule_on(ell(), {})).find("6 bytes") != std::string::npos);
    }

    TEST_CASE("per-byte ops pick only the shape's bytes, fresh or sticky")
    {
        for (auto pick : { Pick::Fresh, Pick::Sticky })
        {
            FakeMemory mem;
            Rule r = rule_on(ell(), { .type = OpType::Random, .min = 1, .max = 255 });
            r.count = 6; // all of it
            r.pick = pick;
            RuleRuntime rt;
            std::set<uint32_t> hit;
            for (uint64_t f = 1; f <= 3; f++)
                for (auto &e : tick_rule(r, rt, mem, 7, 0, f, 0))
                    hit.insert(e.offset);
            CHECK(hit == std::set<uint32_t>{ 0x102, 0x103, 0x10A, 0x10B, 0x10C, 0x10D });
        }
    }

    TEST_CASE("area ops work on its bounding rectangle and only write inside the shape")
    {
        FakeMemory mem;
        auto &w = mem.of(Target::WRAM);
        for (uint32_t o = 0x100; o < 0x110; o++)
            w[o] = uint8_t(o - 0xF0); // 0x10..0x1F, so every byte differs
        Rule fill = rule_on(ell(), { .type = OpType::Fill, .value = uint8_t(0) });
        RuleRuntime rt;
        auto events = tick_rule(fill, rt, mem, 1, 0, 1, 0);
        CHECK(events.size() == 6);
        for (uint32_t o = 0x100; o < 0x110; o++)
            CHECK((w[o] == 0) == ell().contains(o));

        // A shift brings bytes in from the rectangle around it, but writes none outside it.
        for (uint32_t o = 0x100; o < 0x110; o++)
            w[o] = uint8_t(o - 0xF0);
        Rule shift = rule_on(ell(), { .type = OpType::Shift, .dx = 1 });
        RuleRuntime rt2;
        tick_rule(shift, rt2, mem, 1, 0, 1, 0);
        CHECK(w[0x104] == 0x14); // outside: untouched
        CHECK(w[0x103] == 0x12); // from its left neighbour
        CHECK(w[0x102] == 0x15); // wrapped round from the rectangle's right edge (0x105)
        CHECK(w[0x10A] == 0x1D); // 0x10D wraps to the left
    }

    TEST_CASE("validation: a rule's shape fits the memory and matches its range; area ops need its rectangle to fit")
    {
        FakeMemory mem;
        Rule r = rule_on(ell(), { .type = OpType::Random, .min = 0, .max = 255 });
        CHECK_FALSE(validate_rule(r, mem));
        Rule moved = r;
        moved.range.last = 0x200;
        CHECK(validate_rule(moved, mem));
        Rule empty = r;
        empty.shape = Shape();
        CHECK(validate_rule(empty, mem));
        Rule both = r;
        both.rect = Rect{ 8, 4, 2 };
        CHECK(validate_rule(both, mem));

        // In the last, short row of a memory the bounding rectangle can run past the end.
        uint32_t size = uint32_t(mem.size(Target::OAM)); // 544: rows of 64 end with a row of 32
        auto past = Shape::of_runs({ { 7 * 64 + 60, 7 * 64 + 63 }, { size - 1, size - 1 } }, 64);
        Rule bytes = rule_on(past, { .type = OpType::Random, .min = 0, .max = 255 });
        bytes.range.target = Target::OAM;
        CHECK_FALSE(validate_rule(bytes, mem));
        Rule area = rule_on(past, { .type = OpType::Fill, .value = uint8_t(0) });
        area.range.target = Target::OAM;
        CHECK(validate_rule(area, mem));
    }

    TEST_CASE("aimed ROM rules keep only the aimed bytes inside the shape")
    {
        FakeMemory mem;
        std::vector<uint8_t> flags(mem.size(Target::ROM), codeflag::Opcode);
        Rule r;
        set_shape(r, Target::ROM, Shape::of_runs({ { 0x100, 0x103 }, { 0x200, 0x201 } }));
        r.op = { .type = OpType::Random, .min = 1, .max = 255 };
        r.aim.role = Role::Opcode;
        CHECK(aim_rule(r, mem.of(Target::ROM), flags) == std::vector<uint32_t>{ 0x100, 0x101, 0x102, 0x103, 0x200, 0x201 });
    }

    TEST_CASE("in a recipe: a rule, an area and a named area of the game can be shapes, and read back the same")
    {
        auto r = parse_recipe(R"({"format":1,"name":"shapes",
            "areas":[{"name":"blob","target":"vram","shape":{"row":32,"runs":[["0x2010","0x2013"],["0x2030","0x2035"]]}}],
            "rules":[
              {"name":"loose","target":"wram","shape":{"runs":[["0x300","0x30F"],["0x100","0x10F"],["0x110","0x11F"]]},
               "op":{"type":"random"},"when":{"every_frames":30}},
              {"name":"on blob","target":"vram","area":"blob","op":{"type":"fill","value":"0x00"},"when":{"hotkey":1}}]})",
                              {});
        REQUIRE_MESSAGE(r.recipe, first_error(r));
        auto &recipe = *r.recipe;
        REQUIRE(recipe.areas[0].where.shape);
        CHECK(recipe.areas[0].where.shape->row() == 32u);
        CHECK(recipe.areas[0].where.first == 0x2010u);
        CHECK(recipe.areas[0].where.last == 0x2035u);
        REQUIRE(recipe.rules[0].shape);
        CHECK(recipe.rules[0].shape->runs() == std::vector<Run>{ { 0x100, 0x11F }, { 0x300, 0x30F } }); // joined, sorted
        CHECK(recipe.rules[0].range.first == 0x100u);
        CHECK(recipe.rules[0].range.last == 0x30Fu);
        REQUIRE(recipe.rules[1].shape); // the area's
        CHECK(*recipe.rules[1].shape == *recipe.areas[0].where.shape);

        auto text = write_recipe(recipe);
        CHECK(text.find("\"shape\"") != std::string::npos);
        CHECK(text.find("[ \"0x0100\", \"0x011F\" ]") != std::string::npos); // a run per line, like a range
        auto again = parse_recipe(text, {});
        REQUIRE_MESSAGE(again.recipe, first_error(again));
        CHECK(write_recipe(*again.recipe) == text);

        auto parsed = parse_regions(R"({"format":1,"regions":{
            "hud":{"target":"wram","shape":{"row":16,"runs":[["0x10","0x13"],["0x20","0x27"]]}}}})");
        REQUIRE_MESSAGE(parsed.errors.empty(), parsed.errors[0]);
        REQUIRE(parsed.regions.at("hud").shape);
        auto back = parse_regions(write_regions(parsed.regions));
        CHECK(back.errors.empty());
        CHECK(back.regions.at("hud").same_place(parsed.regions.at("hud")));
        auto on_it = parse_recipe(R"({"format":1,"rules":[{"target":"wram","range":"hud","op":{"type":"random"},"when":{"hotkey":1}}]})",
                                  parsed.regions);
        REQUIRE_MESSAGE(on_it.recipe, first_error(on_it));
        CHECK(on_it.recipe->rules[0].shape);
    }

    TEST_CASE("in a file, a shape needs runs, goes alone, and fits")
    {
        auto bad = [](const std::string &place) {
            auto r = parse_recipe(R"({"format":1,"rules":[{"target":"wram",)" + place +
                                      R"(,"op":{"type":"random"},"when":{"hotkey":1}}]})",
                                  {});
            return !r.recipe;
        };
        CHECK_FALSE(bad(R"("shape":{"runs":[["0","1"]]})"));
        CHECK(bad(R"("shape":{"runs":[]})"));
        CHECK(bad(R"("shape":{"row":8})"));
        CHECK(bad(R"("shape":{"runs":[["9","1"]]})"));
        CHECK(bad(R"("shape":{"runs":[["0","1","2"]]})"));
        CHECK(bad(R"("shape":{"runs":[["0","1"]],"rows":8})"));
        CHECK(bad(R"("shape":{"runs":[["0","1"]]},"range":["0","1"])"));
        CHECK(bad(R"("shape":{"runs":[["0x1FFFF","0x20000"]]})")); // past the end of wram
        auto needs_target = parse_recipe(R"({"format":1,"rules":[{"shape":{"runs":[["0","1"]]},"op":{"type":"random"},"when":{"hotkey":1}}]})", {});
        CHECK_FALSE(needs_target.recipe);
        auto area = parse_recipe(R"({"format":1,"areas":[{"name":"a","target":"wram","shape":{"runs":[["0","1"]]},"range":["0","1"]}]})", {});
        CHECK_FALSE(area.recipe);
    }

    TEST_CASE("an area's paint is the painted bytes inside the shape")
    {
        Recipe recipe;
        recipe.areas.push_back({ "ell", shape_region(Target::WRAM, ell()) });
        recipe.patches.push_back({ Target::WRAM, 0x100, std::vector<uint8_t>(16, 1) }); // 0x100..0x10F
        CHECK(painted_in(recipe.patches, recipe.areas[0].where) == 6);
        CHECK(painted_offsets_in(recipe.patches, recipe.areas[0].where) ==
              std::vector<uint32_t>{ 0x102, 0x103, 0x10A, 0x10B, 0x10C, 0x10D });
    }
}
