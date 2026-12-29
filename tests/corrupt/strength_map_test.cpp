#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_json.h"
#include "corrupt/strength_map.h"

#include <string>

using namespace corrupt;

// Strength maps (UX-19): an input that sets, raises or lowers a rule's strength while you play.

namespace
{

StrengthMapEntry key_entry(const std::string &key, MapChange change, double value)
{
    StrengthMapEntry e;
    e.input.key = key;
    e.change = change;
    e.value = value;
    return e;
}

StrengthMapEntry pad_entry(int pad, uint16_t buttons, MapChange change, double value)
{
    StrengthMapEntry e;
    e.input.pad = pad;
    e.input.buttons = buttons;
    e.change = change;
    e.value = value;
    return e;
}

Rule mapped_rule(std::vector<StrengthMapEntry> map, double intensity = 0.5)
{
    Rule r;
    r.name = "mapped";
    r.range = { Target::WRAM, 0x10, 0x10 };
    r.op = { .type = OpType::Add, .min = 1, .max = 1 };
    r.when = { .type = TriggerType::EveryFrames, .every = 1 };
    r.intensity = intensity;
    r.strength_map = std::move(map);
    return r;
}

HeldInputs keys(std::initializer_list<std::string> down)
{
    HeldInputs h;
    h.keys = down;
    return h;
}

// One frame of the step, from a base and what was held before.
struct Stepper
{
    std::vector<StrengthMapEntry> map;
    MapState state;
    double now(uint32_t held)
    {
        state = step_strength_map(map, held, state);
        return state.now;
    }
};

} // namespace

