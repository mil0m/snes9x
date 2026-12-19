#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/revert_log.h"

using namespace corrupt;

// The extent of what a rule changed (UX-21): each byte once, with its value from before the
// rule first changed it, under the firing that changed it last; put back newest first.

namespace
{

// A firing: writes `value` at each offset of WRAM, recording what was there.
std::vector<WriteEvent> fire(FakeMemory &mem, std::initializer_list<uint32_t> offsets, uint8_t value)
{
    std::vector<WriteEvent> events;
    for (auto o : offsets)
    {
        events.push_back({ Target::WRAM, o, mem.of(Target::WRAM)[o], value });
        mem.of(Target::WRAM)[o] = value;
    }
    return events;
}

uint8_t at(FakeMemory &mem, uint32_t o) { return mem.of(Target::WRAM)[o]; }

} // namespace

TEST_SUITE("revert log (UX-21)")
{
    TEST_CASE("by firing: newest first, each firing's bytes together, back to before the rule")
    {
        FakeMemory mem;
        mem.of(Target::WRAM)[1] = 11;
        mem.of(Target::WRAM)[2] = 22;
        RevertLog log;
        CHECK(log.empty());
        log.record(fire(mem, { 1, 2 }, 100));
        log.record(fire(mem, { 3 }, 101));
        log.record(fire(mem, { 2, 4 }, 102)); // 2 again: now under this firing
        CHECK(log.bytes() == 4);
        CHECK(log.firings() == 3);

        CHECK(log.revert_firings(1, mem) == 2); // 2 and 4
        CHECK(at(mem, 2) == 22);               // from before the rule, not 100
        CHECK(at(mem, 4) == 0);
        CHECK(at(mem, 1) == 100);
        CHECK(log.revert_firings(1, mem) == 1); // 3
        CHECK(at(mem, 3) == 0);
        CHECK(log.revert_firings(5, mem) == 1); // 1 (the first firing has only it left)
        CHECK(at(mem, 1) == 11);
        CHECK(log.empty());
        CHECK(log.revert_firings(1, mem) == 0);
    }

    TEST_CASE("by byte: the newest changed byte first, one at a time")
    {
        FakeMemory mem;
        RevertLog log;
        log.record(fire(mem, { 5, 6, 7 }, 1));
        log.record(fire(mem, { 8 }, 2));
        CHECK(log.revert_bytes(2, mem) == 2); // 8, then 7
        CHECK(at(mem, 8) == 0);
        CHECK(at(mem, 7) == 0);
        CHECK(at(mem, 6) == 1);
        CHECK(log.bytes() == 2);
        CHECK(log.revert_bytes(9, mem) == 2);
        CHECK(log.empty());
    }

    TEST_CASE("a byte changed since by someone else is left alone, and forgotten")
    {
        FakeMemory mem;
        RevertLog log;
        log.record(fire(mem, { 1, 2 }, 50));
        mem.of(Target::WRAM)[2] = 77; // the game wrote it
        CHECK(log.revert_firings(1, mem) == 1);
        CHECK(at(mem, 1) == 0);
        CHECK(at(mem, 2) == 77);
        CHECK(log.empty());
    }

    TEST_CASE("the record grows with the bytes touched, not the writes")
    {
        FakeMemory mem;
        RevertLog log;
        for (int i = 0; i < 10000; i++)
            log.record(fire(mem, { uint32_t(i % 16) }, uint8_t(i)));
        CHECK(log.bytes() == 16);
        CHECK(log.firings() == 16);
        CHECK(log.kept_entries() <= 64); // stale entries are swept out
        CHECK(log.revert_firings(100, mem) == 16);
        for (uint32_t o = 0; o < 16; o++)
            CHECK(at(mem, o) == 0);
    }

    TEST_CASE("a write that changed nothing isn't a change; targets are kept apart")
    {
        FakeMemory mem;
        RevertLog log;
        log.record({ { Target::WRAM, 3, 9, 9 } });
        CHECK(log.empty());
        mem.of(Target::VRAM)[3] = 40;
        log.record({ { Target::VRAM, 3, 4, 40 }, { Target::WRAM, 3, 0, 0 } });
        CHECK(log.bytes() == 1);
        log.revert_bytes(1, mem);
        CHECK(mem.of(Target::VRAM)[3] == 4);
        log.record({});
        CHECK(log.firings() == 0);
    }

    TEST_CASE("which memories it suits")
    {
        CHECK(revert_suits(Target::ROM));
        CHECK(revert_suits(Target::PICTURE));
        CHECK(revert_suits(Target::VRAM));
        CHECK(revert_suits(Target::CGRAM));
        CHECK(revert_suits(Target::OAM));
        CHECK_FALSE(revert_suits(Target::WRAM));
        CHECK_FALSE(revert_suits(Target::SRAM));
        CHECK_FALSE(revert_suits(Target::ARAM));
    }
}
