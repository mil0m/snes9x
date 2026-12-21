#include "doctest/doctest.h"
#include "tester_fixture.h"

using namespace tester;

// What both ways of testing a change before it lands must agree on.
TEST_SUITE("test before applying, either way")
{
    void both(const std::function<void(Backend)> &test)
    {
        SUBCASE("inside one frame") { test(Backend::InFrame); }
        SUBCASE("spread over frames") { test(Backend::Spread); }
    }

    TEST_CASE("frames without a live ROM write cost nothing")
    {
        both([](Backend b) {
            Rule later = live_rom_rule(0x10, 0x10, 1, 1);
            later.when = { .type = TriggerType::EveryFrames, .every = 50 };
            Fixture f(later, 1, b);
            for (int i = 0; i < 40; i++)
                CHECK(f.step().kind == AheadResult::Nothing);
            CHECK(f.game.saves == 0);
            CHECK(f.game.unseen_frames == 0);
        });
    }

    TEST_CASE("a change that holds up lands")
    {
        both([](Backend b) {
            Fixture f(live_rom_rule(0x10, 0x10, 0x42, 0x42), 1, b);
            auto out = f.decided();
            CHECK(out.kind == AheadResult::Kept);
            CHECK(out.written == std::vector<uint32_t>{ 0x10 });
            CHECK(out.runs == 1);
            CHECK(out.summary.empty());
            CHECK(f.byte(0x10) == 0x42);
            CHECK(f.game.unseen_frames == 30);
            CHECK(f.game.unseen_begins == f.game.unseen_ends);
            CHECK(f.ahead.tested() == 1);
            REQUIRE(f.engine.event_log().size() == 1);
            CHECK(f.engine.event_log()[0].frame == f.engine.current_frame()); // logged where it landed
        });
    }

    TEST_CASE("a hotkey's change is tested and lands")
    {
        both([](Backend b) {
            Rule key = live_rom_rule(0x10, 0x10, 0x42, 0x42);
            key.when = { .type = TriggerType::Hotkey, .hotkey = 3 };
            Fixture f(key, 1, b);
            f.engine.press_hotkey(3);
            CHECK(f.decided().kind == AheadResult::Kept);
            CHECK(f.byte(0x10) == 0x42);
        });
    }

    TEST_CASE("a change that always crashes is tried, re-rolled, and finally skipped")
    {
        both([](Backend b) {
            Fixture f(live_rom_rule(0x10, 0x10, kPoison, kPoison), 1, b);
            auto out = f.decided();
            CHECK(out.kind == AheadResult::Skipped);
            CHECK(out.rerolls == 2);
            CHECK(out.runs == 4); // three picks and one control run
            CHECK(out.failure.find("CPU stopped") != std::string::npos);
            CHECK(out.headline.find("would crash every time") != std::string::npos);
            CHECK(f.ahead.skipped() == 1);
            for (int i = 0; i < 100; i++) // later firings are tested and skipped too
            {
                f.step();
                REQUIRE(f.byte(0x10) == 0);
                REQUIRE(!f.game.halted);
            }
            CHECK(f.engine.event_log().empty());
            CHECK(f.ahead.skipped() > 1);
        });
    }

    TEST_CASE("a pick that crashes is re-rolled into one that holds up")
    {
        both([](Backend b) {
            int rerolled = 0;
            for (uint64_t seed = 1; seed < 60; seed++)
            {
                Fixture f(live_rom_rule(0x10, 0x13, kPoison, kPoison), seed, b);
                f.game.runs = { 0x10, 0x11 };
                f.game.fragile = std::vector<uint32_t>{ 0x10 };
                auto out = f.decided();
                CAPTURE(seed);
                CHECK(f.byte(0x10) == 0);
                CHECK(!f.game.halted);
                if (out.kind != AheadResult::Rerolled)
                    continue;
                rerolled++;
                REQUIRE(out.written.size() == 1);
                CHECK(f.byte(out.written[0]) == kPoison);
                CHECK(out.headline.find("would crash, so it picked again") != std::string::npos);
                CHECK(f.ahead.rerolled() == 1);
            }
            CHECK(rerolled > 0);
        });
    }

    TEST_CASE("a crash the game has anyway isn't the change's fault")
    {
        both([](Backend b) {
            Rule once = live_rom_rule(0x10, 0x10, kPoison, kPoison);
            once.when = { .type = TriggerType::OnceAtFrame, .frame = 2 };
            Fixture f(once, 1, b);
            f.step();
            f.game.crash_at = f.game.frame + 25; // older damage: the control run crashes too
            f.game.runs = { 0x10 };
            auto out = f.decided();
            CHECK(out.kind == AheadResult::Kept);
            CHECK(out.runs == 2);
        });
    }

    TEST_CASE("a landing blamed on the change is proof enough: no control run")
    {
        both([](Backend b) {
            Fixture f(live_rom_rule(0x10, 0x10, 0x55, 0x55), 1, b);
            f.game.runs = {};
            AheadHooks hooks;
            hooks.take_derail = [&]() -> std::optional<DerailWatch::Note> {
                if (f.byte(0x10) == 0x55)
                    return DerailWatch::Note{ Landing::MidInstruction, 0x808000, { 0x10 } };
                return std::nullopt;
            };
            auto out = f.decided(hooks);
            CHECK(out.kind == AheadResult::Skipped);
            CHECK(out.runs == 3);
            CHECK(out.failure.find("middle of an instruction") != std::string::npos);
        });
    }

    TEST_CASE("a landing blamed on older changes leaves the decision to the instant revert")
    {
        both([](Backend b) {
            Fixture f(live_rom_rule(0x10, 0x10, 0x55, 0x55), 1, b);
            AheadHooks hooks;
            int begins = 0, ends = 0;
            hooks.begin = [&] { begins++; };
            hooks.end = [&] { ends++; };
            hooks.take_derail = [&]() -> std::optional<DerailWatch::Note> {
                if (f.byte(0x10) == 0x55)
                    return DerailWatch::Note{ Landing::Brk, 0x808000, { 0x300 } };
                return std::nullopt;
            };
            CHECK(f.decided(hooks).kind == AheadResult::Kept);
            CHECK(begins > 0);
            CHECK(begins == ends);
        });
    }

    TEST_CASE("off, or with the engine off, it never runs")
    {
        both([](Backend b) {
            Fixture f(live_rom_rule(0x10, 0x10, kPoison, kPoison), 1, b);
            f.ahead.set_config({ .frames = 0 });
            f.step();
            CHECK(f.step().kind == AheadResult::Nothing);
            CHECK(f.game.halted); // untested, the poison went in
            Fixture g(live_rom_rule(0x10, 0x10, kPoison, kPoison), 1, b);
            g.engine.set_active(false);
            CHECK(g.ahead.before_frame(g.engine, g.rom, g.game, g.flags).kind == AheadResult::Nothing);
        });
    }

    TEST_CASE("a rule that says Never lands at once, untested, beside one that is tested")
    {
        both([](Backend b) {
            Rule never = live_rom_rule(0x20, 0x20, 0x42, 0x42);
            never.test_first = false;
            Fixture f(live_rom_rule(0x10, 0x10, kPoison, kPoison), 1, b);
            f.engine.add_rule(never);
            f.step();
            f.step(); // both fire
            CHECK(f.byte(0x20) == 0x42);
            CHECK(f.byte(0x10) == 0);
            auto out = f.decided();
            CHECK(out.kind == AheadResult::Skipped);
            CHECK(out.skipped == std::vector<uint32_t>{ 0x10 });
            CHECK_FALSE(f.game.halted);
        });
    }

    TEST_CASE("a recipe that turns testing off still tests a rule that says Always")
    {
        both([](Backend b) {
            Rule always = live_rom_rule(0x20, 0x20, kPoison, kPoison);
            always.test_first = true;
            Fixture f(live_rom_rule(0x10, 0x10, 0x42, 0x42), 1, b);
            f.engine.add_rule(always);
            f.game.runs = { 0x10, 0x20 };
            f.ahead.set_config({ .frames = 30, .tries = 3, .by_default = false });
            f.step();
            f.step();
            CHECK(f.byte(0x10) == 0x42);
            auto out = f.decided();
            CHECK(out.skipped == std::vector<uint32_t>{ 0x20 });
            CHECK_FALSE(f.game.halted);
        });
    }

    TEST_CASE("what is tested: the switch beats the rule, the rule beats the recipe")
    {
        Recipe r;
        r.rules.push_back(live_rom_rule(0, 0xFF, 0, 1));
        auto &rule = r.rules[0];
        CHECK(ahead_config(r).frames == 60);
        CHECK(ahead_config(r).tests(rule));
        CHECK_FALSE(ahead_config(r, false).tests(rule));
        r.test_first = 1.5;
        CHECK(ahead_config(r).frames == 90);
        r.test_first = 0;
        CHECK_FALSE(ahead_config(r).tests_any(r));
        rule.test_first = true;
        CHECK(ahead_config(r).tests_any(r));
        CHECK(ahead_config(r).frames == 60);
        CHECK_FALSE(ahead_config(r, false).tests_any(r));
        r.test_first.reset();
        rule.test_first = false;
        CHECK_FALSE(ahead_config(r).tests_any(r));
        rule.test_first = true;
        rule.enabled = false;
        CHECK_FALSE(ahead_config(r).tests_any(r));
        rule.enabled = true;
        rule.when = { .type = TriggerType::AtLoad };
        CHECK_FALSE(ahead_config(r).tests_any(r));
        rule = Rule{};
        CHECK_FALSE(ahead_config(r).tests_any(r)); // not the ROM
    }

    TEST_CASE("the look-ahead changes live, without restarting the run, and says nothing when it's the usual")
    {
        Fixture f(live_rom_rule(0x10, 0x10, 0x42, 0x42), 1, Backend::Spread);
        f.game.runs = {};
        f.engine.set_test_first(1.5);
        CHECK(f.engine.recipe().test_first == 1.5);
        CHECK(ahead_config(f.engine.recipe()).frames == 90);
        auto edits = f.engine.edits();
        f.step();
        f.engine.set_test_first(0.5);
        CHECK(f.engine.edits() == edits);
        CHECK(f.engine.current_frame() == 1);
        f.ahead.set_config(ahead_config(f.engine.recipe()));
        int waited = 0;
        while (f.byte(0x10) != 0x42 && waited < 100)
            f.step(), waited++;
        CHECK(waited == 11); // one frame fires it, ten steps of 3 test it, and it lands on the last one's frame
        f.engine.set_test_first(kTestFirstSeconds);
        CHECK_FALSE(f.engine.recipe().test_first);
        f.engine.set_test_first(99);
        CHECK(f.engine.recipe().test_first == 30.0);
    }

    TEST_CASE("a run stops early once every written byte was used and held up a while")
    {
        both([](Backend b) {
            for (bool run : { true, false })
            {
                Fixture f(live_rom_rule(0x10, 0x10, 0x42, 0x42), 1, b);
                f.ahead.set_config({ .frames = 30, .tries = 3, .settle_frames = 5 });
                if (!run)
                    f.game.runs = {};
                auto out = f.decided();
                CHECK(out.kind == AheadResult::Kept);
                CHECK(f.game.unseen_frames == (run ? 6 : 30)); // used in frame 1, held up through 6
                CHECK(out.untried.size() == (run ? 0 : 1));
            }
        });
    }
}
