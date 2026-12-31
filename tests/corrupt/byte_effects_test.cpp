#include "doctest/doctest.h"

#include "corrupt/byte_effects.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"
#include "fake_memory.h"

#include <cstring>
#include <set>

using namespace corrupt;

namespace
{
constexpr uint32_t kSize = 0x400;

// A game with its memory in the state. Each frame it reads 0x10 to 0x2F, draws a line for each byte of
// 0x10 to 0x17 as bright as its value, 0x18 covers the picture unless it is 0, 0x19 plays a note when it isn't 0,
// 0x1A stops the picture, 0x1B crashes it, 0x100 is read from frame 45 on (and drawn), 0x200 is written before it's read.
struct Toy : CoreAccess
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(kSize, 0);
    int frame = 0;
    uint32_t reboots = 0;
    std::span<uint32_t> counts;
    std::vector<Note> notes;
    bool unseen = false;
    std::vector<uint8_t> save_state() override
    {
        std::vector<uint8_t> out(ram);
        out.resize(kSize + sizeof frame);
        std::memcpy(&out[kSize], &frame, sizeof frame);
        return out;
    }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        std::copy_n(s.begin(), kSize, ram.begin());
        std::memcpy(&frame, &s[kSize], sizeof frame);
        return true;
    }
    bool count_ram_reads(std::span<uint32_t> c) override
    {
        counts = c;
        return true;
    }
    uint8_t read(uint32_t o)
    {
        if (!counts.empty())
            counts[o]++;
        return ram[o];
    }
    void begin_unseen() override { unseen = true; }
    void end_unseen() override { unseen = false; }
    void run_unseen_frame(bool) override
    {
        for (uint32_t o = 0x10; o < 0x30; o++)
            read(o);
        frame += !ram[0x1A];
        reboots += ram[0x1B] != 0;
        if (ram[0x19] && frame % 8 == 0)
            notes.push_back({ 1, 1 });
        if (frame >= 45)
            read(0x100);
        ram[0x200] = 7;
        read(0x200);
    }
    std::vector<Note> notes_waiting() override { return notes; }
    void set_notes_waiting(std::vector<Note> n) override { notes = std::move(n); }
    FrameSignals sample() override
    {
        FrameSignals f;
        f.reboots = reboots;
        uint64_t h = uint64_t(frame) + 1;
        for (uint32_t o = 0x10; o < 0x19; o++)
            h = h * 31 + ram[o];
        f.picture_hash = h * 31 + (frame >= 45 ? ram[0x100] : 0);
        return f;
    }
    bool picture(Picture &out, bool) override
    {
        out.w = out.h = 64;
        out.rgb.assign(64 * 64 * 3, ram[0x18] ? 200 : 0);
        for (int l = 0; l < 8; l++)
            std::memset(&out.rgb[size_t(l) * 64 * 3], ram[size_t(0x10 + l)] ? 255 : 0, 64 * 3);
        std::memset(&out.rgb[40 * 64 * 3], frame >= 45 && ram[0x100] ? 255 : 0, 64 * 3);
        return true;
    }
};

std::vector<ByteEffect> all(Toy &toy, uint32_t slice, size_t together, uint32_t first = 0, uint32_t last = kSize - 1, size_t *of = nullptr, size_t *tries = nullptr)
{
    ByteProbe probe;
    probe.together = together;
    std::vector<uint8_t> rom(0x100, 0xEA);
    std::vector<ByteEffect> out;
    REQUIRE(probe.start(toy, toy.ram, rom, first, last));
    auto ram = toy.ram;
    int frame = toy.frame, steps = 0;
    while (!probe.step(toy, rom, {}, slice, out))
    {
        REQUIRE(++steps < 100000);
        CHECK(toy.ram == ram);
        CHECK(toy.frame == frame);
        CHECK(probe.settled() <= probe.of());
    }
    CHECK(toy.ram == ram);
    CHECK_FALSE(toy.unseen);
    CHECK(probe.settled() == probe.of());
    if (of)
        *of = probe.of();
    if (tries)
        *tries = probe.tries();
    return out;
}
} // namespace

