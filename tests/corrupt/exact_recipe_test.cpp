#include "corrupt/engine.h"
#include "corrupt/exact_recipe.h"
#include "corrupt/recipe_json.h"
#include "fake_memory.h"

#include "doctest/doctest.h"

using namespace corrupt;

namespace
{
MomentWrite rom(uint32_t at, uint8_t value) { return { Target::ROM, at, value }; }
RomAddresses lorom_addresses(size_t size)
{
    RomAddresses where;
    for (uint32_t o = 0; o < size; o += RomAddresses::kChunk)
        where.chunks.push_back(0x808000 + o);
    return where;
}
} // namespace

TEST_SUITE("exact recipe (#124)")
{
    TEST_CASE("what a run changed in the ROM, each at its time, and the rules that did it off")
    {
        std::vector<uint8_t> clean(0x8000, 0x11), flags(0x8000, 0);
        // LDA #$04 at $0100, known as code; the rest isn't.
        clean[0x100] = 0xA9, clean[0x101] = 0x04;
        flags[0x100] = codeflag::Opcode | codeflag::Op8, flags[0x101] = codeflag::Operand | codeflag::Op8;
        auto where = lorom_addresses(clean.size());

        Recipe recipe;
        Rule dice, ram;
        dice.name = "dice", dice.range = { Target::ROM, 0, 0x7FFF };
        ram.name = "ram", ram.range = { Target::WRAM, 0, 0xFF };
        recipe.rules = { dice, ram };
        recipe.changes = { { .function = 0x300, .at = 0x300, .kind = ChangeKind::Data, .value = { 5 }, .was = { 0x11 } },
                           { .function = 0x400, .at = 0x400, .kind = ChangeKind::Data, .value = { 6 }, .was = { 0x11 }, .hotkey = 3, .start_on = false },
                           { .function = 0x410, .at = 0x410, .kind = ChangeKind::Data, .value = { 6 }, .was = { 0x11 }, .hotkey = 4, .start_on = false } };
        Moment run;
        run.rom = { { 0x200, 0x77 }, { 0x300, 5 } }; // there from the start: another change, and the recipe's own
        run.frames.resize(300);
        run.frames[60].during = { rom(0x101, 0xC4) };
        run.frames[90].before = { rom(0x210, 1), rom(0x211, 2), rom(0x212, 3), rom(0x213, 4), rom(0x214, 5), { Target::WRAM, 0x20, 9 } };
        run.frames[95].during = { rom(0x211, 8), rom(0x220, 9), rom(0x230, 1) };
        run.frames[99].during = { rom(0x230, 0x11) }; // put back
        run.frames[120].before = { rom(0x400, 6) };   // its button
        auto out = exact_recipe(recipe, run, clean, flags, where, {}, [](uint32_t at) { return at != 0x220; });
        CHECK(out.written == 8);
        CHECK(out.unused == 1);
        auto &r = out.recipe;
        REQUIRE(r.rules.size() == 2);
        CHECK_FALSE(r.rules[0].enabled);
        CHECK(r.rules[1].enabled);
        auto find = [&](uint32_t at) -> const Change * {
            for (auto &c : r.changes)
                if (c.at == at)
                    return &c;
            return nullptr;
        };
        REQUIRE(find(0x100)); // the whole line
        CHECK(find(0x100)->value == std::vector<uint8_t>{ 0xA9, 0xC4 });
        CHECK(find(0x100)->was == std::vector<uint8_t>{ 0xA9, 0x04 });
        CHECK(find(0x100)->kind == ChangeKind::Bytes);
        CHECK(find(0x100)->after == 60);
        REQUIRE(find(0x200));
        CHECK(find(0x200)->after == 0);
        CHECK(find(0x200)->kind == ChangeKind::Data);
        REQUIRE(find(0x210)); // up to where another time or another value begins
        CHECK(find(0x210)->value == std::vector<uint8_t>{ 1 });
        CHECK(find(0x210)->after == 90);
        REQUIRE(find(0x211));
        CHECK(find(0x211)->value == std::vector<uint8_t>{ 8 });
        CHECK(find(0x211)->after == 95);
        REQUIRE(find(0x212));
        CHECK(find(0x212)->value == std::vector<uint8_t>{ 3, 4, 5 });
        CHECK_FALSE(find(0x220));
        CHECK_FALSE(find(0x230));
        CHECK(find(0x300)->after == 0);
        CHECK(find(0x400)->start_on);
        CHECK(find(0x400)->after == 120);
        CHECK(find(0x400)->hotkey == 3);
        CHECK_FALSE(find(0x410)->start_on);
        CHECK(r.changes.size() == 8);

        // It is written and read back whole.
        auto again = parse_recipe(write_recipe(r), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->changes == r.changes);
    }

    TEST_CASE("the recipe's own changes and switches start as the run had them")
    {
        std::vector<uint8_t> clean(0x8000, 0x11), flags(0x8000, 0);
        Recipe recipe;
        auto change = [](uint32_t at, uint32_t after) {
            return Change{ .function = at, .at = at, .kind = ChangeKind::Data, .value = { 5 }, .was = { 0x11 }, .after = after };
        };
        recipe.changes = { change(0x300, 1200), change(0x310, 1200), change(0x320, 0) };
        recipe.switches = { { .entry = 0x400, .ret = 0x60, .was = 0x11 }, { .entry = 0x410, .ret = 0x60, .was = 0x11 },
                            { .entry = 0x420, .ret = 0x60, .was = 0x11, .start_off = true } };
        Moment run;
        run.rom = { { 0x300, 5 }, { 0x400, 0x60 } }; // kept long after its time: there from the start
        run.frames.resize(300);
        run.frames[70].during = { rom(0x310, 5) }; // the run's 1200 is the moment's 70
        run.frames[80].before = { rom(0x410, 0x60) }; // a switch, pressed
        auto r = exact_recipe(recipe, run, clean, flags, lorom_addresses(clean.size()), {}, {}).recipe;
        REQUIRE(r.changes.size() == 4);
        CHECK(r.changes[0].after == 0);
        CHECK(r.changes[0].start_on);
        CHECK(r.changes[1].after == 70);
        CHECK_FALSE(r.changes[2].start_on); // the crash guard took it out: it doesn't come back
        CHECK(r.changes[3].at == 0x410); // a switch can't say when, a change can
        CHECK(r.changes[3].after == 80);
        REQUIRE(r.switches.size() == 2);
        CHECK(r.switches[0].start_off);
        CHECK_FALSE(r.switches[1].start_off);
    }

    TEST_CASE("a rule that puts functions back on stays on, and what it had off isn't kept off for good")
    {
        std::vector<uint8_t> clean(0x8000, 0x11), flags(0x8000, 0);
        FunctionBodies bodies;
        bodies[0x500].code = { { 0x500, 1 } };
        Recipe recipe;
        Rule flicker;
        flicker.range = { Target::ROM, 0, 0x7FFF };
        flicker.op.type = OpType::Kill;
        flicker.op.put_back = 30;
        recipe.rules = { flicker };
        Moment run;
        run.frames.resize(100);
        run.frames[90].during = { rom(0x500, 0x60), rom(0x700, 3) };
        auto out = exact_recipe(recipe, run, clean, flags, lorom_addresses(clean.size()), bodies, {});
        CHECK(out.rolls);
        CHECK(out.recipe.rules[0].enabled);
        REQUIRE(out.recipe.changes.size() == 1);
        CHECK(out.recipe.changes[0].at == 0x700);

        // With another that leaves them off: only what went back and forth is the flicker's.
        flicker.op.put_back = 0;
        recipe.rules.push_back(flicker);
        bodies[0x600].code = { { 0x600, 1 } };
        run.frames[20].during = { rom(0x600, 0x60) };
        run.frames[50].during = { rom(0x600, 0x11) };
        run.frames[80].during = { rom(0x600, 0x60) };
        out = exact_recipe(recipe, run, clean, flags, lorom_addresses(clean.size()), bodies, {});
        CHECK(out.recipe.rules[0].enabled);
        CHECK_FALSE(out.recipe.rules[1].enabled);
        REQUIRE(out.recipe.changes.size() == 2);
        CHECK(out.recipe.changes[0].at == 0x500);
        CHECK(out.recipe.changes[1].at == 0x700);
    }

    TEST_CASE("a line in a function that is painted too stands alone, so the paint isn't cleaned away; it stops at the most")
    {
        std::vector<uint8_t> clean(0x8000, 0x11), flags(0x8000, 0);
        for (uint32_t at : { 0x500u, 0x600u })
        {
            clean[at] = 0xA9, clean[at + 1] = 4;
            flags[at] = codeflag::Opcode | codeflag::Op8, flags[at + 1] = codeflag::Operand | codeflag::Op8;
        }
        FunctionBodies bodies;
        bodies[0x4F0].code = { { 0x500, 2 }, { 0x510, 2 } };
        bodies[0x5F0].code = { { 0x600, 2 }, { 0x610, 2 } };
        Recipe recipe;
        recipe.patches = { { Target::ROM, 0x510, { 7 } } };
        Moment run;
        run.frames.resize(100);
        run.frames[90].during = { rom(0x501, 9), rom(0x601, 9) };
        auto r = exact_recipe(recipe, run, clean, flags, lorom_addresses(clean.size()), bodies, {}).recipe;
        REQUIRE(r.changes.size() == 2);
        CHECK(r.changes[0].function == 0x500);
        CHECK(r.changes[1].function == 0x5F0);
        auto few = exact_recipe(recipe, run, clean, flags, lorom_addresses(clean.size()), bodies, {}, 1);
        CHECK(few.too_many);
    }

    TEST_CASE("a painting there from the start stays one")
    {
        std::vector<uint8_t> clean(0x8000, 0x11), flags(0x8000, 0);
        Moment run;
        for (uint32_t i = 0; i < kMostLines + 1; i++)
            run.rom.push_back({ 0x1000 + i * 2, 7 });
        run.frames.resize(10);
        run.frames[5].during = { rom(0x2000, 9) };
        auto out = exact_recipe({}, run, clean, flags, lorom_addresses(clean.size()), {}, {});
        CHECK(patched_bytes(out.recipe.patches) == kMostLines + 1);
        REQUIRE(out.recipe.changes.size() == 1);
        CHECK(out.recipe.changes[0].at == 0x2000);
    }

    TEST_CASE("the engine puts a change in after its time, once")
    {
        FakeMemory mem;
        mem.of(Target::ROM)[0x500] = 0x20;
        Recipe r;
        r.changes = { { .function = 0x500, .at = 0x500, .kind = ChangeKind::Data, .value = { 0x21 }, .was = { 0x20 }, .after = 3 } };
        Engine e;
        e.set_recipe(r);
        e.set_active(true);
        e.apply_changes(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x20);
        for (int f = 0; f < 3; f++)
            e.on_frame(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x20); // three frames played as they were
        e.on_frame(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x21);
        mem.of(Target::ROM)[0x500] = 0x20; // the crash guard took it out
        for (int f = 0; f < 10; f++)
            e.on_frame(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x20);
        // Gone back to before its time by the guard, and the ROM with it: due again, three times at most, and not when it's
        // what the guard blamed. A test ahead goes back too, as often as it likes.
        e.set_active(false);
        e.set_active(true);
        auto start = e.snapshot();
        for (int f = 0; f < 5; f++)
            e.on_frame(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x21);
        mem.of(Target::ROM)[0x500] = 0x20;
        e.restore(start);
        for (int f = 0; f < 5; f++)
            e.on_frame(mem);
        CHECK(mem.of(Target::ROM)[0x500] == 0x21);
        auto again = [&](bool blamed) {
            mem.of(Target::ROM)[0x500] = 0x20;
            uint64_t reached = e.current_frame();
            e.restore(start);
            e.went_back(reached);
            if (blamed)
                e.took_out({ 0x4FF, 0x500 });
            for (int f = 0; f < 5; f++)
                e.on_frame(mem);
            return mem.of(Target::ROM)[0x500] == 0x21;
        };
        CHECK(again(false));
        CHECK(again(false));
        CHECK_FALSE(again(false));
        e.set_active(false);
        e.set_active(true); // another run
        start = e.snapshot();
        for (int f = 0; f < 5; f++)
            e.on_frame(mem);
        CHECK(again(false));
        CHECK_FALSE(again(true));
        CHECK_FALSE(parse_recipe(R"({"format":1,"name":"x","changes":[{"function":"0x500","at":"0x500","kind":"data","value":"21","was":"20","after":3,"while":"night"}],"rules":[]})", {}).recipe);
    }
}
