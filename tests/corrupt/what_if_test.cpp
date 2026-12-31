#include "doctest/doctest.h"

#include "corrupt/what_if.h"

#include <map>

using namespace corrupt;

namespace
{
Picture screen(uint8_t shade)
{
    Picture p;
    p.w = 256, p.h = 224;
    p.rgb.assign(size_t(p.w) * p.h * 3, shade);
    return p;
}
void box(Picture &p, int x, int y, int w, int h, uint8_t shade)
{
    for (int r = y; r < y + h; r++)
        for (int c = x; c < x + w; c++)
            for (int i = 0; i < 3; i++)
                p.rgb[(size_t(r) * p.w + size_t(c)) * 3 + size_t(i)] = shade;
}
FunctionEffect shows(Picture with)
{
    return { .kind = FunctionEffect::Shows, .apart = 0.1, .with = std::move(with), .without = screen(40) };
}
} // namespace

TEST_SUITE("what could happen here (#117)")
{
    TEST_CASE("new is what looks unlike all the others: another place, another colour, not a bit more of the same")
    {
        WhatIfs w;
        auto p = screen(40);
        box(p, 40, 40, 32, 32, 200);
        CHECK(w.take(shows(p)));
        CHECK_FALSE(w.take(shows(p)));
        box(p, 72, 40, 8, 8, 200); // a little more
        CHECK_FALSE(w.take(shows(p)));
        auto q = screen(40);
        box(q, 140, 100, 32, 32, 200);
        CHECK(w.take(shows(q)));
        auto r = screen(40);
        box(r, 40, 40, 32, 32, 0);
        box(r, 40, 40, 32, 32, 120);
        CHECK(w.take(shows(r)));
        CHECK(w.take(shows(screen(0))));
        CHECK_FALSE(w.take(shows(screen(0)))); // black, again
        CHECK_FALSE(w.take(shows(screen(40)))); // as it is
        CHECK(w.size() == 4);
        // Only what goes on and shows.
        auto e = shows(screen(255));
        e.kind = FunctionEffect::Freezes;
        CHECK_FALSE(w.take(e));
        e.kind = FunctionEffect::Shows, e.lands = true;
        CHECK_FALSE(w.take(e));
        e.lands = false, e.with.w = 512; // another size: no telling
        e.with.rgb.assign(512 * 224 * 3, 9);
        CHECK_FALSE(w.take(e));
        w.clear();
        CHECK(w.take(shows(p)));
    }

    TEST_CASE("what is tried: lines and others of the functions that run, each once, oftener those that gave something new")
    {
        std::vector<uint8_t> rom(0x8000, 0xFF), flags(0x8000, 0);
        RomAddresses where;
        for (uint32_t c = 0; c < 8; c++)
            where.chunks.push_back(0x8000 + c * 0x1000);
        HotMask locked;
        std::vector<Function> functions;
        FunctionBodies bodies;
        for (uint32_t i = 0; i < 20; i++)
        {
            uint32_t at = 0x100 + i * 0x40;
            Function f;
            f.entry = at;
            f.now = i < 10 ? 60 : 0;
            for (int line = 0; line < 8; line++, at += 2)
            {
                rom[at] = 0xA9, rom[at + 1] = uint8_t(0x10 + line); // LDA #
                flags[at] = codeflag::Opcode | codeflag::Op8, flags[at + 1] = codeflag::Operand;
            }
            rom[at] = 0x60, flags[at] = codeflag::Opcode;
            functions.push_back(f);
            bodies[f.entry] = function_body(rom, flags, f.entry, where);
        }
        bool free = true;
        WhatIfPicker::Game game{ functions, bodies, rom, flags, where, locked, [&](const Change &) { return free; } };
        WhatIfPicker p(7);
        p.start(game);
        std::map<uint32_t, int> per;
        std::set<std::pair<uint32_t, std::vector<uint8_t>>> seen;
        int kinds[WhatIf::kKinds] = {};
        for (int i = 0; i < 100; i++)
        {
            auto w = p.next(game);
            REQUIRE(w);
            CHECK(w->change.function < 0x100 + 10 * 0x40); // one that runs
            CHECK(seen.insert({ w->change.at, w->change.value }).second);
            CHECK((w->kind == WhatIf::Other) == (w->change.kind == ChangeKind::StandIn));
            kinds[w->kind]++;
            if (w->change.function == 0x100)
                p.was_new(*w);
            if (i >= 40)
                per[w->change.function]++;
        }
        CHECK(kinds[WhatIf::Line] > 25);
        CHECK(kinds[WhatIf::Other] > 25);
        for (auto &[entry, n] : per)
            CHECK_MESSAGE((entry == 0x100 || n < per[0x100]), entry);

        // Until there is nothing left, and none where something else is.
        int more = 0;
        while (p.next(game))
            more++;
        CHECK(more > 50);
        p.start(game);
        CHECK_FALSE(p.next(game)); // tried already, also at the next look
        WhatIfPicker q(7);
        free = false;
        q.start(game);
        CHECK_FALSE(q.next(game));
    }
}