TEST_SUITE("what the memory does (#114)")
{
    TEST_CASE("each byte the game reads gets its answer, alone or many at a time")
    {
        for (size_t together : { size_t(1), size_t(16) })
            for (uint32_t slice : { 1000000u, 37u })
            {
                CAPTURE(together);
                Toy toy;
                size_t of = 0, tries = 0;
                auto e = all(toy, slice, together, 0, kSize - 1, &of, &tries);
                REQUIRE(e.size() == kSize);
                CHECK(of == 34); // 0x10 to 0x2F, 0x100, 0x200
                for (uint32_t o = 0x10; o < 0x18; o++)
                    CHECK(e[o].does == ByteDoes::Shows);
                CHECK(e[0x10].worth_it());
                CHECK(e[0x10].apart == 4); // one line of 64
                CHECK(e[0x18].does == ByteDoes::Shows);
                CHECK_FALSE(e[0x18].worth_it()); // nothing is left of the picture
                CHECK(e[0x19].does == ByteDoes::Sound);
                CHECK(e[0x19].worth_it());
                CHECK(e[0x1A].does == ByteDoes::Stops);
                CHECK(e[0x1B].does == ByteDoes::Crashes);
                CHECK_FALSE(e[0x1B].worth_it());
                for (uint32_t o = 0x1C; o < 0x30; o++)
                    CHECK(e[o].does == ByteDoes::Nothing);
                CHECK(e[0x100].does == ByteDoes::Shows); // changed just before it's read, 40 frames in
                CHECK(e[0x200].does == ByteDoes::Nothing);
                CHECK(e[0x0F].does == ByteDoes::Unknown); // never read
                CHECK((together == 1) == (tries == 34));
            }
    }
    TEST_CASE("only the bytes asked for")
    {
        Toy toy;
        size_t of = 0;
        auto e = all(toy, 1000, 16, 0x12, 0x13, &of);
        CHECK(of == 2);
        CHECK(e[0x12].does == ByteDoes::Shows);
        CHECK(e[0x14].does == ByteDoes::Unknown);
        all(toy, 1000, 16, 0x300, 0x3FF, &of);
        CHECK(of == 0);
    }
    TEST_CASE("the bits it's flipped by are never none")
    {
        for (uint32_t o = 0; o < 0x20000; o++)
            if (!byte_flip(o))
                FAIL("0 at " << o);
    }
    TEST_CASE("a rule picks only bytes that show, once some are known; with kinds, both must fit")
    {
        FakeMemory mem;
        mem.of(Target::WRAM).assign(kSize, 0);
        std::vector<uint8_t> shows, kinds(kSize, uint8_t(RamKind::Still));
        kinds[0x101] = uint8_t(RamKind::Smooth);
        Engine engine;
        engine.set_ram_showing([&] { return shows; });
        engine.set_ram_kinds([&] { return kinds; });
        Rule r = default_rule();
        r.range = { Target::WRAM, 0x100, 0x1FF };
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        r.count = 4;
        r.showing = true;
        Recipe recipe;
        recipe.rules = { r };
        r.behaviour = kind_bit(RamKind::Smooth);
        auto hit = [&](Recipe &with, int frames) {
            engine.set_recipe(with);
            engine.set_active(true);
            while (frames--)
                engine.on_frame(mem);
            std::set<uint32_t> at;
            for (auto &e : engine.event_log())
                at.insert(e.write.offset);
            return at;
        };
        CHECK(hit(recipe, 10).empty());
        shows.assign(kSize, 0);
        shows[0x101] = shows[0x180] = shows[0x300] = 1; // the last is outside its place
        CHECK(hit(recipe, 100) == std::set<uint32_t>{ 0x101, 0x180 });
        CHECK(engine.aimed_count(0) == 2);
        recipe.rules = { r };
        CHECK(hit(recipe, 100) == std::set<uint32_t>{ 0x101 });
    }
    TEST_CASE("in the recipe file, in words, and only for work RAM")
    {
        Recipe recipe;
        recipe.name = "x";
        recipe.rules = { default_rule() };
        CHECK(write_recipe(recipe).find("showing") == std::string::npos);
        recipe.rules[0].showing = true;
        auto back = parse_recipe(write_recipe(recipe), Regions{});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].showing);
        CHECK(describe_rule(recipe.rules[0]).find("only bytes that show") != std::string::npos);
        CHECK_FALSE(parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x0","0xFF"],
            "op":{"type":"random"},"when":{"every_frames":1},"showing":"yes"}]})", Regions{}).recipe);
        FakeMemory mem;
        CHECK_FALSE(validate_rule(recipe.rules[0], mem));
        recipe.rules[0].range.target = Target::VRAM;
        CHECK(validate_rule(recipe.rules[0], mem));
    }
}
