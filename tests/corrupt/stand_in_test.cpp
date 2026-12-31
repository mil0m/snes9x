#include "doctest/doctest.h"

#include "corrupt/function_change.h"
#include "corrupt/recipe_json.h"
#include "corrupt/stand_in.h"

#include <set>

using namespace corrupt;

namespace
{
// Banks $00 to $03, $8000-$FFFF each.
struct Game
{
    std::vector<uint8_t> rom = std::vector<uint8_t>(0x20000, 0xFF), flags = std::vector<uint8_t>(0x20000, 0);
    RomAddresses where;
    HotMask locked;
    std::vector<Function> functions;
    FunctionBodies bodies;
    Game()
    {
        for (uint32_t c = 0; c < 32; c++)
            where.chunks.push_back(((c / 8) << 16) | (0x8000 + (c % 8) * 0x1000));
    }
    Function &add(uint32_t at, std::vector<std::vector<uint8_t>> code, uint8_t width = codeflag::Op8, uint32_t now = 0)
    {
        uint32_t entry = at;
        for (auto &in : code)
            for (size_t i = 0; i < in.size(); i++, at++)
                rom[at] = in[i], flags[at] = uint8_t((i ? codeflag::Operand : codeflag::Opcode) | width);
        Function f;
        f.entry = entry;
        f.type = code.back()[0] == 0x6B ? CallType::Long : CallType::Near;
        f.now = now;
        functions.push_back(f);
        bodies[entry] = function_body(rom, flags, entry, where);
        return functions.back();
    }
    std::vector<StandIn> of(uint32_t entry, std::string &why, uint64_t seed = 1, size_t most = 99)
    {
        for (auto &f : functions)
            if (f.entry == entry)
                return stand_ins(f, functions, bodies, rom, flags, where, locked, seed, most, why);
        return {};
    }
};
std::set<uint32_t> others(const std::vector<StandIn> &s)
{
    std::set<uint32_t> out;
    for (auto &i : s)
        out.insert(i.other);
    return out;
}
} // namespace

TEST_SUITE("another function in its place (#116)")
{
    TEST_CASE("the widths a function's first instructions want")
    {
        Game g;
        g.add(0x100, { { 0xA9, 0x01 }, { 0xA2, 0x02 }, { 0x60 } });                   // LDA #, LDX #
        g.add(0x200, { { 0xC2, 0x20 }, { 0xA9, 0x01, 0x00 }, { 0x60 } }, codeflag::Op16); // REP #$20 first
        g.add(0x300, { { 0xA9, 0x01, 0x00 }, { 0x60 } }, codeflag::Op16);
        g.add(0x400, { { 0x20, 0x00, 0x81 }, { 0xA9, 0x01 }, { 0x60 } }); // a call first: no telling
        auto w = [&](uint32_t at) { auto e = entry_widths(g.rom, g.flags, at); return std::pair(e.a, e.xy); };
        CHECK(w(0x100) == std::pair(8, 8));
        CHECK(w(0x200) == std::pair(0, 0));
        CHECK(w(0x300) == std::pair(16, 0));
        CHECK(w(0x400) == std::pair(0, 0));
        CHECK(w(0x1FFFF) == std::pair(0, 0));
        CHECK_FALSE(EntryWidths{ 8, 8 }.fits({ 16, 0 }));
        CHECK(EntryWidths{ 8, 8 }.fits({ 0, 8 }));
    }

    TEST_CASE("only those called the same way, that don't call it themselves; near ones from its own bank")
    {
        Game g;
        g.add(0x100, { { 0xA9, 0x01 }, { 0x85, 0x20 }, { 0x60 } });
        g.add(0x200, { { 0xA9, 0x05 }, { 0x85, 0x22 }, { 0x60 } });
        g.add(0x300, { { 0xA9, 0x05, 0x00 }, { 0x60 } }, codeflag::Op16); // another width
        g.add(0x400, { { 0x20, 0x00, 0x81 }, { 0x60 } });                // calls it
        g.add(0x8500, { { 0xA9, 0x05 }, { 0x85, 0x22 }, { 0x60 } });     // another bank
        g.add(0x600, { { 0xA9, 0x05 }, { 0x85, 0x22 }, { 0x6B } });      // returns with RTL
        g.add(0x8700, { { 0xA9, 0x05 }, { 0x85, 0x22 }, { 0x6B } });
        std::string why;
        auto near = g.of(0x100, why);
        CHECK(others(near) == std::set<uint32_t>{ 0x200 });
        CHECK(near[0].change.value == std::vector<uint8_t>{ 0x4C, 0x00, 0x82 });
        CHECK(near[0].change.was == std::vector<uint8_t>{ 0xA9, 0x01, 0x85 });
        CHECK(near[0].change.kind == ChangeKind::StandIn);
        CHECK(stands_in(near[0].change, g.functions, g.where) == 0x200);
        auto far = g.of(0x600, why);
        REQUIRE(others(far) == std::set<uint32_t>{ 0x8700 });
        CHECK(far[0].change.value == std::vector<uint8_t>{ 0x5C, 0x00, 0x87, 0x01 });
        CHECK(stands_in(far[0].change, g.functions, g.where) == 0x8700);

        CHECK(g.of(0x8500, why).empty());
        CHECK(why == "no other function there is called the same way");
        g.functions[0].type = CallType::Mixed;
        CHECK(g.of(0x100, why).empty());
        CHECK(why == "the game calls it both near and long");
        g.functions[0].type = CallType::Near;
        g.add(0x102, { { 0x85, 0x20 }, { 0x60 } });
        CHECK(g.of(0x100, why).empty());
        CHECK(why == "another function begins right after its first bytes");
    }

    TEST_CASE("mostly those that aren't running now, another set for another seed, and never more than asked")
    {
        Game g;
        g.add(0x100, { { 0xA9, 0x01 }, { 0x85, 0x20 }, { 0x60 } });
        for (uint32_t i = 0; i < 40; i++)
            g.add(0x1000 + i * 16, { { 0xA9, uint8_t(i) }, { 0x85, 0x22 }, { 0x60 } }, codeflag::Op8, i < 20 ? 30 : 0);
        std::string why;
        auto one = g.of(0x100, why, 1, 10), two = g.of(0x100, why, 2, 10), again = g.of(0x100, why, 1, 10);
        CHECK(one.size() == 10);
        CHECK(std::count_if(one.begin(), one.end(), [](auto &s) { return s.here; }) == 2);
        CHECK(others(one) == others(again));
        CHECK(others(one) != others(two));
        CHECK(others(g.of(0x100, why, 1, 99)).size() == 40);
    }

    TEST_CASE("another way than off, and the recipe keeps it")
    {
        FunctionEffect off{ .kind = FunctionEffect::Shows, .apart = 0.25, .from = 9 }, e = off;
        CHECK_FALSE(another_way(e, off));
        e.apart = 0.3;
        CHECK(another_way(e, off));
        e.lands = true;
        CHECK_FALSE(another_way(e, off));
        e.lands = false, e.kind = FunctionEffect::Freezes;
        CHECK_FALSE(another_way(e, off));

        Recipe r;
        r.changes.push_back({ .function = 0x100, .at = 0x100, .kind = ChangeKind::StandIn, .value = { 0x4C, 0, 0x82 }, .was = { 1, 2, 3 } });
        auto back = parse_recipe(write_recipe(r), {});
        REQUIRE(back.errors.empty());
        CHECK(back.recipe->changes == r.changes);
    }
}
