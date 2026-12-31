#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/live_reset.h"
#include "corrupt/picture_chip.h"
#include "corrupt/recipe_json.h"

using namespace corrupt;

// Back to normal while the corruption goes on (UX-33).

namespace
{

Rule add_one(Target t, uint32_t first, uint32_t last, const char *name = "r")
{
    Rule r;
    r.name = name;
    r.range = { t, first, last };
    r.op = { .type = OpType::Add, .min = 1, .max = 1 };
    r.when = { .type = TriggerType::EveryFrames, .every = 1 };
    r.count = 1;
    return r;
}

struct Game
{
    FakeMemory mem;
    RomKeeper rom{ mem };
    Engine engine;
    LiveReset reset;

    explicit Game(std::vector<Rule> rules, std::vector<Patch> patches = {})
    {
        for (size_t i = 0; i < mem.of(Target::ROM).size(); i++)
            mem.of(Target::ROM)[i] = uint8_t(i * 7);
        rom.set_clock([this] { return engine.current_frame(); });
        rom.game_loaded({});
        Recipe recipe;
        recipe.rules = std::move(rules);
        recipe.patches = std::move(patches);
        engine.set_recipe(recipe);
        engine.set_active(true);
        engine.apply_patches(rom);
    }
    void play(int frames)
    {
        for (int i = 0; i < frames; i++)
            engine.on_frame(rom);
    }
    uint8_t at(Target t, uint32_t o) { return mem.of(t)[o]; }
    static uint8_t clean(uint32_t o) { return uint8_t(o * 7); }
};

GuardOutcome rolled_back_to(uint64_t frame)
{
    GuardOutcome out;
    out.kind = GuardOutcome::RolledBack;
    out.restored_frame = frame;
    return out;
}

} // namespace

