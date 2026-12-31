#include "doctest/doctest.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_areas.h"
#include "fake_memory.h"

using namespace corrupt;

namespace
{

Rule rule_at(const std::string &name, const Region &where, OpType op = OpType::Random)
{
    Rule r;
    r.name = name;
    set_place(r, where);
    r.op = { .type = op, .min = 0, .max = 255 };
    r.when = { .type = TriggerType::EveryFrames, .every = 30 };
    return r;
}

// A 16x4 rectangle at 0x1000, drawn in rows of 64.
Region box()
{
    return rect_region(Target::WRAM, 0x1000, Rect{ 64, 16, 4 });
}

} // namespace

TEST_SUITE("areas (UX-14)")
{
    TEST_CASE("a region is a run of bytes or a rectangle, and knows what's inside it")
    {
        Region run(Target::WRAM, 0x100, 0x1FF);
        CHECK(run.bytes() == 0x100u);
        CHECK(run.contains(0x100));
        CHECK(run.contains(0x1FF));
        CHECK_FALSE(run.contains(0x200));

        Region r = box();
        CHECK(r.first == 0x1000u);
        CHECK(r.last == 0x1000u + 3 * 64 + 15);
        CHECK(r.bytes() == 64u);
        CHECK(r.contains(0x1000));
        CHECK(r.contains(0x100F));
        CHECK_FALSE(r.contains(0x1010)); // the same row, right of it
        CHECK(r.contains(0x1040));       // the second row's first byte
        CHECK_FALSE(r.contains(r.last + 1));
        CHECK(r.same_place(box()));
        CHECK_FALSE(r.same_place(Region(Target::WRAM, r.first, r.last))); // the same ends, not a rectangle
        CHECK_FALSE(r.same_place(rect_region(Target::WRAM, 0x1000, Rect{ 64, 16, 5 })));

        FakeMemory mem;
        CHECK_FALSE(validate_region(r, mem));
        CHECK(validate_region(rect_region(Target::OAM, 0x200, Rect{ 32, 16, 4 }), mem)); // past the end
        CHECK(validate_region(rect_region(Target::WRAM, 0, Rect{ 8, 16, 2 }), mem));      // wider than its rows
        Region lying = r;
        lying.last += 1;
        CHECK(validate_region(lying, mem));
    }

    TEST_CASE("check_area: the name, the fit, and the rules already on it")
    {
        FakeMemory mem;
        Recipe recipe;
        recipe.areas.push_back({ "tiles", box() });
        Rule stamp = rule_at("stamp", box(), OpType::Stamp);
        stamp.op.source = 0x2000;
        stamp.area = "tiles";
        recipe.rules.push_back(stamp);

        CHECK_FALSE(check_area(recipe, { "new one", Region(Target::CGRAM, 0, 0x1FF) }, mem));
        auto bad_name = check_area(recipe, { "2 fast", Region(Target::CGRAM, 0, 1) }, mem);
        REQUIRE(bad_name);
        CHECK(bad_name->find("area's name") != std::string::npos);
        CHECK(check_area(recipe, { "big", Region(Target::OAM, 0, 0x400) }, mem));

        // Moving "tiles" so its stamp would copy from past the end of memory is refused.
        CHECK_FALSE(check_area(recipe, { "tiles", rect_region(Target::WRAM, 0x3000, Rect{ 64, 16, 4 }) }, mem));
        recipe.rules[0].op.source = uint32_t(mem.size(Target::WRAM) - 100);
        auto err = check_area(recipe, { "tiles", rect_region(Target::WRAM, 0x3000, Rect{ 64, 16, 4 }) }, mem);
        REQUIRE(err);
        CHECK(err->find("stamp") != std::string::npos);
    }

    TEST_CASE("made-up names skip the ones taken, in the recipe and in the game's library")
    {
        Recipe recipe;
        CHECK(free_area_name(recipe, {}) == "Area 1");
        recipe.areas.push_back({ "Area 1", Region(Target::WRAM, 0, 1) });
        CHECK(free_area_name(recipe, {}) == "Area 2");
        Regions library{ { "Area 2", { Target::WRAM, 4, 5 } } };
        CHECK(free_area_name(recipe, library) == "Area 3");
        CHECK_FALSE(validate_region_name(free_area_name(recipe, library)));
    }

    TEST_CASE("painted bytes inside a place")
    {
        std::vector<Patch> patches;
        add_patch_bytes(patches, Target::WRAM, { { 0x0FFE, 1 }, { 0x0FFF, 1 }, { 0x1000, 1 }, { 0x1001, 1 } });
        add_patch_bytes(patches, Target::WRAM, { { 0x100F, 2 }, { 0x1010, 2 }, { 0x1040, 2 } });
        add_patch_bytes(patches, Target::CGRAM, { { 0x10, 3 } });

        CHECK(painted_in(patches, Region(Target::WRAM, 0, 0xFFFF)) == 7);
        CHECK(painted_in(patches, Region(Target::WRAM, 0x0FFF, 0x1000)) == 2);
        CHECK(painted_in(patches, Region(Target::WRAM, 0x2000, 0x2FFF)) == 0);
        CHECK(painted_in(patches, Region(Target::CGRAM, 0, 0x1FF)) == 1);
        // The rectangle holds 0x1000, 0x1001, 0x100F and 0x1040; 0x1010 is beside it.
        CHECK(painted_in(patches, box()) == 4);
        CHECK(painted_offsets_in(patches, box()) == std::vector<uint32_t>{ 0x1000, 0x1001, 0x100F, 0x1040 });
    }

    TEST_CASE("the rows of the Areas list: the recipe's areas, unnamed places, the library's, then loose paint")
    {
        Recipe recipe;
        recipe.areas.push_back({ "tiles", box() });
        recipe.areas.push_back({ "palette", Region(Target::CGRAM, 0, 0x1FF) }); // another memory
        recipe.areas.push_back({ "empty", Region(Target::WRAM, 0x8000, 0x80FF) });
        Rule a = rule_at("shift", box());
        a.area = "tiles";
        Rule b = rule_at("noise", Region(Target::WRAM, 0x2000, 0x2FFF));
        Rule c = rule_at("more noise", Region(Target::WRAM, 0x2000, 0x2FFF)); // the same place: one row
        Rule d = rule_at("stats drift", Region(Target::WRAM, 0x0F00, 0x0F3F));
        d.region = "stats";
        Rule e = rule_at("colours", Region(Target::CGRAM, 0, 0x1FF));
        e.area = "palette";
        recipe.rules = { a, b, c, d, e };
        Regions library{ { "stats", { Target::WRAM, 0x0F00, 0x0F3F } }, { "enemies", { Target::WRAM, 0x1200, 0x12FF } } };

        auto rows = area_rows(recipe, library, Target::WRAM, 0x20000);
        REQUIRE(rows.size() == 5);
        CHECK(rows[0].kind == AreaRow::Kind::Recipe);
        CHECK(rows[0].name == "tiles");
        REQUIRE(rows[0].rules.size() == 1);
        CHECK(rows[0].rules[0].index == 0);
        CHECK(rows[1].name == "empty");
        CHECK(rows[1].rules.empty());
        CHECK(rows[2].kind == AreaRow::Kind::Implied);
        CHECK(rows[2].name == "noise"); // its first rule's name
        REQUIRE(rows[2].rules.size() == 2);
        CHECK(rows[2].rules[1].index == 2);
        CHECK(rows[3].kind == AreaRow::Kind::Library);
        CHECK(rows[3].name == "enemies");
        CHECK(rows[4].name == "stats");
        REQUIRE(rows[4].rules.size() == 1);
        CHECK(rows[4].rules[0].rule.name == "stats drift");

        auto cg = area_rows(recipe, library, Target::CGRAM, 512);
        REQUIRE(cg.size() == 1);
        CHECK(cg[0].name == "palette");
        CHECK(area_rows(recipe, library, Target::VRAM, 0x10000).empty());

        // Paint: counted under every area that holds it; what none holds is a row of its own.
        add_patch_bytes(recipe.patches, Target::WRAM, { { 0x1000, 9 }, { 0x1001, 9 }, { 0x2000, 9 }, { 0x7000, 9 } });
        rows = area_rows(recipe, library, Target::WRAM, 0x20000);
        REQUIRE(rows.size() == 6);
        CHECK(rows[0].painted == 2);
        CHECK(rows[2].painted == 1);
        CHECK(rows[5].kind == AreaRow::Kind::Paint);
        CHECK(rows[5].painted == 1);
        CHECK(rows[5].where.last == 0x1FFFFu);
        CHECK(loose_paint(recipe, library, Target::WRAM) == std::vector<uint32_t>{ 0x7000 });
        CHECK(loose_paint(recipe, library, Target::ROM).empty());

        // An old recipe: only paint. One row, all of it.
        Recipe old;
        add_patch_bytes(old.patches, Target::ROM, { { 0x10, 1 }, { 0x11, 1 } });
        rows = area_rows(old, {}, Target::ROM, 0x80000);
        REQUIRE(rows.size() == 1);
        CHECK(rows[0].kind == AreaRow::Kind::Paint);
        CHECK(rows[0].painted == 2);
        CHECK(rows[0].where.last == 0x7FFFFu);
    }

    TEST_CASE("the engine: an area moves its rules, renames with them, and lets go of them")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        recipe.name = "areas";
        recipe.areas.push_back({ "tiles", box() });
        Rule on = rule_at("shift", box());
        on.area = "tiles";
        Rule off = rule_at("noise", Region(Target::WRAM, 0x2000, 0x2FFF));
        Rule stray = rule_at("stray", Region(Target::WRAM, 0x10, 0x20));
        stray.area = "tiles"; // says tiles, but isn't there: it keeps its place
        Rule lost = rule_at("lost", box());
        lost.area = "no such area";
        recipe.rules = { on, off, stray, lost };
        e.set_recipe(recipe);
        CHECK(e.recipe().rules[0].area == "tiles");
        CHECK(e.recipe().rules[2].area.empty());
        CHECK(e.recipe().rules[2].range.first == 0x10u);
        CHECK(e.recipe().rules[3].area.empty());

        e.set_active(true);
        for (int i = 0; i < 20; i++)
            e.on_frame(mem);
        auto id_on = e.rule_id(0), id_off = e.rule_id(1);

        // Renaming changes nothing about the run.
        e.rename_area("tiles", "title tiles");
        CHECK(e.recipe().areas[0].name == "title tiles");
        CHECK(e.recipe().rules[0].area == "title tiles");
        CHECK(e.rule_id(0) == id_on);
        CHECK(e.current_frame() == 20);

        // Moving it moves its rule, which starts over; the others carry on.
        Region there = rect_region(Target::WRAM, 0x4000, Rect{ 64, 16, 4 });
        e.put_area({ "title tiles", there });
        CHECK(e.recipe().areas.size() == 1);
        CHECK(place_of(e.recipe().rules[0]).same_place(there));
        CHECK(e.recipe().rules[0].area == "title tiles");
        CHECK(e.rule_id(0) != id_on);
        CHECK(e.rule_id(1) == id_off);
        CHECK(e.current_frame() == 20);
        auto id_moved = e.rule_id(0);
        e.put_area({ "title tiles", there }); // put where it is: nothing starts over
        CHECK(e.rule_id(0) == id_moved);

        // Moving an area with several rules on it moves them all.
        Rule second = rule_at("second", there);
        second.area = "title tiles";
        size_t added = e.add_rule(second);
        Region elsewhere = rect_region(Target::WRAM, 0x6000, Rect{ 64, 16, 4 });
        e.put_area({ "title tiles", elsewhere });
        for (size_t i : { size_t(0), added })
        {
            CHECK(e.recipe().rules[i].area == "title tiles");
            CHECK(place_of(e.recipe().rules[i]).same_place(elsewhere));
        }
        e.put_area({ "title tiles", there });
        e.remove_rule(added);

        // A new area, and a rule that is exactly there joins it without starting over.
        e.put_area({ "noise field", Region(Target::WRAM, 0x2000, 0x2FFF) });
        CHECK(e.recipe().areas.size() == 2);
        e.set_rule_area(1, "noise field");
        CHECK(e.recipe().rules[1].area == "noise field");
        CHECK(e.rule_id(1) == id_off);
        e.set_rule_area(2, "noise field"); // it's somewhere else: refused
        CHECK(e.recipe().rules[2].area.empty());

        // A rule edited to another place keeps the place and leaves the area.
        Rule edited = e.recipe().rules[1];
        edited.range.last = 0x20FF;
        e.replace_rule(1, edited);
        CHECK(e.recipe().rules[1].area.empty());
        CHECK(e.recipe().rules[1].range.last == 0x20FFu);

        // Kept for the game: the rule points at the library's area of that name.
        e.area_to_region("title tiles");
        CHECK(e.recipe().areas.size() == 1);
        CHECK(e.recipe().rules[0].area.empty());
        CHECK(e.recipe().rules[0].region == "title tiles");
        CHECK(place_of(e.recipe().rules[0]).same_place(there));

        // Removed: its rules keep their place.
        Rule again = e.recipe().rules[1];
        again.range.last = 0x2FFF;
        again.area = "noise field";
        e.replace_rule(1, again);
        CHECK(e.recipe().rules[1].area == "noise field");
        e.remove_area("noise field");
        CHECK(e.recipe().areas.empty());
        CHECK(e.recipe().rules[1].area.empty());
        CHECK(e.recipe().rules[1].range.last == 0x2FFFu);
    }

    TEST_CASE("a typed size: the first byte stays, too much is cut (UX-37)")
    {
        constexpr size_t kSize = 0x20000;
        Region run(Target::WRAM, 0x160E, 0x160F);
        auto last = [&](const char *text) {
            auto r = resized(run, text, kSize);
            CAPTURE(text);
            CHECK(r.error.empty());
            CHECK(r.where.first == 0x160Eu);
            return r.where.last;
        };
        for (auto text : { "12", "$C", "0x0c", "12 bytes", " 12bytes ", "$C bytes" })
            CHECK(last(text) == 0x1619u);
        CHECK(last("1 byte") == 0x160Eu);
        CHECK(last("2 KB") == 0x160Eu + 2047);
        CHECK(last("999999") == 0x1FFFFu);
        CHECK(last("8 MB") == 0x1FFFFu);
        CHECK(resized(run, "8 MB", kSize).cut);
        CHECK_FALSE(resized(run, "12", kSize).cut);
        for (auto text : { "", "0", "-3", "lots", "16 x 8", "1.5 KB", "12 13" })
        {
            CAPTURE(text);
            auto r = resized(run, text, kSize);
            CHECK_FALSE(r.error.empty());
            CHECK(r.where.same_place(run));
        }

        Region box = rect_region(Target::WRAM, 0x1010, Rect{ 64, 16, 8 });
        auto big = resized(box, "32 x 4", kSize);
        CHECK(big.error.empty());
        CHECK(big.where.same_place(rect_region(Target::WRAM, 0x1010, Rect{ 64, 32, 4 })));
        auto wide = resized(box, "100x99999", kSize); // to the row's end, and the last whole row
        CHECK(wide.cut);
        CHECK(wide.where.rect->width == 48u);
        CHECK(wide.where.last <= 0x1FFFFu);
        CHECK(wide.where.last + 64 > 0x1FFFFu);
        CHECK_FALSE(validate_region(wide.where, LargestMemory{}));
        CHECK_FALSE(resized(box, "12", kSize).error.empty());

        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 8;
        CHECK_FALSE(can_resize(flag));
        CHECK_FALSE(resized(flag, "2", kSize).error.empty());
    }

    TEST_CASE("a named area of the game moves: the rules on it follow, and what can't stops it (UX-37)")
    {
        LargestMemory sizes;
        Region was(Target::WRAM, 0x100, 0x101), now(Target::WRAM, 0x100, 0x10F);
        Rule on = rule_at("on", was), off = rule_at("off", was);
        on.region = "stats";
        Recipe r;
        r.rules = { on, off };
        CHECK_FALSE(check_library_area(r, {}, "stats", now, sizes));
        CHECK(check_library_area(r, {}, "stats", Region(Target::WRAM, 0, 0x20000), sizes)); // past the end
        MemoryTriggers triggers;
        triggers["Lives"] = MemoryTrigger{ .where = was, .region = "stats" };
        auto why = check_library_area(r, triggers, "stats", now, sizes);
        REQUIRE(why);
        CHECK(why->find("Lives") != std::string::npos);
        CHECK_FALSE(check_library_area(r, triggers, "stats", Region(Target::WRAM, 0x100, 0x100), sizes));

        Engine e;
        e.set_recipe(r);
        auto other = e.rule_id(1);
        e.move_region("stats", now);
        CHECK(place_of(e.recipe().rules[0]).same_place(now));
        CHECK(e.recipe().rules[0].region == "stats");
        CHECK(place_of(e.recipe().rules[1]).same_place(was));
        CHECK(e.rule_id(1) == other);
    }
}
