#include "doctest/doctest.h"
#include "tester_fixture.h"
#include "corrupt/rom_blame.h"

using namespace tester;

namespace
{

Rule once_at(uint64_t frame, uint32_t offset, uint8_t value)
{
    Rule r = live_rom_rule(offset, offset, value, value);
    r.when = { .type = TriggerType::OnceAtFrame, .frame = frame };
    return r;
}

Rule every(uint32_t n, uint32_t offset, uint8_t step)
{
    Rule r = live_rom_rule(offset, offset, 0, 0);
    r.op = { .type = OpType::Add, .min = step, .max = step };
    r.when = { .type = TriggerType::EveryFrames, .every = n };
    return r;
}

} // namespace

TEST_SUITE("test before applying, spread over frames")
{
    TEST_CASE("three frames at a time, held until the test is over, then it lands")
    {
        Fixture f(once_at(5, 0x10, 0x42), 1, Backend::Spread);
        for (int i = 0; i < 5; i++)
            CHECK(f.step().kind == AheadResult::Nothing);
        CHECK(f.engine.held().size() == 1); // fired at frame 5: held
        CHECK(f.engine.event_log().empty());
        for (int i = 0; i < 9; i++)
        {
            CHECK(f.step().kind == AheadResult::Testing);
            CHECK(f.ahead.testing());
            CHECK(f.game.unseen_frames == 3 * (i + 1));
            CHECK(f.byte(0x10) == 0);
        }
        CHECK(f.step().kind == AheadResult::Kept); // 30 frames in 10 steps
        CHECK(!f.ahead.testing());
        CHECK(f.engine.current_frame() == 15);
        CHECK(f.byte(0x10) == 0x42);
        CHECK(f.engine.held().empty());
        REQUIRE(f.engine.event_log().size() == 1);
        CHECK(f.engine.event_log()[0].frame == 15);
        CHECK(f.engine.event_log()[0].write.old_value == 0);
        for (int i = 0; i < 5; i++)
            CHECK(f.step().kind == AheadResult::Nothing);
        CHECK(f.game.unseen_frames == 30);
    }

    TEST_CASE("the real game never sees the test: its state, engine, ROM, map flags and blame")
    {
        Fixture f(once_at(3, 0x10, 0x42), 1, Backend::Spread);
        RomBlame blame(f.rom);
        blame.attach(f.flags.data(), f.flags.size());
        Rule wram;
        wram.name = "wram";
        wram.range = { Target::WRAM, 0x20, 0x20 };
        wram.op = { .type = OpType::Add, .min = 1, .max = 1 };
        wram.when = { .type = TriggerType::EveryFrames, .every = 1 };
        f.engine.add_rule(wram);
        f.rom.write(Target::ROM, 0x30, 7); // an older change, used every frame
        f.game.runs = { 0x10, 0x30 };
        for (int i = 0; i < 3; i++)
            f.step();
        blame.collect(f.engine.current_frame());
        uint32_t used = blame.use(0x30)->frames_used;
        while (f.engine.current_frame() < 10)
        {
            auto flags = f.flags;
            uint32_t frame = f.game.frame;
            uint64_t engine_frame = f.engine.current_frame();
            size_t log = f.engine.event_log().size();
            CHECK(f.ahead.before_frame(f.engine, f.rom, f.game, f.flags).kind == AheadResult::Testing);
            CHECK(f.flags == flags);
            CHECK(f.game.frame == frame);
            CHECK(f.engine.current_frame() == engine_frame);
            CHECK(f.engine.event_log().size() == log);
            CHECK(f.byte(0x10) == 0);
            CHECK(f.byte(0x30) == 7);
            CHECK(f.rom.changed() == 1);
            CHECK(blame.watched() == 1);
            CHECK(blame.use(0x30)->frames_used == used++);
            f.game.frame_once();
            blame.collect(f.engine.current_frame());
        }
        CHECK(f.engine.status().firings == 1 + 10); // the test's own firings count for nothing
    }

    TEST_CASE("the ROM can go on changing while a test runs: each keeps to its own")
    {
        Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
        f.step();
        f.step();
        f.step();
        REQUIRE(f.ahead.testing());
        f.rom.write(Target::ROM, 0x40, 9);          // the real game's: the test doesn't have it
        f.rom.write(Target::ROM, 0x10, kPoison);    // over the byte under test, in the real game only
        std::vector<uint8_t> seen;
        AheadHooks hooks;
        hooks.take_derail = [&]() -> std::optional<DerailWatch::Note> {
            seen.push_back(f.byte(0x40));
            seen.push_back(f.byte(0x10));
            return std::nullopt;
        };
        f.ahead.before_frame(f.engine, f.rom, f.game, f.flags, hooks);
        // The first look is the game's, before the step; then three frames of the test.
        CHECK(seen == std::vector<uint8_t>{ 9, kPoison, 0, 0x42, 0, 0x42, 0, 0x42 });
        CHECK(f.byte(0x40) == 9);
        CHECK(f.byte(0x10) == kPoison);
        f.rom.revert_after(0); // a rollback's undo reaches the real edits only
        CHECK(f.byte(0x40) == 0);
        CHECK(f.byte(0x10) == 0);
        CHECK(f.rom.changed() == 0);
    }

    TEST_CASE("changes that fire while a test runs are held and tested together after it")
    {
        Fixture f(every(4, 0x10, 1), 1, Backend::Spread);
        f.engine.add_rule(every(6, 0x11, 1));
        f.game.runs = {};
        auto first = f.decided();
        CHECK(first.kind == AheadResult::Kept);
        CHECK(first.written == std::vector<uint32_t>{ 0x10 });
        CHECK(f.byte(0x10) == 1);
        CHECK(f.byte(0x11) == 0);
        CHECK(f.engine.current_frame() == 14); // fired at 4, 10 steps
        auto second = f.decided();             // those of frames 6, 8 and 12, and no others
        CHECK(second.written == std::vector<uint32_t>{ 0x11, 0x10, 0x10, 0x11 });
        CHECK(f.byte(0x10) == 3); // an Add goes on from what is held: no step is lost
        CHECK(f.byte(0x11) == 2);
        CHECK(f.ahead.tested() == 2);
    }

    TEST_CASE("the same seed lands the same changes on the same frames")
    {
        auto play = [] {
            Fixture f(live_rom_rule(0x10, 0x20, 0, 0xFF), 9, Backend::Spread);
            f.engine.add_rule(every(7, 0x15, 3));
            f.game.runs = { 0x10, 0x11, 0x12, 0x15 };
            for (int i = 0; i < 300; i++)
                f.step();
            std::vector<std::tuple<uint64_t, uint32_t, uint32_t, int>> log;
            for (auto &e : f.engine.event_log())
                log.push_back({ e.frame, e.rule_index, e.write.offset, e.write.new_value });
            return log;
        };
        auto a = play();
        CHECK(a.size() > 20);
        CHECK(a == play());
    }

    TEST_CASE("a rollback drops the test, and what was held goes back to what it was then")
    {
        Fixture f(every(10, 0x10, 1), 1, Backend::Spread);
        for (int i = 0; i < 8; i++)
            f.step();
        auto before = f.engine.snapshot(); // nothing held yet
        auto state = f.game.save_state();
        for (int i = 0; i < 4; i++)
            f.step();
        REQUIRE(f.ahead.testing());
        auto during = f.engine.snapshot(); // held, under test
        auto during_state = f.game.save_state();

        f.game.load_state(state);
        f.engine.restore(before);
        f.rom.revert_after(before.frame);
        CHECK(f.engine.held().empty());
        CHECK(f.step().kind == AheadResult::Nothing); // the test is gone with it
        CHECK(!f.ahead.testing());
        CHECK(f.step().kind == AheadResult::Nothing); // frame 10 fires again...
        CHECK(f.step().kind == AheadResult::Testing); // ...and is tested again
        CHECK(f.ahead.tested() == 2);

        f.game.load_state(during_state);
        f.engine.restore(during); // back to when it was already held: it isn't lost
        f.ahead.cancel(f.rom);
        CHECK(f.engine.held().size() == 1);
        CHECK(f.decided().kind == AheadResult::Kept);
        CHECK(f.byte(0x10) == 1);
    }

    TEST_CASE("a change that crashed after it landed doesn't come back as it was: the guard's new roll holds for it too")
    {
        Rule r = once_at(2, 0x10, 0);
        r.range = { Target::ROM, 0x10, 0x4F };
        r.op = { .type = OpType::Random, .min = 1, .max = 255 };
        r.count = 8;
        auto offsets = [](const Engine &e) {
            std::vector<std::pair<uint32_t, uint8_t>> out;
            for (auto &w : e.held().at(0).writes)
                out.push_back({ w.offset, w.new_value });
            return out;
        };
        for (bool dampen : { false, true })
        {
            CAPTURE(dampen);
            Fixture f(r, 1, Backend::Spread);
            for (int i = 0; i < 4; i++)
                f.step();
            REQUIRE(f.engine.held().size() == 1);
            auto during = f.engine.snapshot();
            auto state = f.game.save_state();
            auto first = offsets(f.engine);
            CHECK(f.decided().kind == AheadResult::Kept); // passed, landed, and then the game crashes

            // As the crash guard does it.
            f.game.load_state(state);
            f.engine.restore(during);
            f.rom.revert_after(during.frame);
            if (dampen)
            {
                f.engine.set_rule_intensity(0, 0.5);
                f.engine.roll_held_again(0);
            }
            else
                f.engine.reroll_rule(0, 12345);
            CHECK(f.step().kind == AheadResult::Testing);
            REQUIRE(f.engine.held().size() == 1);
            CHECK(offsets(f.engine) != first);
            CHECK(f.engine.held()[0].writes.size() == (dampen ? 4u : 8u));
            auto second = offsets(f.engine);
            CHECK(f.decided().kind == AheadResult::Kept);
            for (auto [o, v] : second)
                CHECK(f.byte(o) == v); // what lands is the new roll

            // With testing turned off meanwhile, too.
            f.game.load_state(state);
            f.engine.restore(during);
            f.rom.revert_after(during.frame);
            f.engine.reroll_rule(0, 999);
            f.ahead.set_config({ .frames = 0 });
            f.step();
            CHECK(std::any_of(first.begin(), first.end(), [&](auto w) { return f.byte(w.first) != w.second; }));
        }
    }

    TEST_CASE("an edited, removed or switched off rule takes its held changes with it")
    {
        auto firing = [](auto change, size_t left) {
            Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
            f.engine.add_rule(once_at(2, 0x20, 0x43));
            for (int i = 0; i < 4; i++)
                f.step();
            REQUIRE(f.ahead.testing());
            change(f.engine);
            CHECK(f.engine.held().size() == left);
            for (int i = 0; i < 40; i++)
                f.step();
            CHECK(f.byte(0x10) == 0);
            CHECK(f.byte(0x20) == (left ? 0x43 : 0));
            CHECK(!f.ahead.testing());
        };
        firing([](Engine &e) { e.remove_rule(0); }, 1);
        firing([](Engine &e) { e.replace_rule(0, once_at(1, 0x10, 1)); }, 1);
        firing([](Engine &e) { e.set_rule_enabled(0, false); }, 1);
        firing([](Engine &e) { e.mute_rule_until(0, 1000); }, 1);
        firing([](Engine &e) { e.set_active(false); }, 0);
        firing([](Engine &e) { e.reroll(4); e.set_rule_enabled(0, false); e.set_rule_enabled(1, false); }, 0);
    }

    TEST_CASE("moving a rule while its change is held: it still lands, as that rule's")
    {
        Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
        f.engine.add_rule(once_at(900, 0x20, 0x43));
        for (int i = 0; i < 4; i++)
            f.step();
        f.engine.move_rule(0, 1);
        CHECK(f.decided().kind == AheadResult::Kept);
        CHECK(f.byte(0x10) == 0x42);
        REQUIRE(f.engine.event_log().size() == 1);
        CHECK(f.engine.event_log()[0].rule_index == 1);
    }

    TEST_CASE("testing turned off lets what is held land at once")
    {
        for (bool stop : { true, false })
        {
            Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
            for (int i = 0; i < 4; i++)
                f.step();
            REQUIRE(f.ahead.testing());
            if (stop)
                f.ahead.stop(f.engine, f.rom);
            else
            {
                f.ahead.set_config({ .frames = 0 });
                CHECK(f.ahead.before_frame(f.engine, f.rom, f.game, f.flags).kind == AheadResult::Nothing);
            }
            CHECK(!f.ahead.testing());
            f.game.frame_once();
            CHECK(f.byte(0x10) == 0x42);
            CHECK(f.engine.held().empty());
        }
    }

    TEST_CASE("the next run doesn't hold anything unless it is tested too")
    {
        Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
        for (int i = 0; i < 4; i++)
            f.step();
        f.engine.reroll(2);
        f.game.frame_once(); // no tester in front of it any more
        f.game.frame_once();
        CHECK(f.byte(0x10) == 0x42);
        CHECK(f.engine.held().empty());
    }

    TEST_CASE("only the guilty rule's change is skipped")
    {
        Fixture f(once_at(2, 0x10, 0x55), 1, Backend::Spread);
        f.engine.add_rule(once_at(2, 0x20, 0x43));
        f.game.runs = {};
        AheadHooks hooks;
        hooks.take_derail = [&]() -> std::optional<DerailWatch::Note> {
            if (f.byte(0x10) == 0x55)
                return DerailWatch::Note{ Landing::MidInstruction, 0x808000, { 0x10 } };
            return std::nullopt;
        };
        auto out = f.decided(hooks);
        CHECK(out.kind == AheadResult::Skipped);
        CHECK(out.skipped == std::vector<uint32_t>{ 0x10 });
        CHECK(out.written == std::vector<uint32_t>{ 0x20 });
        CHECK(f.byte(0x10) == 0);
        CHECK(f.byte(0x20) == 0x43);
        CHECK(f.engine.held().empty());
    }

    TEST_CASE("a sticky rule re-rolled for a crash keeps to its new places")
    {
        for (uint64_t seed = 1; seed < 100; seed++)
        {
            Rule sticky = live_rom_rule(0x10, 0x13, kPoison, kPoison);
            sticky.pick = Pick::Sticky;
            sticky.when = { .type = TriggerType::EveryFrames, .every = 60 };
            Fixture f(sticky, seed, Backend::Spread);
            auto out = f.decided();
            if (out.kind != AheadResult::Rerolled)
                continue;
            REQUIRE(out.written.size() == 1);
            CHECK(f.engine.snapshot().runtimes[0].sticky == out.written);
            return;
        }
        FAIL("no seed re-rolled");
    }

    TEST_CASE("Revert takes back what is held before what has landed")
    {
        Rule r = every(5, 0x10, 1);
        StrengthMapEntry back;
        back.input.pad = 0;
        back.input.buttons = 0x80;
        back.change = MapChange::RevertWhileHeld;
        back.value = 1;
        r.strength_map.push_back(back);
        Fixture f(r, 1, Backend::Spread);
        f.game.runs = {};
        f.decided();
        CHECK(f.byte(0x10) == 1);
        for (int i = 0; i < 6; i++)
            f.step();
        REQUIRE(!f.engine.held().empty());
        HeldInputs pads;
        pads.pads[0] = 0x80;
        for (int i = 0; i < 40; i++)
        {
            f.engine.set_held_inputs(pads);
            f.step();
        }
        CHECK(f.engine.held().empty());
        CHECK(f.byte(0x10) == 0);
    }

    TEST_CASE("a state loaded and put back by a check doesn't disturb it; the game going elsewhere restarts it")
    {
        struct Timed : Game
        {
            using Game::Game;
            uint64_t timeline() const override { return uint64_t(loads); }
        };
        Fixture f(once_at(2, 0x10, 0x42), 1, Backend::Spread);
        Timed game(f.engine, f.rom, f.flags);
        auto step = [&] {
            auto out = f.ahead.before_frame(f.engine, f.rom, game, f.flags);
            game.frame_once();
            return out;
        };
        for (int i = 0; i < 6; i++)
            step();
        int frames = game.unseen_frames;
        game.load_state(game.save_state()); // a kept moment's check
        f.ahead.accept(game.timeline());
        step();
        CHECK(game.unseen_frames == frames + 3);
        CHECK(f.ahead.tested() == 1);
        game.load_state(game.save_state()); // the player loaded a state
        step();
        CHECK(f.ahead.tested() == 2); // from there, afresh
    }
}
