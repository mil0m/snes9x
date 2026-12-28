#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/rule_trial.h"

using namespace corrupt;

namespace
{
struct Playing
{
    FakeMemory mem;
    RomKeeper rom{ mem };
    Engine engine;
    RuleTrial trial;
    Playing()
    {
        mem.of(Target::ROM).assign(0x1000, 0x11);
        mem.of(Target::WRAM).assign(0x1000, 0x22);
        rom.game_loaded({ { Target::ROM, 0x0, 0x7F } });
        rom.set_clock([this] { return engine.current_frame(); });
        engine.set_locked(rom.locked_mask());
        engine.set_recipe({});
    }
    size_t changed(Target t, uint8_t was)
    {
        size_t n = 0;
        for (auto b : mem.of(t))
            n += b != was;
        return n;
    }
};

Rule flips(Target t, uint32_t count = 0x20)
{
    Rule r;
    r.name = "tried";
    r.range = { t, 0, 0xFF };
    r.op.type = OpType::Bitflip;
    r.op.mask = 0xFF;
    r.count = count;
    r.when.type = TriggerType::Hotkey; // a try doesn't wait for it
    r.when.hotkey = 3;
    return r;
}
} // namespace

TEST_SUITE("trying a rule (UX-28)")
{
    TEST_CASE("one firing, whatever its When, with the run left alone")
    {
        Playing p;
        Rule r = flips(Target::WRAM);
        r.enabled = false;
        size_t n = p.trial.fire(p.engine, p.rom, r);
        CHECK(n > 0);
        CHECK(p.changed(Target::WRAM, 0x22) == n);
        CHECK_FALSE(p.engine.active());
        CHECK(p.engine.recipe().rules.empty());
        CHECK(p.engine.event_log().empty());
        p.trial.put_back(p.rom);
        CHECK(p.changed(Target::WRAM, 0x22) == 0);
        CHECK_FALSE(p.trial.any());
    }

    TEST_CASE("a run that is on goes on exactly as it would have")
    {
        Playing a, b;
        for (auto p : { &a, &b })
        {
            Recipe recipe;
            Rule r = flips(Target::WRAM);
            r.when = {};
            r.when.type = TriggerType::EveryFrames;
            r.when.every = 1;
            r.range = { Target::WRAM, 0x800, 0xFFF };
            recipe.rules = { r };
            p->engine.set_recipe(recipe);
            p->engine.set_active(true);
        }
        for (int i = 0; i < 20; i++)
        {
            a.engine.on_frame(a.rom);
            b.engine.on_frame(b.rom);
            if (i == 5)
                b.trial.fire(b.engine, b.rom, flips(Target::WRAM));
            if (i == 9)
                b.trial.put_back(b.rom);
        }
        CHECK(a.mem.of(Target::WRAM) == b.mem.of(Target::WRAM));
        CHECK(a.engine.event_log().size() == b.engine.event_log().size());
    }

    TEST_CASE("the next try puts the last one back first, and rolls other dice")
    {
        Playing p;
        size_t first = p.trial.fire(p.engine, p.rom, flips(Target::WRAM));
        auto after_first = p.mem.of(Target::WRAM);
        size_t second = p.trial.fire(p.engine, p.rom, flips(Target::WRAM));
        CHECK(first > 0);
        CHECK(p.changed(Target::WRAM, 0x22) == second);
        CHECK(p.mem.of(Target::WRAM) != after_first);
    }

    TEST_CASE("what the game changed since is the game's")
    {
        Playing p;
        p.trial.fire(p.engine, p.rom, flips(Target::WRAM));
        uint32_t at = 0;
        while (p.mem.of(Target::WRAM)[at] == 0x22)
            at++;
        p.mem.of(Target::WRAM)[at] = 0x77;
        p.trial.put_back(p.rom);
        CHECK(p.mem.of(Target::WRAM)[at] == 0x77);
        CHECK(p.changed(Target::WRAM, 0x22) == 1);
    }

    TEST_CASE("the ROM: locked bytes stay, and no rollback brings a try back")
    {
        Playing p;
        size_t n = p.trial.fire(p.engine, p.rom, flips(Target::ROM));
        CHECK(n > 0);
        CHECK(p.rom.changed() == n);
        for (uint32_t i = 0; i < 0x80; i++)
            CHECK(p.mem.of(Target::ROM)[i] == 0x11);
        p.trial.put_back(p.rom);
        CHECK(p.rom.changed() == 0);
        p.rom.revert_after(0);
        CHECK(p.rom.changed() == 0);
    }

    TEST_CASE("a crash: the state is back, so only the ROM's bytes are put back")
    {
        Playing p;
        p.trial.fire(p.engine, p.rom, flips(Target::ROM));
        p.trial.state_restored(p.rom);
        CHECK(p.rom.changed() == 0);
        p.trial.fire(p.engine, p.rom, flips(Target::WRAM));
        auto restored = p.mem.of(Target::WRAM); // as if a state had just been loaded
        p.trial.state_restored(p.rom);
        CHECK(p.mem.of(Target::WRAM) == restored);
        CHECK_FALSE(p.trial.any());
    }

    TEST_CASE("a try of more bytes than the engine's log holds goes back whole")
    {
        Playing p;
        p.mem.of(Target::WRAM).assign(0x20000, 0x22);
        Rule r = flips(Target::WRAM, 60000);
        r.range = { Target::WRAM, 0, 0x1FFFF };
        CHECK(p.trial.fire(p.engine, p.rom, r) > Engine::kEventLogLimit);
        p.trial.put_back(p.rom);
        CHECK(p.changed(Target::WRAM, 0x22) == 0);
    }

    TEST_CASE("strength 0 changes nothing, and a time echo can't be tried")
    {
        Playing p;
        Rule r = flips(Target::WRAM);
        r.intensity = 0;
        CHECK(p.trial.fire(p.engine, p.rom, r) == 0);
        Rule echo = flips(Target::WRAM);
        echo.op.type = OpType::Echo;
        CHECK_FALSE(can_try(echo));
        CHECK(p.trial.fire(p.engine, p.rom, echo) == 0);
        CHECK(p.changed(Target::WRAM, 0x22) == 0);
    }
}
