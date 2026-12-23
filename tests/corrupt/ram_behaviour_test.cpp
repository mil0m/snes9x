#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/ram_behaviour.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"

#include <set>

using namespace corrupt;

namespace
{
constexpr size_t kSize = 0x20000;

// A game that uses each byte its own way.
struct Game
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(kSize, 7);
    RamBehaviour watch;
    uint32_t t = 0;
    void play(int frames)
    {
        while (frames--)
        {
            t++;
            ram[0x10] = uint8_t(t);                               // a frame counter, over the top too
            ram[0x11] = uint8_t(ram[0x11] - (t % 60 == 0));       // seconds left
            ram[0x20] = (t / 40) & 1 ? 0x80 : 0x03;               // a flag, far apart
            ram[0x21] = t > 100 ? 1 : 0;                          // switched once
            ram[0x30] = uint8_t(100 + (t % 32 < 16 ? t % 16 * 3 : 45 - t % 16 * 3)); // moves back and forth
            ram[0x40] = uint8_t(t * 7919 >> 3);                   // all over the place
            ram[0x41] = uint8_t(t / 200 * 50);                    // now and then, somewhere else
            watch.look(ram);
            watch.wrote(ram);
        }
    }
    RamKind kind(uint32_t at) { return RamKind(watch.kinds().at(at)); }
};

Rule aimed_rule(RamKindSet kinds, uint32_t first = 0, uint32_t last = 0xFFF)
{
    Rule r;
    r.name = "aimed";
    r.range = { Target::WRAM, first, last };
    r.op.type = OpType::Random;
    r.op.min = 1;
    r.op.max = 255;
    r.when.type = TriggerType::EveryFrames;
    r.when.every = 1;
    r.count = 2;
    r.behaviour = kinds;
    return r;
}
} // namespace

TEST_SUITE("RAM by behaviour (#96)")
{
    TEST_CASE("each byte is of one kind, by what the game does with it")
    {
        Game g;
        g.play(200);
        CHECK_FALSE(g.watch.ready());
        CHECK(g.watch.kinds().empty());
        g.play(500);
        REQUIRE(g.watch.ready());
        CHECK(g.kind(0x00) == RamKind::Still);
        CHECK(g.kind(0x10) == RamKind::Counter);
        CHECK(g.kind(0x11) == RamKind::Counter);
        CHECK(g.kind(0x20) == RamKind::Flag);
        CHECK(g.kind(0x30) == RamKind::Smooth);
        CHECK(g.kind(0x40) == RamKind::Jumpy);
        CHECK(g.kind(0x41) == RamKind::Jumpy);
        CHECK(g.kind(0x21) == RamKind::Still); // it was switched too long ago
    }

    TEST_CASE("what corruption writes isn't the game's doing, and a loaded state isn't either")
    {
        Game g;
        g.play(1);
        for (int i = 0; i < 700; i++)
        {
            g.watch.look(g.ram);
            g.ram[0x500] = uint8_t(i * 37); // a rule, between the look and the note
            g.watch.wrote(g.ram);
        }
        CHECK(g.kind(0x500) == RamKind::Still);
        std::fill(g.ram.begin() + 0x600, g.ram.begin() + 0x700, 0x99); // a state is loaded
        g.watch.skip();
        g.watch.look(g.ram);
        g.watch.wrote(g.ram);
        CHECK(g.kind(0x600) == RamKind::Still);
        g.watch.forget();
        CHECK_FALSE(g.watch.ready());
    }

    TEST_CASE("a rule picks only bytes of its kinds, inside its place, and takes the list again every 5 s")
    {
        FakeMemory mem;
        mem.of(Target::WRAM).assign(kSize, 0);
        std::vector<uint8_t> kinds(kSize, uint8_t(RamKind::Still));
        for (uint32_t o : { 0x100, 0x101, 0x102, 0x1500 })
            kinds[o] = uint8_t(RamKind::Smooth);
        kinds[0x200] = uint8_t(RamKind::Counter);
        int asked = 0;
        bool known = false;
        Engine engine;
        engine.set_ram_kinds([&] {
            asked++;
            return known ? kinds : std::vector<uint8_t>{};
        });
        Recipe recipe;
        recipe.rules = { aimed_rule(kind_bit(RamKind::Smooth) | kind_bit(RamKind::Counter)) };
        engine.set_recipe(recipe);
        engine.set_active(true);
        auto hit = [&](int frames) {
            uint64_t from = engine.current_frame();
            while (frames--)
                engine.on_frame(mem);
            std::set<uint32_t> at;
            for (auto &e : engine.event_log())
                if (e.frame > from)
                    at.insert(e.write.offset);
            return at;
        };
        CHECK(hit(10).empty()); // nothing known yet
        known = true;
        CHECK(hit(200) == std::set<uint32_t>{ 0x100, 0x101, 0x102, 0x200 });
        CHECK(engine.aimed_count(0) == 4);
        int before = asked;
        kinds.assign(kSize, uint8_t(RamKind::Still));
        kinds[0x300] = uint8_t(RamKind::Smooth);
        hit(100); // over frame 300
        CHECK(asked == before + 1);
        CHECK(hit(100) == std::set<uint32_t>{ 0x300 });
    }

    TEST_CASE("sticky picks stay when the kinds change")
    {
        FakeMemory mem;
        mem.of(Target::WRAM).assign(kSize, 0);
        std::vector<uint8_t> kinds(kSize, uint8_t(RamKind::Still));
        kinds[0x100] = uint8_t(RamKind::Jumpy);
        Engine engine;
        engine.set_ram_kinds([&] { return kinds; });
        Recipe recipe;
        recipe.rules = { aimed_rule(kind_bit(RamKind::Jumpy)) };
        recipe.rules[0].pick = Pick::Sticky;
        recipe.rules[0].count = 1;
        engine.set_recipe(recipe);
        engine.set_active(true);
        for (int i = 0; i < 20; i++)
            engine.on_frame(mem);
        std::swap(kinds[0x100], kinds[0x180]);
        for (int i = 0; i < 400; i++)
            engine.on_frame(mem);
        REQUIRE_FALSE(engine.event_log().empty());
        for (auto &e : engine.event_log())
            CHECK(e.write.offset == 0x100);
    }

    TEST_CASE("in the recipe file, in words, and only where it means something")
    {
        Recipe recipe;
        recipe.name = "aimed";
        recipe.rules = { aimed_rule(kind_bit(RamKind::Smooth) | kind_bit(RamKind::Flag)) };
        auto text = write_recipe(recipe);
        CHECK(text.find("\"behaviour\"") != std::string::npos);
        auto back = parse_recipe(text, Regions{});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].behaviour == recipe.rules[0].behaviour);
        CHECK(describe_rule(recipe.rules[0]).find("only flag or smooth bytes") != std::string::npos);
        for (auto bad : { "[\"wobbly\"]", "\"smooth\"", "[]", "[3]" })
        {
            auto r = parse_recipe(std::string(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x0","0xFF"],
                "op":{"type":"random"},"when":{"every_frames":1},"behaviour":)") + bad + "}]}", Regions{});
            CHECK_FALSE(r.recipe);
        }
        FakeMemory mem;
        CHECK_FALSE(validate_rule(recipe.rules[0], mem));
        auto vram = recipe.rules[0];
        vram.range.target = Target::VRAM;
        CHECK(validate_rule(vram, mem));
        auto area = recipe.rules[0];
        area.op.type = OpType::Flip;
        CHECK(validate_rule(area, mem));
    }
}
