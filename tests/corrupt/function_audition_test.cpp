#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/calls.h"
#include "corrupt/function_audition.h"

using namespace corrupt;

namespace
{
constexpr uint32_t kFirst = 0x200, kSecond = 0x300;
constexpr uint8_t kClean = 0xE6;

struct Playing
{
    FakeMemory mem;
    RomKeeper rom{ mem };
    Engine engine;
    FunctionAudition audition;
    Playing()
    {
        mem.of(Target::ROM).assign(0x1000, kClean);
        rom.game_loaded({ { Target::ROM, 0x800, 0x8FF } });
        rom.set_clock([this] { return engine.current_frame(); });
        engine.set_recipe({});
        engine.set_active(true);
    }
    void frames(int n)
    {
        while (n--)
            engine.on_frame(rom);
    }
    uint8_t at(uint32_t o) { return mem.of(Target::ROM)[o]; }
};
} // namespace

TEST_SUITE("function audition (#95)")
{
    TEST_CASE("off from the next frame, back at once, one at a time")
    {
        Playing p;
        CHECK(p.audition.hold(p.engine, p.rom, kFirst, kRts).empty());
        CHECK(p.at(kFirst) == kClean);
        p.frames(1);
        CHECK(p.at(kFirst) == kRts);
        CHECK(p.audition.hold(p.engine, p.rom, kFirst, kRts).empty()); // the same one: nothing new
        CHECK(p.engine.pending_flips().empty());
        CHECK(p.audition.hold(p.engine, p.rom, kSecond, kRtl).empty());
        CHECK(p.at(kFirst) == kClean);
        p.frames(1);
        CHECK(p.at(kSecond) == kRtl);
        CHECK(p.audition.entry() == kSecond);
        p.audition.end(p.engine, p.rom);
        CHECK(p.at(kSecond) == kClean);
        CHECK(p.rom.changed() == 0);
        CHECK_FALSE(p.audition.entry());
    }

    TEST_CASE("a rollback to a moment it was held at doesn't turn it off again")
    {
        Playing p;
        p.audition.hold(p.engine, p.rom, kFirst, kRts);
        p.frames(10); // a checkpoint at frame 10 would hold it off
        p.audition.end(p.engine, p.rom);
        p.frames(10);
        p.rom.revert_after(10);
        CHECK(p.at(kFirst) == kClean);
        p.rom.revert_after(0);
        CHECK(p.at(kFirst) == kClean);
    }

    TEST_CASE("let go before the next frame (a paused game): it never happened")
    {
        Playing p;
        p.audition.hold(p.engine, p.rom, kFirst, kRts);
        p.audition.end(p.engine, p.rom);
        p.frames(2);
        CHECK(p.at(kFirst) == kClean);
    }

    TEST_CASE("one that was off stays off, and one something else changed since is left alone")
    {
        Playing p;
        p.engine.flip_function(kFirst, kRts, kClean);
        CHECK(p.audition.hold(p.engine, p.rom, kFirst, kRts) == "it's off already"); // still queued
        p.frames(1);
        CHECK(p.audition.hold(p.engine, p.rom, kFirst, kRts) == "it's off already");
        p.audition.end(p.engine, p.rom);
        CHECK(p.at(kFirst) == kRts);

        CHECK(p.audition.hold(p.engine, p.rom, kSecond, kRts).empty());
        p.frames(1);
        p.rom.write(Target::ROM, kSecond, 0x12); // a rule
        p.audition.end(p.engine, p.rom);
        CHECK(p.at(kSecond) == 0x12);
    }

    TEST_CASE("what can't be held, and letting go after the run has ended")
    {
        Playing p;
        CHECK_FALSE(p.audition.hold(p.engine, p.rom, kFirst, 0).empty());      // called both ways
        CHECK_FALSE(p.audition.hold(p.engine, p.rom, 0x810, kRts).empty());    // locked
        CHECK_FALSE(p.audition.hold(p.engine, p.rom, 0x99999, kRts).empty());  // outside
        CHECK_FALSE(p.audition.hold(p.engine, p.rom, kFirst, kClean).empty()); // only returns
        CHECK_FALSE(p.audition.entry());
        p.audition.hold(p.engine, p.rom, kFirst, kRts);
        p.frames(1);
        p.engine.set_active(false);
        p.audition.end(p.engine, p.rom);
        CHECK(p.at(kFirst) == kClean);
    }
}
