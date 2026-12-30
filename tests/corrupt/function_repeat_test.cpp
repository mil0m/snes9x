#include "doctest/doctest.h"

#include "corrupt/engine.h"
#include "corrupt/function_change.h"
#include "corrupt/function_guard.h"
#include "corrupt/function_repeat.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rom_blame.h"
#include "fake_memory.h"

using namespace corrupt;

namespace
{

// LoROM-like: bank $00 then $01, $8000-$FFFF each, all $FF; the test marks instructions as run.
struct Game
{
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x10000, 0xFF);
    std::vector<uint8_t> flags = std::vector<uint8_t>(0x10000, 0);
    RomAddresses where;
    HotMask locked;

    Game()
    {
        for (uint32_t c = 0; c < 16; c++)
            where.chunks.push_back(((c / 8) << 16) | (0x8000 + (c % 8) * 0x1000));
    }
    uint32_t put(uint32_t at, std::initializer_list<uint8_t> bytes, uint8_t width = 0)
    {
        for (auto b : bytes)
        {
            rom[at] = b;
            flags[at] |= (b == *bytes.begin() && !(flags[at] & 0x80) ? codeflag::Opcode : codeflag::Operand) | width;
            at++;
        }
        return at;
    }
    // Instructions one after another: the first byte of each is its opcode.
    void code(uint32_t at, std::initializer_list<std::vector<uint8_t>> instructions, uint8_t width = 0)
    {
        for (auto &in : instructions)
            for (size_t i = 0; i < in.size(); i++, at++)
            {
                rom[at] = in[i];
                flags[at] = uint8_t((i ? codeflag::Operand : codeflag::Opcode) | width);
            }
    }
    RepeatPlan plan(uint32_t entry, int times = 2, CallType type = CallType::Near, const TakenBytes &taken = {})
    {
        Function f;
        f.entry = entry;
        f.type = type;
        return plan_repeat(f, function_body(rom, flags, entry, where), times, rom, flags, where, locked, taken);
    }
};

} // namespace

