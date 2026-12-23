#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/crash_map.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"

using namespace corrupt;

namespace
{

Rule echo_rule(uint32_t ago, uint32_t every, AddressRange range = { Target::WRAM, 0x100, 0x10F })
{
    Rule r;
    r.range = range;
    r.op.type = OpType::Echo;
    r.op.frames_ago = ago;
    r.when.type = TriggerType::EveryFrames;
    r.when.every = every;
    return r;
}

Recipe recipe_of(std::vector<Rule> rules)
{
    Recipe r;
    r.name = "echo";
    r.rules = std::move(rules);
    return r;
}

// A game that writes its frame number into every byte of 0x100..0x10F, then runs the engine.
struct Game
{
    FakeMemory mem;
    Engine engine;
    int now = 0;
    explicit Game(Recipe r)
    {
        engine.set_recipe(std::move(r));
        engine.set_active(true);
    }
    uint8_t frame(bool plays = true)
    {
        now++;
        if (plays)
            for (uint32_t i = 0x100; i <= 0x10F; i++)
                mem.of(Target::WRAM)[i] = uint8_t(now);
        engine.on_frame(mem);
        return mem.of(Target::WRAM)[0x105];
    }
};

} // namespace

TEST_SUITE("time echo (#94)")
{
    TEST_CASE("a place goes back to what it held that many frames ago, once the run is old enough")
    {
        Game g(recipe_of({ echo_rule(3, 1) }));
        CHECK(g.frame() == 1);
        CHECK(g.frame() == 2);
        CHECK(g.frame() == 3); // nothing from three frames ago yet
        CHECK(g.frame() == 1);
        CHECK(g.frame() == 2); // a game that rewrites it every frame is shown three frames late
        CHECK(g.frame() == 3);
        CHECK(g.mem.of(Target::WRAM)[0x0FF] == 0); // only the place
        CHECK(g.mem.of(Target::WRAM)[0x110] == 0);
        REQUIRE(!g.engine.event_log().empty());
        CHECK(g.engine.event_log().front().frame == 4);
        CHECK(g.engine.event_log().front().write.old_value == 4);
        CHECK(g.engine.event_log().front().write.new_value == 1);
    }

    TEST_CASE("an echo that keeps firing feeds on what it left")
    {
        Game g(recipe_of({ echo_rule(2, 2) }));
        // The game only adds one a frame to what is there.
        auto step = [&] {
            for (uint32_t i = 0x100; i <= 0x10F; i++)
                g.mem.of(Target::WRAM)[i]++;
            g.engine.on_frame(g.mem);
            return int(g.mem.of(Target::WRAM)[0x105]);
        };
        std::vector<int> seen;
        for (int i = 0; i < 8; i++)
            seen.push_back(step());
        // Frame 4 goes back to frame 2 as it started (2); 6 to 4 as it started, before its echo (4).
        CHECK(seen == std::vector<int>{ 1, 2, 3, 2, 3, 4, 5, 4 });
    }

    TEST_CASE("switched off it still remembers, so switching it on works at once")
    {
        Rule r = echo_rule(5, 1);
        r.enabled = false;
        Game g(recipe_of({ r }));
        for (int i = 0; i < 10; i++)
            g.frame();
        g.engine.set_rule_enabled(0, true);
        CHECK(g.frame() == 6);
    }

    TEST_CASE("a rollback brings its memory back, and it plays on as before")
    {
        Game g(recipe_of({ echo_rule(4, 1) }));
        for (int i = 0; i < 8; i++)
            g.frame();
        auto snap = g.engine.snapshot();
        std::vector<int> first, again;
        for (int i = 0; i < 6; i++)
            first.push_back(g.frame());
        g.engine.restore(snap);
        g.now = 8;
        for (int i = 0; i < 6; i++)
            again.push_back(g.frame());
        CHECK(first == again);
    }

    TEST_CASE("a rectangle, a shape and bits keep to themselves")
    {
        Rule rect = echo_rule(1, 1);
        set_rect(rect, Target::WRAM, 0x100, { 8, 2, 2 }); // 0x100, 0x101, 0x108, 0x109
        Game g(recipe_of({ rect }));
        g.frame();
        g.frame();
        CHECK(g.mem.of(Target::WRAM)[0x101] == 1);
        CHECK(g.mem.of(Target::WRAM)[0x102] == 2);
        CHECK(g.mem.of(Target::WRAM)[0x109] == 1);

        Rule shape = echo_rule(1, 1);
        set_shape(shape, Target::WRAM, Shape::of_offsets({ 0x100, 0x103 }, 8));
        Game h(recipe_of({ shape }));
        h.frame();
        h.frame();
        CHECK(h.mem.of(Target::WRAM)[0x100] == 1);
        CHECK(h.mem.of(Target::WRAM)[0x101] == 2);
        CHECK(h.mem.of(Target::WRAM)[0x103] == 1);

        Rule bit = echo_rule(1, 1);
        bit.bits = 0x01;
        Game b(recipe_of({ bit }));
        b.frame();                // 1
        CHECK(b.frame() == 0x03); // 2, with frame 1's lowest bit
    }

    TEST_CASE("bytes it must not touch are left alone")
    {
        Game g(recipe_of({ echo_rule(1, 1) }));
        HotMask locked;
        locked.add(Target::WRAM, 0x105);
        g.engine.set_locked(locked);
        g.frame();
        CHECK(g.frame() == 2);
        CHECK(g.mem.of(Target::WRAM)[0x106] == 1);
    }

    TEST_CASE("only the pages that changed are kept, and copies share them")
    {
        FakeMemory mem;
        EchoLog log;
        AddressRange all{ Target::WRAM, 0, 0x1FFFF };
        for (uint64_t f = 1; f <= 100; f++)
        {
            mem.of(Target::WRAM)[0x1234] = uint8_t(f);
            log.observe(mem, all, f, 60);
        }
        CHECK(log.frames() == 61); // now, and the 60 before it
        CHECK(log.pages() == 511 + 61);
        CHECK(log.at(40, 0x1234) == uint8_t(40));
        CHECK_FALSE(log.has(39));
        CHECK_FALSE(log.has(101));
        auto copy = log;
        CHECK(copy.at(99, 0x1234) == uint8_t(99));
        log.observe(mem, all, 200, 60); // a gap: another timeline
        CHECK(log.frames() == 1);
        CHECK(copy.frames() == 61);
    }

    TEST_CASE("a place whose last page is short, and one that ends with the memory")
    {
        FakeMemory mem;
        EchoLog log;
        AddressRange end{ Target::OAM, 0x1F0, 0x21F }; // 48 bytes, to the end
        mem.of(Target::OAM)[0x21F] = 9;
        log.observe(mem, end, 1, 5);
        CHECK(log.at(1, 0x21F) == uint8_t(9));
        CHECK_FALSE(log.at(1, 0x220));
        CHECK_FALSE(log.at(1, 0x1EF));
    }

    TEST_CASE("the recipe file holds it, and says what it can't do")
    {
        FakeMemory mem;
        Recipe r = recipe_of({ echo_rule(90, 30) });
        auto back = parse_recipe(write_recipe(r), Regions{});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].op.type == OpType::Echo);
        CHECK(back.recipe->rules[0].op.frames_ago == 90);
        CHECK(describe_op(r.rules[0]) == "back to 1.5 s ago");

        CHECK_FALSE(validate_rule(r.rules[0], mem));
        Rule rom = echo_rule(60, 1, { Target::ROM, 0, 10 });
        REQUIRE(validate_rule(rom, mem));
        CHECK(validate_rule(rom, mem)->find("rom") != std::string::npos);
        CHECK(validate_rule(echo_rule(60, 1, { Target::PICTURE, 0, 10 }), mem));
        CHECK(validate_rule(echo_rule(0, 1), mem));
        CHECK(validate_rule(echo_rule(601, 1), mem));
        Rule load = echo_rule(60, 1);
        load.when = {};
        load.when.type = TriggerType::AtLoad;
        CHECK(validate_rule(load, mem));
    }
}