TEST_SUITE("reset and keep corrupting (UX-33)")
{
    TEST_CASE("one rule: its changes go back, it goes on from normal, the others are left alone")
    {
        for (auto t : { Target::ROM, Target::PICTURE, Target::SOUND, Target::VRAM, Target::CGRAM, Target::OAM })
        {
            CAPTURE(target_name(t));
            Game g({ add_one(t, 0x10, 0x10, "mine"), add_one(t, 0x11, 0x11) });
            uint8_t before = g.at(t, 0x10), other = g.at(t, 0x11);
            g.play(5);
            CHECK(g.at(t, 0x10) == uint8_t(before + 5));

            g.reset.ask(g.engine.rule_id(0));
            auto done = g.reset.between_frames(g.engine, g.rom);
            CHECK(done.any);
            CHECK_FALSE(done.all);
            CHECK(done.bytes == 1);
            CHECK(done.rule == "mine");
            CHECK(g.at(t, 0x10) == before);
            CHECK(g.at(t, 0x11) == uint8_t(other + 5));
            CHECK(g.engine.active());
            CHECK(g.engine.current_frame() == 5); // the run isn't started again

            g.play(1);
            CHECK(g.at(t, 0x10) == uint8_t(before + 1));
            CHECK(g.at(t, 0x11) == uint8_t(other + 6));
            CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any); // once
        }
    }

    TEST_CASE("one rule on RAM: nothing happens, an old value there can crash the game")
    {
        for (auto t : { Target::WRAM, Target::SRAM, Target::ARAM })
        {
            CAPTURE(target_name(t));
            Game g({ add_one(t, 0x10, 0x10) });
            g.play(3);
            g.reset.ask(g.engine.rule_id(0));
            CHECK(g.reset.between_frames(g.engine, g.rom).bytes == 0);
            CHECK(g.at(t, 0x10) == 3);
        }
    }

    TEST_CASE("one ROM rule over paint and a kept line: the paint is there again, the kept line stays")
    {
        Game g({ add_one(Target::ROM, 0x20, 0x20), add_one(Target::ROM, 0x30, 0x30) },
               { { Target::ROM, 0x20, { 0x99 } } });
        g.play(4);
        CHECK(g.at(Target::ROM, 0x20) == 0x9D);
        g.engine.add_pins({ { 0x30, g.at(Target::ROM, 0x30), Game::clean(0x30) } });
        g.engine.reset_rule(0, g.rom);
        g.engine.reset_rule(1, g.rom);
        CHECK(g.at(Target::ROM, 0x20) == 0x99);
        CHECK(g.at(Target::ROM, 0x30) == uint8_t(Game::clean(0x30) + 4));
    }

    TEST_CASE("an edited rule still puts back what it changed before the edit")
    {
        for (auto t : { Target::ROM, Target::VRAM })
        {
            CAPTURE(target_name(t));
            Game g({ add_one(t, 0x10, 0x10) });
            uint8_t before = g.at(t, 0x10);
            g.play(3);
            g.engine.replace_rule(0, add_one(t, 0x40, 0x40));
            g.play(2);
            CHECK(g.engine.reset_rule(0, g.rom) == 2);
            CHECK(g.at(t, 0x10) == before);
        }
    }

    TEST_CASE("a byte the game changed since is the game's; a rule removed since is nothing to reset")
    {
        Game g({ add_one(Target::VRAM, 0x10, 0x10), add_one(Target::VRAM, 0x20, 0x20) });
        g.play(2);
        g.mem.of(Target::VRAM)[0x10] = 0x77;
        CHECK(g.engine.reset_rule(0, g.rom) == 0);
        CHECK(g.at(Target::VRAM, 0x10) == 0x77);
        g.reset.ask(g.engine.rule_id(1));
        g.engine.remove_rule(1);
        CHECK(g.reset.between_frames(g.engine, g.rom).bytes == 0);
    }

    TEST_CASE("a Freeze holds what is there after the reset, not what it held")
    {
        Rule freeze = add_one(Target::VRAM, 0x10, 0x10);
        freeze.op = { .type = OpType::Freeze };
        Game g({ add_one(Target::VRAM, 0x10, 0x10), freeze });
        g.play(3);
        g.engine.reset_rule(0, g.rom);
        g.engine.reset_rule(1, g.rom);
        g.mem.of(Target::VRAM)[0x10] = 0x50; // the game draws something else there
        g.engine.set_rule_enabled(0, false);
        g.play(2);
        CHECK(g.at(Target::VRAM, 0x10) == 0x50);
    }

    TEST_CASE("what a rule has held back for its test never lands")
    {
        Game g({ add_one(Target::ROM, 0x10, 0x10) });
        g.engine.set_code_writes(CodeWrites::Hold);
        g.play(1);
        REQUIRE(g.engine.held().size() == 1);
        auto edits = g.engine.edits();
        g.engine.reset_rule(0, g.rom);
        CHECK(g.engine.held().empty());
        CHECK(g.engine.edits() != edits); // a test ahead starts over
    }

    TEST_CASE("everything: the ROM clean with its paint, the chips at 0, the RAMs left, and it goes on")
    {
        Game g({ add_one(Target::ROM, 0x10, 0x10), add_one(Target::PICTURE, picture::ShiftX, picture::ShiftX),
                 add_one(Target::VRAM, 0x10, 0x10), add_one(Target::WRAM, 0x10, 0x10) },
               { { Target::ROM, 0x20, { 0x99 } } });
        g.engine.set_rule_intensity(0, 0.99);
        g.play(5);
        g.rom.write(Target::ROM, 0x300, 0xEE); // a function switched off by hand
        CHECK(g.rom.changed() == 3);
        g.reset.ask_all();
        auto done = g.reset.between_frames(g.engine, g.rom);
        CHECK(done.all);
        CHECK(g.rom.changed() == 0);
        CHECK(g.at(Target::ROM, 0x20) == Game::clean(0x20));
        CHECK(g.at(Target::PICTURE, picture::ShiftX) == 0);
        CHECK(g.at(Target::VRAM, 0x10) == 0);
        CHECK(g.at(Target::WRAM, 0x10) == 5);
        CHECK(g.engine.active());
        CHECK(g.engine.recipe().rules[0].intensity == doctest::Approx(0.99));
        CHECK(g.engine.recipe().patches.size() == 1); // the recipe is as it was
        g.play(1);
        CHECK(g.at(Target::PICTURE, picture::ShiftX) == 1);
        // A rule's own reset after it knows the ROM as it is now, without the paint.
        g.engine.reset_rule(0, g.rom);
        CHECK(g.rom.changed() == 0);
    }

    TEST_CASE("the ROM's put-backs are undone by a rollback, which then resets again")
    {
        for (bool all : { false, true })
        {
            CAPTURE(all);
            Game g({ add_one(Target::ROM, 0x10, 0x10), add_one(Target::VRAM, 0x10, 0x10) });
            g.play(3);
            auto snap = g.engine.snapshot();
            auto vram = g.mem.of(Target::VRAM);
            g.play(2);
            auto ask = [&] {
                g.reset.ask(g.engine.rule_id(0));
                g.reset.ask(g.engine.rule_id(1));
            };
            all ? g.reset.ask_all() : ask();
            g.reset.between_frames(g.engine, g.rom);
            CHECK(g.rom.changed() == 0);
            g.play(1);

            // The guard goes back to frame 3: exactly what was there then.
            g.engine.restore(snap);
            g.mem.of(Target::VRAM) = vram;
            auto out = rolled_back_to(3);
            g.rom.after_guard(out);
            g.reset.after_guard(out);
            CHECK(g.at(Target::ROM, 0x10) == uint8_t(Game::clean(0x10) + 3));

            g.play(1);
            auto done = g.reset.between_frames(g.engine, g.rom);
            CHECK(done.any);
            CHECK(done.again);
            CHECK(done.all == all);
            CHECK(g.at(Target::ROM, 0x10) == Game::clean(0x10));
            CHECK(g.at(Target::VRAM, 0x10) == 0);

            // One to after it isn't: the checkpoint has it in.
            g.reset.after_guard(rolled_back_to(g.engine.current_frame()));
            CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);
        }
    }

    TEST_CASE("giving up, or another run: nothing is left to do")
    {
        Game g({ add_one(Target::ROM, 0x10, 0x10) });
        g.play(3);
        g.reset.ask_all();
        g.reset.between_frames(g.engine, g.rom);
        GuardOutcome out;
        out.kind = GuardOutcome::GaveUp;
        g.reset.after_guard(out);
        g.reset.after_guard(rolled_back_to(0));
        CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);
    }

    TEST_CASE("a test ahead's own timeline doesn't mark the ROM as changed by the rule")
    {
        Game g({ add_one(Target::ROM, 0x10, 0x10) });
        g.play(1);
        auto side = g.engine.fork();
        g.engine.swap_timeline(side);
        FakeMemory elsewhere;
        g.engine.on_frame(elsewhere); // there the byte was 0
        g.engine.swap_timeline(side);
        g.engine.reset_rule(0, g.rom);
        CHECK(g.at(Target::ROM, 0x10) == Game::clean(0x10));
    }

    TEST_CASE("by itself: a trigger that turns, a key or the pad resets the whole recipe, paint too (UX-40)")
    {
        MemoryTrigger loading;
        loading.where = { Target::WRAM, 0x100, 0x100 };
        loading.test = TriggerTest::Below;
        loading.value = 20;
        for (int way = 0; way < 4; way++)
        {
            CAPTURE(way);
            Game g({ add_one(Target::ROM, 0x10, 0x10), add_one(Target::PICTURE, 0x11, 0x11), add_one(Target::WRAM, 0x12, 0x12) },
                   { { Target::ROM, 0x20, { 0x99 } } });
            g.engine.set_memory_triggers({ { "Loading", loading } });
            MapInput input = way == 0   ? MapInput{ .trigger = "Loading" }
                             : way == 1 ? MapInput{ .key = "Keyboard r" }
                             : way == 2 ? MapInput{ .pad = 1, .buttons = kPadSelect }
                                        : MapInput{ .trigger = "Loading", .not_held = true };
            auto press = [&](bool down) {
                g.mem.of(Target::WRAM)[0x100] = (way == 3 ? !down : down) ? 5 : 20;
                HeldInputs held;
                if (down && way == 1)
                    held.keys.insert("Keyboard r");
                if (down && way == 2)
                    held.pads[0] = kPadSelect | kPadA;
                g.engine.set_held_inputs(held);
            };
            g.engine.set_reset_on({ {}, input }); // one not picked yet does nothing
            press(false);
            int resets = 0;
            auto play = [&](int frames) {
                for (int i = 0; i < frames; i++)
                {
                    g.engine.on_frame(g.rom);
                    auto done = g.reset.between_frames(g.engine, g.rom);
                    resets += done.any;
                    CHECK(done.all == done.any);
                    if (done.any)
                        CHECK(done.input == describe_input(input));
                }
            };
            play(5);
            CHECK(resets == 0);
            CHECK(g.at(Target::ROM, 0x20) == 0x99);
            press(true);
            play(1);
            CHECK(resets == 1);
            CHECK(g.at(Target::ROM, 0x10) == Game::clean(0x10));
            CHECK(g.at(Target::ROM, 0x20) == Game::clean(0x20));
            CHECK(g.at(Target::WRAM, 0x12) == 6); // the RAMs are left
            play(5); // still down: once a press
            CHECK(resets == 1);
            CHECK(g.at(Target::ROM, 0x10) == uint8_t(Game::clean(0x10) + 5));
            press(false);
            play(2);
            press(true);
            play(1);
            CHECK(resets == 2);
            CHECK(g.engine.active());
        }
    }

    TEST_CASE("down already as the run starts, or as it is added, is no press; a look ahead leaves the real one be (UX-40)")
    {
        MemoryTrigger always;
        always.where = { Target::WRAM, 0x100, 0x100 };
        always.value = 0;
        Game g({ add_one(Target::ROM, 0x10, 0x10) });
        g.engine.set_memory_triggers({ { "Always", always } });
        g.play(3);
        g.engine.set_reset_on({ { .trigger = "Always" } });
        g.play(3);
        CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);
        g.engine.set_active(false);
        g.engine.set_active(true); // and from a start
        g.play(3);
        CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);

        g.engine.set_reset_on({ { .key = "k" } });
        g.play(1);
        g.engine.set_held_inputs({ { "k" } });
        g.engine.preview_next(g.rom);
        CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);
        auto ahead = g.engine.fork();
        g.engine.swap_timeline(ahead);
        g.play(1);
        g.engine.swap_timeline(ahead);
        CHECK_FALSE(g.reset.between_frames(g.engine, g.rom).any);
        g.play(1);
        CHECK(g.reset.between_frames(g.engine, g.rom).any);
    }

    TEST_CASE("the recipe file and the triggers it names (UX-40)")
    {
        Recipe r;
        r.name = "r";
        r.reset_on = { { .trigger = "Loading" }, { .pad = kAnyPad, .buttons = kPadStart, .not_held = true }, { .key = "Keyboard r" } };
        auto text = write_recipe(r);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->reset_on == r.reset_on);
        CHECK(uses_trigger(r, "Loading"));
        rename_trigger_in(r, "Loading", "Level loads");
        CHECK(r.reset_on[0].trigger == "Level loads");
        Engine e;
        e.set_recipe(r);
        CHECK(e.missing_triggers() == std::vector<std::string>{ "Level loads" });
        r.reset_on.clear();
        CHECK(write_recipe(r).find("reset_on") == std::string::npos);
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"reset_on":"x"})", {}).recipe);
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"reset_on":[{"pad":9,"button":"A"}]})", {}).recipe);
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"reset_on":[{"trigger":"A","key":"b"}]})", {}).recipe);
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"reset_on":[3]})", {}).recipe);
    }
}