TEST_SUITE("run a function twice (#97)")
{
    TEST_CASE("the entry jumps to a stub at the far end of its bank's free bytes, which ends where the function goes on")
    {
        Game g;
        g.code(0x100, { { 0xA5, 0x20 }, { 0x18 }, { 0x69, 0x01 }, { 0x85, 0x20 }, { 0x60 } }, codeflag::Op8);
        auto p = g.plan(0x100);
        REQUIRE_MESSAGE(p.change, p.why);
        auto &c = *p.change;
        CHECK(c.kind == ChangeKind::Repeat);
        CHECK(c.at == 0x100);
        CHECK(c.was == std::vector<uint8_t>{ 0xA5, 0x20, 0x18 });
        CHECK(c.stub_at + c.stub.size() == 0x8000);
        CHECK(c.value == std::vector<uint8_t>{ 0x4C, uint8_t(c.stub_at), uint8_t((c.stub_at + 0x8000) >> 8) });
        std::vector<uint8_t> tail(c.stub.end() - 6, c.stub.end());
        CHECK(tail == std::vector<uint8_t>{ 0xA5, 0x20, 0x18, 0x4C, 0x03, 0x81 }); // LDA $20; CLC; JMP $8103
        CHECK(repeat_times(c) == 2);
        CHECK(repeat_times(*g.plan(0x100, 4).change) == 4);
    }

    TEST_CASE("a function that is all in its first instructions needs no jump back")
    {
        Game g;
        g.code(0x100, { { 0xE6, 0x23 }, { 0x60 } });
        auto p = g.plan(0x100);
        REQUIRE(p.change);
        CHECK(p.change->stub.back() == 0x60);
    }

    TEST_CASE("it says why when it can't")
    {
        Game g;
        g.code(0x100, { { 0xE8 }, { 0x60 } }); // INX; RTS
        CHECK(g.plan(0x100).why == "it is too short to hold a jump");
        g.code(0x200, { { 0xF0, 0x02 }, { 0xE6, 0x20 }, { 0x60 } });
        CHECK(g.plan(0x200).why == "it begins with a branch");
        g.code(0x300, { { 0xA5, 0x20 }, { 0xC6, 0x20 }, { 0xD0, 0xFA }, { 0x60 } }); // BNE to its entry
        CHECK(g.plan(0x300).why == "it loops back to its own first instructions");
        g.code(0x400, { { 0xA5, 0x20 }, { 0x68 }, { 0x68 }, { 0x60 } }); // PLA; PLA; RTS: its caller's return
        CHECK(g.plan(0x400).why == "it takes something of its caller's off the stack");
        g.code(0x500, { { 0xA3, 0x03 }, { 0x85, 0x20 }, { 0x60 } }); // LDA 3,S
        CHECK(g.plan(0x500).why == "it uses the stack in a way of its own");
        g.code(0x600, { { 0xA5, 0x20 }, { 0x85, 0x21 }, { 0x60 } });
        CHECK(g.plan(0x600, 2, CallType::Mixed).why == "the game calls it both near and long");
        CHECK(g.plan(0x700).why == "its code isn't known yet: play until it runs");
        CHECK(g.plan(0x600, 5).why == "it can run 2 to 4 times");
        CHECK(g.plan(0x600).change);
        std::fill(g.rom.begin() + 0x800, g.rom.begin() + 0x8000, 0x12); // the bank fills up
        CHECK(g.plan(0x600).why == "");
        std::fill(g.rom.begin() + 0x606, g.rom.begin() + 0x800, 0x12);
        std::fill(g.rom.begin() + 0x10, g.rom.begin() + 0x100, 0x12);
        std::fill(g.rom.begin() + 0x103, g.rom.begin() + 0x600, 0x12);
        g.code(0x600, { { 0xA5, 0x20 }, { 0x85, 0x21 }, { 0x60 } });
        CHECK(g.plan(0x600).why == "its bank has no unused bytes left for it");
    }

    TEST_CASE("bytes seen used, locked, or another stub's aren't free")
    {
        Game g;
        g.code(0x100, { { 0xA5, 0x20 }, { 0x85, 0x21 }, { 0x60 } });
        uint32_t first = g.plan(0x100).change->stub_at;
        g.flags[0x7FFF] = codeflag::Data;
        CHECK(g.plan(0x100).change->stub_at == first - 1);
        g.locked.add(Target::ROM, 0x7FF0);
        CHECK(g.plan(0x100).change->stub_at == first - 0x10);
        auto one = *g.plan(0x100).change;
        auto two = g.plan(0x100, 2, CallType::Near, stub_bytes({ one })).change;
        REQUIRE(two);
        CHECK(two->stub_at + two->stub.size() == one.stub_at);
    }

    TEST_CASE("a recipe keeps it, stub and all")
    {
        Game g;
        g.code(0x100, { { 0xA5, 0x20 }, { 0x85, 0x21 }, { 0x60 } });
        Recipe r;
        r.name = "twice";
        r.changes.push_back(*g.plan(0x100, 3).change);
        auto text = write_recipe(r);
        auto back = parse_recipe(text, {});
        REQUIRE_MESSAGE(back.recipe, text);
        REQUIRE(back.recipe->changes.size() == 1);
        CHECK(back.recipe->changes[0].stub == r.changes[0].stub);
        CHECK(back.recipe->changes[0].stub_at == r.changes[0].stub_at);
        CHECK(repeat_times(back.recipe->changes[0]) == 3);
        auto at = text.find("\"stub_at\"");
        CHECK_FALSE(parse_recipe(text.substr(0, at) + "\"stub_att\"" + text.substr(at + 9), {}).recipe);
    }

    TEST_CASE("as a run starts, and by a flip: the stub first, and only over free bytes")
    {
        FakeMemory mem;
        auto &rom = mem.of(Target::ROM);
        std::fill(rom.begin(), rom.end(), 0xFF);
        Change c;
        c.kind = ChangeKind::Repeat;
        c.at = c.function = 0x10;
        c.value = { 0x4C, 0x00, 0x81 };
        c.was = { 0xFF, 0xFF, 0xFF };
        c.stub_at = 0x100;
        c.stub = { 8, 1, 2, 3 };
        Recipe r;
        r.changes = { c };
        Engine e;
        e.set_recipe(r);
        e.set_active(true);
        CHECK(e.apply_changes(mem).written == 1);
        CHECK(change_on(c, mem));
        CHECK(rom[0x103] == 3);
        std::fill(rom.begin(), rom.end(), 0xFF);
        rom[0x102] = 0x77; // someone's there
        CHECK(e.apply_changes(mem).mismatched == 1);
        e.flip_bytes(Engine::flip_of(c, Engine::Flip::How::On));
        e.on_frame(mem);
        CHECK_FALSE(change_on(c, mem));
        CHECK(rom[0x100] == 0xFF);
        CHECK(own_bytes(r).is_hot(Target::ROM, 0x103));
    }

    TEST_CASE("a blamed change goes back as a whole: never half an address, and a stub's blame is its jump's")
    {
        FakeMemory mem;
        RomKeeper rom{ mem };
        rom.game_loaded({});
        RomBlame blame{ rom };
        std::vector<uint8_t> flags(mem.of(Target::ROM).size(), 0);
        blame.attach(flags.data(), flags.size());
        auto clean = rom.clean();
        Change call; // a call sent elsewhere: two bytes of it differ
        call.kind = ChangeKind::Redirect;
        call.at = 0x40;
        call.value = { clean[0x40], uint8_t(clean[0x41] ^ 0x55), uint8_t(clean[0x42] ^ 0x55) };
        Change twice;
        twice.kind = ChangeKind::Repeat;
        twice.at = 0x80;
        twice.value = { uint8_t(clean[0x80] ^ 1), uint8_t(clean[0x81] ^ 1), uint8_t(clean[0x82] ^ 1) };
        twice.stub_at = 0x200;
        twice.stub = { uint8_t(clean[0x200] ^ 1), uint8_t(clean[0x201] ^ 1) };
        auto write = [&](uint32_t at, const std::vector<uint8_t> &bytes) {
            for (size_t i = 0; i < bytes.size(); i++)
                rom.write(Target::ROM, uint32_t(at + i), bytes[i]);
        };
        write(call.at, call.value);
        write(twice.stub_at, twice.stub);
        write(twice.at, twice.value);
        blame.set_changes({ call, twice });
        for (auto policy : { RomPolicy::Reroll, RomPolicy::Revert })
        {
            blame.set_policy(policy, 1);
            write(call.at, call.value);
            write(twice.at, twice.value);
            blame.fix({ 0x41 });
            CHECK(rom.read(Target::ROM, 0x41) == clean[0x41]);
            CHECK(rom.read(Target::ROM, 0x42) == clean[0x42]);
            blame.fix({ 0x201 });
            CHECK(rom.read(Target::ROM, 0x80) == clean[0x80]);
            CHECK(rom.read(Target::ROM, 0x82) == clean[0x82]);
            CHECK(rom.read(Target::ROM, 0x201) == twice.stub[1]); // nothing jumps there now; the CPU may still be in it
        }
    }
}
