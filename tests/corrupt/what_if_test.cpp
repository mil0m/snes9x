#include "doctest/doctest.h"

#include "corrupt/function_change.h"
#include "corrupt/function_guard.h"
#include "corrupt/recipe_json.h"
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
        CHECK(share_inside(sign_of(p, screen(40)), 40, 40, 80, 80) > 0.9);
        CHECK(share_inside(sign_of(p, screen(40)), 40, 56, 80, 80) == doctest::Approx(0.45).epsilon(0.1));
        CHECK(share_inside(sign_of(p, screen(40)), 100, 40, 180, 80) == 0);
        CHECK(share_inside(PictureSign{}, 0, 0, 256, 224) == 0);
        CHECK(happens_at(shows(p), 44, 44, 60, 60));
        CHECK_FALSE(happens_at(shows(p), 140, 100, 156, 116));
        auto scene = shows(screen(0));
        scene.apart = 0.9;
        CHECK_FALSE(happens_at(scene, 0, 0, 256, 224));
        // One little thing, twice: a sprite that looks different again, next to where it was. Not one elsewhere.
        WhatIfs small;
        auto s1 = screen(40), s2 = screen(40), s3 = screen(40);
        box(s1, 100, 100, 16, 16, 200);
        box(s2, 108, 104, 16, 16, 0);
        box(s3, 200, 100, 16, 16, 200);
        CHECK(small.take(shows(s1)));
        CHECK_FALSE(small.take(shows(s2)));
        WhatIfs one; // all about who is in that spot
        one.spots = false;
        CHECK(one.take(shows(s1)));
        CHECK(one.take(shows(s2)));
        CHECK_FALSE(one.take(shows(s2)));
        CHECK(small.take(shows(s3)));
        CHECK(small.take(shows(p))); // a large one there is something else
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

    TEST_CASE("wrecked: the whole screen static, or gone; not another scene, and not a part of it (#138)")
    {
        auto scene = screen(40);
        for (int x = 0; x < 256; x += 8)
            box(scene, x, 0, 4, 224, 200);
        auto noise = scene;
        uint32_t r = 1;
        for (auto &b : noise.rgb)
            r = r * 1103515245 + 12345, b = uint8_t(r >> 16);
        auto other = screen(90);
        for (int x = 0; x < 250; x += 12)
            box(other, x, 0, 6, 224, 20);
        FunctionEffect e{ .kind = FunctionEffect::Shows, .apart = 0.9, .with = noise, .without = scene };
        CHECK(wrecked(e));
        WhatIfs strict;
        strict.wrecks = false;
        CHECK_FALSE(strict.take(e));
        CHECK(WhatIfs{}.take(e));
        e.with = screen(0);
        CHECK(wrecked(e));
        e.with = other;
        CHECK_FALSE(wrecked(e));
        CHECK(strict.take(e));
        e.with = noise, e.apart = 0.3;
        CHECK_FALSE(wrecked(e));

        // The wrong tiles everywhere are as busy, but tiles come again (#142).
        auto tiles = noise;
        for (int y = 0; y < tiles.h; y++)
            for (int x = 16; x < tiles.w; x++)
                for (int c = 0; c < 3; c++)
                    tiles.rgb[size_t(y * tiles.w + x) * 3 + size_t(c)] = tiles.rgb[size_t(y * tiles.w + x - 16) * 3 + size_t(c)];
        CHECK(wrecked(noise, scene));
        CHECK_FALSE(wrecked(tiles, scene));

        // A run is judged by where it ends (#139): noise in passing is fine.
        std::vector<Picture> clean(6, scene);
        CHECK(ends_wrecked({ scene, scene, scene, scene, noise, noise }, clean));
        CHECK_FALSE(ends_wrecked({ noise, noise, noise, scene, scene, noise }, clean));
        CHECK_FALSE(ends_wrecked(clean, clean));
        CHECK_FALSE(ends_wrecked({}, {}));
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

        // The bodies found anew, without most of them (another library): those are passed over.
        FunctionBodies fewer{ { 0x100, bodies[0x100] } };
        WhatIfPicker::Game after{ functions, fewer, rom, flags, where, locked, {} };
        WhatIfPicker r(7);
        r.start(game);
        while (auto w = r.next(after))
            CHECK(w->change.function == 0x100);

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

    TEST_CASE("runs look alike when most of their later pictures do (#121)")
    {
        auto clean = screen(40);
        auto p = clean, q = clean;
        box(p, 40, 40, 80, 80, 200);
        box(q, 140, 100, 80, 80, 0);
        std::vector<Picture> plain(6, clean);
        auto run = [&](std::vector<Picture> last) {
            std::vector<Picture> all(3, clean);
            all.insert(all.end(), last.begin(), last.end());
            return sign_of(all, plain);
        };
        CHECK(run({ p, p, p }).size() == 3);
        CHECK(looks_like(run({ p, p, p }), run({ p, p, q })));
        CHECK_FALSE(looks_like(run({ p, p, p }), run({ p, q, q })));
        CHECK_FALSE(looks_like(run({ p, p, p }), run({ clean, clean, clean })));
        CHECK(looks_like(run({ clean, clean, clean }), run({ clean, clean, clean }))); // nothing to see in either
        CHECK_FALSE(looks_like({}, {}));
    }

    TEST_CASE("data the game reads is tried too, once each byte, a third of the time (#118)")
    {
        std::vector<uint8_t> rom(0x8000), flags(0x8000, 0);
        for (size_t i = 0; i < rom.size(); i++)
            rom[i] = uint8_t(i * 7);
        for (uint32_t at = 0x4000; at < 0x4100; at++)
            flags[at] = codeflag::Data | codeflag::Touched;
        flags[0x4001] |= codeflag::Dma;     // copied by a DMA too: a picture
        flags[0x4002] |= codeflag::Operand; // code too
        auto read = data_bytes(flags, [](uint32_t at) { return at != 0x4003; });
        CHECK(read.size() == 0xFD);
        CHECK(read[0] == 0x4000);
        CHECK(read[1] == 0x4004);

        RomAddresses where;
        for (uint32_t c = 0; c < 8; c++)
            where.chunks.push_back(0x8000 + c * 0x1000);
        HotMask locked;
        locked.add(Target::ROM, 0x4000);
        std::vector<Function> functions(1);
        functions[0].entry = 0x100, functions[0].now = 60;
        for (uint32_t at = 0x100; at < 0x300; at += 2)
            rom[at] = 0xA9, flags[at] = codeflag::Opcode | codeflag::Op8, flags[at + 1] = codeflag::Operand;
        rom[0x300] = 0x60, flags[0x300] = codeflag::Opcode;
        FunctionBodies bodies{ { 0x100, function_body(rom, flags, 0x100, where) } };
        WhatIfPicker::Game game{ functions, bodies, rom, flags, where, locked, [](const Change &c) { return c.at != 0x4004; } };
        WhatIfPicker p(3);
        p.start(game);
        REQUIRE(p.next(game));
        CHECK(p.next(game)->kind != WhatIf::Data); // not known yet what is read
        p.read(read);
        int data = 0;
        std::set<uint32_t> at;
        for (int i = 0; i < 300; i++)
        {
            auto w = p.next(game);
            REQUIRE(w);
            if (w->kind != WhatIf::Data)
                continue;
            data++;
            auto &c = w->change;
            CHECK(at.insert(c.at).second);
            CHECK(c.kind == ChangeKind::Data);
            CHECK((c.at > 0x4004 && c.at < 0x4100));
            CHECK(c.function == c.at);
            CHECK(c.was == std::vector<uint8_t>{ rom[c.at] });
            CHECK(c.value != c.was);
        }
        CHECK(data > 70);
        CHECK(data < 130);
        int left = 0;
        while (auto w = p.next(game))
            left += w->kind == WhatIf::Data;
        CHECK(data + left == 0xFD - 2);

        // What it's called, in the window and in a file.
        Change c{ .function = 0x4005, .at = 0x4005, .kind = ChangeKind::Data, .value = { 0x05 }, .was = { rom[0x4005] } };
        CHECK(change_words(c, rom, {}) == "$23 became $05");
        Recipe r;
        r.name = "data";
        r.changes = { c };
        auto again = parse_recipe(write_recipe(r), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->changes == r.changes);
        CHECK(functions_in_play(r, {}).empty()); // no function to guard
    }
}
