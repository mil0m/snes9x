#include "doctest/doctest.h"

#include "corrupt/engine.h"
#include "corrupt/function_change.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"
#include "corrupt/skip_rule.h"
#include "fake_memory.h"

using namespace corrupt;

namespace
{
const std::vector<Function> kKnown = { { .entry = 0x100, .type = CallType::Near, .frames = 50 },
                                       { .entry = 0x200, .type = CallType::Long, .frames = 90 } };

// Frames out of `n` in which the function at `entry` is off.
int off_in(Engine &e, FakeMemory &mem, uint32_t entry, int n)
{
    int off = 0;
    for (int i = 0; i < n; i++)
    {
        e.on_frame(mem);
        off += mem.read(Target::ROM, entry) != 0xA5;
    }
    return off;
}
} // namespace

TEST_SUITE("skip rules")
{
    TEST_CASE("a function is skipped in its share of the frames, and whole again in the others")
    {
        for (double share : { 0.25, 0.5, 1.0 })
        {
            FakeMemory mem;
            mem.of(Target::ROM)[0x100] = mem.of(Target::ROM)[0x200] = 0xA5;
            Engine e;
            e.set_functions([] { return kKnown; });
            Recipe r;
            r.rules.push_back(skip_rule(0x100, share, "skip gravity"));
            CHECK_FALSE(validate_rule(r.rules[0], mem));
            e.set_recipe(r);
            e.set_active(true);
            int off = off_in(e, mem, 0x100, 400);
            CHECK(off > 400 * share - 40);
            CHECK(off < 400 * share + 40);
            CHECK(mem.read(Target::ROM, 0x200) == 0xA5); // the busier one is left alone
        }
    }

    TEST_CASE("its strength is the share while it runs, and taking the rule out leaves the function whole")
    {
        FakeMemory mem;
        mem.of(Target::ROM)[0x200] = 0xA5;
        Engine e;
        e.set_functions([] { return kKnown; });
        Recipe r;
        r.rules.push_back(skip_rule(0x200, 1.0, "skip it"));
        e.set_recipe(r);
        e.set_active(true);
        CHECK(off_in(e, mem, 0x200, 10) == 10);
        CHECK(mem.read(Target::ROM, 0x200) == kRtl);
        e.set_rule_intensity(0, 0.0);
        CHECK(off_in(e, mem, 0x200, 10) == 0);
        e.set_rule_intensity(0, 1.0);
        CHECK(off_in(e, mem, 0x200, 10) == 10);
        e.remove_rule(0); // while the function is off
        CHECK(off_in(e, mem, 0x200, 10) == 0);
    }

    TEST_CASE("a guard on the function's code lets its own skip rule in, and nothing else")
    {
        HotMask guard;
        for (uint32_t o = 0x100; o < 0x140; o++)
            guard.add(Target::ROM, o);
        auto skip = skip_rule(0x100, 0.5, "skip it"), off = skip_rule(0x120, 0.5, "switched off");
        off.enabled = false;
        leave_to_skips(guard, { skip, off, skip_rule(0x7FFF, 0.5, "not guarded") });
        CHECK_FALSE(guard.is_hot(Target::ROM, 0x100));
        CHECK(guard.count(Target::ROM) == 0x3F);

        FakeMemory mem;
        mem.of(Target::ROM)[0x100] = 0xA5;
        Engine e;
        e.set_functions([] { return kKnown; });
        Recipe r;
        r.rules.push_back(skip_rule(0x100, 1.0, "skip it"));
        e.set_recipe(r);
        e.set_guarded(guard);
        e.set_active(true);
        CHECK(off_in(e, mem, 0x100, 5) == 5);
    }

    TEST_CASE("it's told from other rules, also after a file")
    {
        FakeMemory mem;
        Recipe r;
        r.rules.push_back(skip_rule(0x100, 0.5, "skip it"));
        CHECK(skips_function(r.rules[0], 0x100));
        CHECK_FALSE(skips_function(r.rules[0], 0x200));
        auto back = parse_recipe(write_recipe(r), {});
        REQUIRE(back.recipe);
        CHECK(skips_function(back.recipe->rules[0], 0x100));
        CHECK(back.recipe->rules[0].intensity == doctest::Approx(0.5));
        CHECK(back.recipe->rules[0].test_first == false);
        CHECK(describe_op(r.rules[0]).find("for that frame only") != std::string::npos);
        Rule roulette = r.rules[0];
        roulette.range = { Target::ROM, 0, 0x2FF };
        CHECK_FALSE(skips_function(roulette, 0x100));
        roulette = r.rules[0];
        roulette.op.put_back = 300;
        CHECK_FALSE(skips_function(roulette, 0x100));
    }

    TEST_CASE("beside a change on the same function, both hold")
    {
        FakeMemory mem;
        auto &rom = mem.of(Target::ROM);
        rom[0x100] = 0xA5, rom[0x101] = 0x01, rom[0x102] = 0x02;
        Engine e;
        e.set_functions([] { return kKnown; });
        Recipe r;
        r.rules.push_back(skip_rule(0x100, 1.0, "skip it"));
        Change jump;
        jump.function = jump.at = 0x100;
        jump.kind = ChangeKind::Repeat;
        jump.was = { 0xA5, 0x01, 0x02 };
        jump.value = { 0x4C, 0x00, 0xF0 };
        jump.hotkey = 1;
        jump.start_on = false;
        r.changes.push_back(jump);
        e.set_recipe(r);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(rom[0x100] == kRts);
        CHECK_FALSE(e.change_in(jump, mem));
        e.press_hotkey(1); // while the function is skipped
        e.on_frame(mem);
        CHECK(rom[0x100] == kRts);
        CHECK(rom[0x102] == 0xF0);
        CHECK(e.change_in(jump, mem)); // under the return
        CHECK_FALSE(change_on(jump, mem));
        auto beneath = rom;
        e.undo_put_backs(beneath); // a copy with the function on, the change in it
        CHECK(std::equal(jump.value.begin(), jump.value.end(), beneath.begin() + 0x100));
        CHECK(rom[0x100] == kRts);
        e.set_rule_intensity(0, 0.0);
        e.on_frame(mem);
        CHECK(change_on(jump, mem));
    }

    TEST_CASE("a test that filters every write after a frame still puts a skipped function back")
    {
        FakeMemory mem;
        mem.of(Target::ROM)[0x100] = 0xA5;
        Engine e;
        e.set_functions([] { return kKnown; });
        Recipe r;
        r.rules.push_back(skip_rule(0x100, 1.0, "skip it"));
        e.set_recipe(r);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(mem.read(Target::ROM, 0x100) == kRts);
        e.quiet_after(e.current_frame());
        e.on_frame(mem);
        CHECK(mem.read(Target::ROM, 0x100) == 0xA5);
    }

    TEST_CASE("turned off in a frame where it was skipped, the function is whole again")
    {
        FakeMemory mem;
        mem.of(Target::ROM)[0x100] = 0xA5;
        Engine e;
        e.set_functions([] { return kKnown; });
        Recipe r;
        r.rules.push_back(skip_rule(0x100, 1.0, "skip it"));
        e.set_recipe(r);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(mem.read(Target::ROM, 0x100) == kRts);
        e.set_active(false);
        e.on_frame(mem);
        CHECK(mem.read(Target::ROM, 0x100) == 0xA5);
        mem.of(Target::ROM)[0x100] = kRts; // someone else's, later
        e.on_frame(mem);
        CHECK(mem.read(Target::ROM, 0x100) == kRts);
    }
}