TEST_SUITE("strength maps (UX-19)")
{
    TEST_CASE("set while held: the value while down, the strength from before when let go")
    {
        Stepper s{ { key_entry("Keyboard q", MapChange::SetWhileHeld, 80) }, { .base = 30, .now = 30 } };
        CHECK(s.now(0) == 30);
        CHECK(s.now(1) == 80);
        CHECK(s.now(1) == 80);
        CHECK(s.now(0) == 30);
    }

    TEST_CASE("set, add and subtract work once a press, not every frame it is held")
    {
        Stepper set{ { key_entry("k", MapChange::Set, 70) }, { .base = 10, .now = 10 } };
        CHECK(set.now(1) == 70);
        set.state.base = 20; // moved by hand meanwhile
        set.state.now = 20;
        CHECK(set.now(1) == 20); // still the same press
        CHECK(set.now(0) == 20);
        CHECK(set.now(1) == 70); // a new press

        Stepper add{ { key_entry("k", MapChange::Add, 25) }, { .base = 50, .now = 50 } };
        CHECK(add.now(1) == 75);
        CHECK(add.now(1) == 75);
        CHECK(add.now(0) == 75);
        CHECK(add.now(1) == 100);
        CHECK(add.now(0) == 100);
        CHECK(add.now(1) == 100); // no further than 100

        Stepper sub{ { key_entry("k", MapChange::Subtract, 40) }, { .base = 50, .now = 50 } };
        CHECK(sub.now(1) == 10);
        CHECK(sub.now(0) == 10);
        CHECK(sub.now(1) == 0); // no lower than 0
    }

    TEST_CASE("add and subtract while held: every frame, decimals add up, the rule's is whole")
    {
        Stepper up{ { key_entry("k", MapChange::AddWhileHeld, 0.4) }, { .base = 10, .now = 10 } };
        CHECK(up.now(1) == 10);  // 10.4
        CHECK(up.now(1) == 11);  // 10.8
        CHECK(up.now(1) == 11);  // 11.2
        CHECK(up.now(0) == 11);  // let go: stays
        CHECK(up.state.base == doctest::Approx(11.2));
        for (int i = 0; i < 300; i++)
            up.now(1);
        CHECK(up.now(1) == 100);

        Stepper down{ { key_entry("k", MapChange::SubtractWhileHeld, 2.5) }, { .base = 6, .now = 6 } };
        CHECK(down.now(1) == 4); // 3.5 rounds to 4
        CHECK(down.now(1) == 1);
        CHECK(down.now(1) == 0);
        CHECK(down.state.base == 0);
    }

    TEST_CASE("entries work together, top to bottom; set while held wins while down")
    {
        Stepper s{ { key_entry("a", MapChange::Add, 10), key_entry("b", MapChange::SetWhileHeld, 90) },
                   { .base = 20, .now = 20 } };
        CHECK(s.now(0b01) == 30);
        CHECK(s.now(0b11) == 90);
        CHECK(s.now(0b10) == 90);
        CHECK(s.now(0b00) == 30);
    }

    TEST_CASE("an unassigned input never counts; a pad entry reads that pad, or any")
    {
        StrengthMapEntry none;
        CHECK_FALSE(none.input.assigned());
        Pads pads{};
        pads[1] = kPadA | kPadUp;
        HeldInputs held;
        held.pads = pads;
        held.keys = { "Keyboard q" };
        CHECK_FALSE(input_down(none.input, held));
        CHECK(input_down(key_entry("Keyboard q", MapChange::Set, 1).input, held));
        CHECK_FALSE(input_down(key_entry("Keyboard w", MapChange::Set, 1).input, held));
        CHECK(input_down(pad_entry(2, kPadA, MapChange::Set, 1).input, held));
        CHECK_FALSE(input_down(pad_entry(1, kPadA, MapChange::Set, 1).input, held));
        CHECK(input_down(pad_entry(kAnyPad, kPadUp, MapChange::Set, 1).input, held));
        CHECK_FALSE(input_down(pad_entry(kAnyPad, kPadB, MapChange::Set, 1).input, held));
    }

    TEST_CASE("names: the pad's buttons, the changes, and what an input says")
    {
        CHECK(pad_button_name(kPadA) == "A");
        CHECK(pad_button_from_name("Right") == kPadRight);
        CHECK(pad_button_from_name("Turbo") == 0);
        CHECK(pad_buttons().size() == 12);
        CHECK(map_change_from_name(map_change_name(MapChange::AddWhileHeld)) == MapChange::AddWhileHeld);
        CHECK(describe_input(MapInput{}) == "Unassigned");
        CHECK(describe_input(pad_entry(kAnyPad, kPadStart, MapChange::Set, 1).input) == "Any pad: Start");
        CHECK(describe_input(pad_entry(2, kPadL, MapChange::Set, 1).input) == "P2: L");
        CHECK(describe_input(key_entry("Keyboard q", MapChange::Set, 1).input) == "Keyboard q");
    }

    TEST_CASE("a map is saved with its rule and read back; bad entries are named")
    {
        Recipe recipe;
        recipe.name = "maps";
        recipe.rules = { mapped_rule({ key_entry("Keyboard q", MapChange::SetWhileHeld, 80),
                                       pad_entry(kAnyPad, kPadA, MapChange::AddWhileHeld, 0.5),
                                       pad_entry(3, kPadSelect, MapChange::Subtract, 12), StrengthMapEntry{} }) };
        std::string json = write_recipe(recipe);
        CHECK(json.find("strength_map") != std::string::npos);
        auto back = parse_recipe(json, {});
        REQUIRE(back.recipe);
        auto &map = back.recipe->rules[0].strength_map;
        REQUIRE(map.size() == 4);
        CHECK(map[0].input.key == "Keyboard q");
        CHECK(map[0].change == MapChange::SetWhileHeld);
        CHECK(map[1].input.pad == kAnyPad);
        CHECK(map[1].input.buttons == kPadA);
        CHECK(map[1].value == doctest::Approx(0.5));
        CHECK(map[2].input.pad == 3);
        CHECK(map[2].change == MapChange::Subtract);
        CHECK_FALSE(map[3].input.assigned());

        // No map: nothing written.
        Recipe plain;
        plain.rules = { mapped_rule({}) };
        CHECK(write_recipe(plain).find("strength_map") == std::string::npos);

        std::string bad = json;
        auto at = bad.find("\"add_while_held\"");
        REQUIRE(at != std::string::npos);
        bad.replace(at, 16, "\"jump\"");
        auto failed = parse_recipe(bad, {});
        CHECK_FALSE(failed.recipe);
        REQUIRE_FALSE(failed.errors.empty());
        CHECK(failed.errors[0].find("strength_map") != std::string::npos);
    }

    TEST_CASE("the engine moves the rule's strength from what is held, each frame, while corrupting")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        recipe.rules = { mapped_rule({ key_entry("Keyboard q", MapChange::AddWhileHeld, 10),
                                       pad_entry(1, kPadB, MapChange::SetWhileHeld, 100) }) };
        e.set_recipe(recipe);

        e.set_held_inputs(keys({ "Keyboard q" }));
        e.on_frame(mem); // not corrupting: nothing moves
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5));

        e.set_active(true);
        e.on_frame(mem);
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.7));

        HeldInputs b;
        b.pads[0] = kPadB;
        e.set_held_inputs(b);
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(1.0));
        e.set_held_inputs({});
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.7));
    }

    TEST_CASE("a run ahead or a restore carries the map's state; the hand on the slider wins")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        recipe.rules = { mapped_rule({ key_entry("k", MapChange::AddWhileHeld, 10) }) };
        e.set_recipe(recipe);
        e.set_active(true);
        e.set_held_inputs(keys({ "k" }));
        e.on_frame(mem); // 60
        auto snap = e.snapshot();
        e.preview_next(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.6)); // a preview moves nothing
        e.on_frame(mem);
        e.on_frame(mem); // 80
        e.restore(snap);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.6));
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.7));

        e.set_rule_intensity(0, 0.2); // by hand
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.3));
    }

    TEST_CASE("back to the run's start, before the map had a say: the strength is the one it started with")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        recipe.rules = { mapped_rule({ key_entry("k", MapChange::AddWhileHeld, 10) }) };
        e.set_recipe(recipe);
        e.set_active(true);
        auto start = e.snapshot(); // frame 0: the guard's first checkpoint can be here
        e.set_held_inputs(keys({ "k" }));
        for (int i = 0; i < 3; i++)
            e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.8));
        e.restore(start);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5));
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.6));
    }

    TEST_CASE("a map is edited live: the rule isn't restarted")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        recipe.rules = { mapped_rule({}) };
        e.set_recipe(recipe);
        e.set_active(true);
        for (int i = 0; i < 4; i++)
            e.on_frame(mem);
        CHECK(e.current_frame() == 4);
        e.set_rule_strength_map(0, { key_entry("k", MapChange::Set, 90) });
        e.set_held_inputs(keys({ "k" }));
        e.on_frame(mem);
        CHECK(e.current_frame() == 5); // a restart would start again from 1
        CHECK(e.recipe().rules[0].strength_map.size() == 1);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.9));
        e.set_rule_strength_map(5, {}); // no such rule: nothing
    }

    TEST_CASE("a map that's too long, or a value out of range, is refused by validation")
    {
        Rule r = mapped_rule({ key_entry("k", MapChange::Set, 101) });
        CHECK(validate_strength_map(r.strength_map).has_value());
        r.strength_map[0].value = 50;
        CHECK_FALSE(validate_strength_map(r.strength_map).has_value());
        r.strength_map.assign(kMaxMapEntries + 1, key_entry("k", MapChange::Set, 1));
        CHECK(validate_strength_map(r.strength_map).has_value());
    }

    TEST_CASE("not held (UX-20): the input counts while it is up; a press of it is letting go")
    {
        HeldInputs none, jump;
        jump.pads[0] = kPadB;
        auto up = pad_entry(1, kPadB, MapChange::AddWhileHeld, 10);
        up.input.not_held = true;
        CHECK(input_down(up.input, none));
        CHECK_FALSE(input_down(up.input, jump));
        StrengthMapEntry unassigned;
        unassigned.input.not_held = true;
        CHECK_FALSE(input_down(unassigned.input, none)); // no input: never counts

        // Grow while jump is held, shrink while it isn't.
        auto grow = pad_entry(1, kPadB, MapChange::AddWhileHeld, 10);
        auto shrink = pad_entry(1, kPadB, MapChange::SubtractWhileHeld, 5);
        shrink.input.not_held = true;
        Stepper s{ { grow, shrink }, { .base = 50, .now = 50 } };
        CHECK(s.now(held_bits(s.map, jump)) == 60);
        CHECK(s.now(held_bits(s.map, jump)) == 70);
        CHECK(s.now(held_bits(s.map, none)) == 65);
        CHECK(s.now(held_bits(s.map, none)) == 60);

        // A one-press change on a not-held input fires when it is let go.
        auto on_release = key_entry("k", MapChange::Add, 20);
        on_release.input.not_held = true;
        Stepper r{ { on_release }, { .base = 10, .now = 10, .held = 0 } };
        CHECK(r.now(held_bits(r.map, keys({ "k" }))) == 10); // pressed: nothing yet
        CHECK(r.now(held_bits(r.map, {})) == 30);           // let go
        CHECK(r.now(held_bits(r.map, {})) == 30);

        CHECK(describe_input(up.input) == "Not held: P1: B");
    }

    TEST_CASE("not held: no press is counted when the run starts, or when the map is edited")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        auto entry = key_entry("k", MapChange::Add, 20);
        entry.input.not_held = true; // "up" from the start: that isn't a let-go
        recipe.rules = { mapped_rule({ entry }) };
        e.set_recipe(recipe);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5));
        e.set_rule_strength_map(0, { entry, entry });
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5));
        e.set_held_inputs(keys({ "k" }));
        e.on_frame(mem);
        e.set_held_inputs({});
        e.on_frame(mem); // let go: both entries add
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.9));
    }

    TEST_CASE("not held is saved with the entry and read back")
    {
        Recipe recipe;
        auto entry = pad_entry(kAnyPad, kPadB, MapChange::SubtractWhileHeld, 1);
        entry.input.not_held = true;
        recipe.rules = { mapped_rule({ entry, key_entry("Keyboard q", MapChange::Set, 3) }) };
        std::string json = write_recipe(recipe);
        CHECK(json.find("\"not\"") != std::string::npos);
        auto back = parse_recipe(json, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].strength_map[0].input.not_held);
        CHECK_FALSE(back.recipe->rules[0].strength_map[1].input.not_held);
    }

    TEST_CASE("revert (UX-21): credits per frame held or per press, by firing or by byte; the strength stays")
    {
        auto held = key_entry("k", MapChange::RevertWhileHeld, 0.5);
        auto press = key_entry("p", MapChange::Revert, 3);
        press.by = RevertBy::Byte;
        Stepper s{ { held, press }, { .base = 40, .now = 40 } };
        CHECK(s.now(0b01) == 40);
        CHECK(s.state.reverting);
        CHECK(s.state.revert_firings == doctest::Approx(0.5));
        s.now(0b01);
        CHECK(s.state.revert_firings == doctest::Approx(1.0));
        s.now(0b10); // p pressed
        CHECK(s.state.revert_bytes == doctest::Approx(3));
        CHECK(s.state.reverting);
        s.now(0b10); // still held: once a press
        CHECK(s.state.revert_bytes == doctest::Approx(3));
        CHECK_FALSE(s.state.reverting);
        CHECK(has_revert({ held }));
        CHECK_FALSE(has_revert({ key_entry("k", MapChange::Add, 1) }));
    }

    TEST_CASE("revert in the engine: held, the rule's changes go back newest first and it doesn't fire")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        Rule r = mapped_rule({ key_entry("left", MapChange::RevertWhileHeld, 1) }, 1.0);
        r.range = { Target::VRAM, 0x10, 0x10 };
        r.op = { .type = OpType::Add, .min = 1, .max = 1 };
        recipe.rules = { r };
        // A second rule, on another byte, without a revert entry: nothing of it is put back.
        Rule other = mapped_rule({}, 1.0);
        other.range = { Target::VRAM, 0x20, 0x20 };
        recipe.rules.push_back(other);
        e.set_recipe(recipe);
        e.set_active(true);
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::VRAM)[0x10] == 5);
        CHECK(mem.of(Target::VRAM)[0x20] == 5);
        CHECK(e.snapshot().runtimes[0].revert.bytes() == 1);
        CHECK(e.snapshot().runtimes[1].revert.bytes() == 1); // for its own reset (UX-33)

        e.set_held_inputs(keys({ "left" }));
        e.on_frame(mem);
        // The byte's only entry goes back to before the rule, and the rule didn't fire.
        CHECK(mem.of(Target::VRAM)[0x10] == 0);
        CHECK(mem.of(Target::VRAM)[0x20] == 6);
        e.on_frame(mem);
        CHECK(mem.of(Target::VRAM)[0x10] == 0); // nothing left, still not firing
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(1.0)); // the strength is left alone
        e.set_held_inputs({});
        e.on_frame(mem);
        CHECK(mem.of(Target::VRAM)[0x10] == 1); // let go: it corrupts again
    }

    TEST_CASE("revert by firing puts a whole area firing back; by byte one byte a step")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        auto by_byte = key_entry("b", MapChange::RevertWhileHeld, 1);
        by_byte.by = RevertBy::Byte;
        Rule r = mapped_rule({ key_entry("f", MapChange::Revert, 1), by_byte }, 1.0);
        r.range = { Target::VRAM, 0x100, 0x103 };
        r.op = { .type = OpType::Fill, .value = 9 };
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        recipe.rules = { r };
        e.set_recipe(recipe);
        e.set_active(true);
        e.on_frame(mem);
        for (uint32_t o = 0x100; o <= 0x103; o++)
            CHECK(mem.of(Target::VRAM)[o] == 9);

        e.set_held_inputs(keys({ "b" }));
        e.on_frame(mem); // one byte: the last one written
        int back = 0;
        for (uint32_t o = 0x100; o <= 0x103; o++)
            back += mem.of(Target::VRAM)[o] == 0;
        CHECK(back == 1);

        e.set_held_inputs(keys({ "f" }));
        e.on_frame(mem); // the rest of that firing, together
        for (uint32_t o = 0x100; o <= 0x103; o++)
            CHECK(mem.of(Target::VRAM)[o] == 0);
    }

    TEST_CASE("revert is saved with its unit; on the ROM a map without one keeps no record")
    {
        Recipe recipe;
        auto entry = key_entry("k", MapChange::RevertWhileHeld, 2);
        entry.by = RevertBy::Byte;
        recipe.rules = { mapped_rule({ entry, key_entry("j", MapChange::Revert, 1) }) };
        std::string json = write_recipe(recipe);
        CHECK(json.find("\"by\": \"byte\"") != std::string::npos);
        auto back = parse_recipe(json, {});
        REQUIRE(back.recipe);
        auto &map = back.recipe->rules[0].strength_map;
        CHECK(map[0].change == MapChange::RevertWhileHeld);
        CHECK(map[0].by == RevertBy::Byte);
        CHECK(map[1].change == MapChange::Revert);
        CHECK(map[1].by == RevertBy::Firing);

        FakeMemory mem;
        Engine e;
        Recipe r2;
        Rule rule = mapped_rule({ entry }, 1.0);
        rule.range = { Target::ROM, 0x10, 0x10 };
        r2.rules = { rule };
        e.set_recipe(r2);
        e.set_active(true);
        e.on_frame(mem);
        CHECK_FALSE(e.snapshot().runtimes[0].revert.empty());
        e.set_rule_strength_map(0, { key_entry("k", MapChange::Add, 1) });
        CHECK(e.snapshot().runtimes[0].revert.empty()); // no revert entry: the record goes
    }

    TEST_CASE("base strength on reset (UX-23): a run starts there; stopping leaves the strength where it got to")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        auto rule = mapped_rule({ key_entry("k", MapChange::AddWhileHeld, 10) });
        rule.strength_reset = 30;
        recipe.rules = { rule };
        e.set_recipe(recipe);
        e.set_active(true);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.3)); // from the base, not the saved 50
        e.set_held_inputs(keys({ "k" }));
        e.on_frame(mem);
        e.on_frame(mem);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5));
        e.set_held_inputs({});
        e.set_active(false);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.5)); // stopped: as it got
        e.set_active(true);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.3)); // started again: the base
        e.on_frame(mem);
        e.set_active(true); // already corrupting: no reset
        e.set_rule_intensity(0, 0.8);
        e.set_active(true);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.8));
        e.reroll(99); // a new seed is a new run
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.3));

        // Set from the window: applies at the next start.
        e.set_rule_strength_reset(0, 70);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.3));
        e.set_active(false);
        e.set_active(true);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.7));
    }

    TEST_CASE("base strength on reset: none keeps where it got to; a map with no entries doesn't reset")
    {
        FakeMemory mem;
        Engine e;
        Recipe recipe;
        auto kept = mapped_rule({ key_entry("k", MapChange::AddWhileHeld, 10) }); // strength_reset -1
        auto unmapped = mapped_rule({});
        unmapped.strength_reset = 10;
        recipe.rules = { kept, unmapped };
        e.set_recipe(recipe);
        e.set_active(true);
        e.set_held_inputs(keys({ "k" }));
        e.on_frame(mem);
        e.set_active(false);
        e.set_active(true);
        CHECK(e.recipe().rules[0].intensity == doctest::Approx(0.6));
        CHECK(e.recipe().rules[1].intensity == doctest::Approx(0.5));
    }

    TEST_CASE("base strength on reset is saved with the rule and read back")
    {
        Recipe recipe;
        auto rule = mapped_rule({ key_entry("Keyboard q", MapChange::Add, 3) });
        rule.strength_reset = 25;
        recipe.rules = { rule, mapped_rule({ key_entry("k", MapChange::Add, 1) }) };
        std::string json = write_recipe(recipe);
        CHECK(json.find("\"strength_reset\": 25") != std::string::npos);
        auto back = parse_recipe(json, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].strength_reset == 25);
        CHECK(back.recipe->rules[1].strength_reset == -1); // not written: none

        rule.strength_reset = 150;
        FakeMemory mem;
        CHECK(validate_rule(rule, mem).has_value());
        auto bad = json;
        bad.replace(bad.find("\"strength_reset\": 25"), 20, "\"strength_reset\": \"x\"");
        CHECK_FALSE(parse_recipe(bad, {}).recipe);
    }
}

