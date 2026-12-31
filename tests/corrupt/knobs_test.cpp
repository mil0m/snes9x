#include "corrupt/knobs.h"

#include "doctest/doctest.h"

#include <cmath>
#include <functional>

using namespace corrupt;

namespace
{
// A game of three characters: one walks at `speed`, the picture of another hangs at `offset`, the third
// is whatever tile `index` says, where that says.
struct Numbers
{
    int speed = 4, offset = 10, index = 3;
};
SpriteRun play(const Numbers &n, int frames = 200)
{
    SpriteRun run;
    double x = 20;
    for (int f = 0; f < frames; f++)
    {
        SpriteFrame s;
        for (auto &spot : s.spots)
            spot.y = 240; // not shown
        if (f >= 30) // it starts walking then, into a wall at 200
            x = std::min(200.0, std::max(0.0, x + n.speed / 4.0));
        s.spots[0] = { int(x), 100, false }, s.looks[0] = uint16_t(1 + f / 8 % 2);
        s.spots[1] = { 60 + n.offset, 50, false }, s.looks[1] = 9;
        s.spots[2] = { (n.index * 77) % 200, (n.index * 131) % 200, true }, s.looks[2] = uint16_t(n.index * 37 % 512);
        run.push_back(s);
    }
    return run;
}
KnobMeasure turn(const std::function<void(Numbers &, int)> &put, int value)
{
    auto s = knob_steps(uint32_t(value), 1);
    auto at = [&](uint32_t v) {
        Numbers n;
        put(n, signed_value(v, 1));
        return play(n);
    };
    return measure_knob(play({}), at(s.less), at(s.more), at(s.much_less), at(s.much_more));
}
} // namespace

TEST_SUITE("knobs (#126)")
{
    TEST_CASE("a speed adds up, a place is there at once, an index is no knob")
    {
        auto speed = turn([](Numbers &n, int v) { n.speed = v; }, 4);
        CHECK(speed.onset == 30);
        CHECK(speed.score() > 0.9);
        CHECK(speed.grows >= kAddsUp);
        auto place = turn([](Numbers &n, int v) { n.offset = v; }, 10);
        CHECK(place.onset == 0);
        CHECK(place.score() > 0.9);
        CHECK(place.grows < kAddsUp);
        auto index = turn([](Numbers &n, int v) { n.index = v; }, 3);
        CHECK(index.score() < 0.5);
        auto nothing = turn([](Numbers &, int) {}, 3);
        CHECK(nothing.onset == 200);
        CHECK(nothing.score() == 0);
    }

    TEST_CASE("with a camera that follows, the walk is in the background")
    {
        auto play_at = [](uint32_t v) {
            SpriteRun run;
            for (int f = 0; f < 200; f++)
            {
                SpriteFrame s;
                for (auto &spot : s.spots)
                    spot.y = 240;
                s.spots[0] = { 120, 100, false }; // always in the middle
                s.scroll[0] = uint16_t((1000 + f * signed_value(v, 1) / 4) & 1023); // past the edge: round again
                run.push_back(s);
            }
            return run;
        };
        auto s = knob_steps(8, 1);
        auto m = measure_knob(play_at(8), play_at(s.less), play_at(s.more), play_at(s.much_less), play_at(s.much_more));
        CHECK(m.score() > 0.9);
        CHECK(m.grows >= kAddsUp);
        CHECK(m.intact == 1);
    }

    TEST_CASE("the frame to show is where the two ends are furthest apart")
    {
        Numbers slow, fast;
        slow.speed = 1, fast.speed = 7;
        size_t at = furthest_apart(play(slow), play(fast), 30);
        CHECK(at > 60);
        CHECK(at < 30 + kKnobFrames);
    }

    TEST_CASE("steps are quarters, below zero they go downwards, and they stop at the most")
    {
        CHECK(turned(24, 1, 0) == 24);
        CHECK(turned(24, 1, 4) == 48);
        CHECK(turned(24, 1, -4) == 0);
        CHECK(turned(24, 1, -8) == 0xE8); // -24
        CHECK(turned(0xF8, 1, 4) == 0xF0); // -8, twice as much
        CHECK(turned(0xFE80, 2, 4) == 0xFD00);
        CHECK(turned(0xFE80, 2, -8) == 0x0180); // left is right
        CHECK(turned(0, 1, 3) == 3);
        CHECK(turned(0, 1, -3) == 0xFD);
        CHECK(turned(100, 1, 12) == 0x7F);
        CHECK(turned(128, 1, 2) == 192); // a byte that large is a large one
        CHECK(turned(128, 1, 12) == 255);
        auto s = knob_steps(0x0180, 2);
        CHECK(s.less == 288);
        CHECK(s.much_more == 672);
    }

    TEST_CASE("the same number of one table turns as one, whichever sign, and so does one between them that wasn't used")
    {
        Knob right{ .at = 0x100, .width = 2, .value = 0x0180, .data = true, .speed = true }, left = right, slow = right, code = right, far = right;
        left.at = 0x10C, left.value = 0xFE80;
        slow.at = 0x104, slow.value = 0x0100;
        code.data = false;
        far.at = 0x200;
        CHECK(turn_together(right, left));
        CHECK_FALSE(turn_together(right, slow));
        CHECK_FALSE(turn_together(right, code));
        CHECK_FALSE(turn_together(right, far));
        std::vector<Knob> both{ left, right };
        fill_in(both, [](uint32_t at, int) { return at == 0x106 ? 0x0180u : at == 0x108 ? 0x0100u : 0u; });
        REQUIRE(both.size() == 3);
        CHECK(both[1].at == 0x106);
    }

    TEST_CASE("as a change: data alone, a number in the code with its instruction")
    {
        Knob k{ .at = 0x101, .width = 2, .value = 0x0020, .function = 0xF0 };
        std::vector<uint8_t> clean{ 0xA9, 0x20, 0x00 };
        auto c = turned_change(k, 4, clean);
        CHECK(c.at == 0x100);
        CHECK(c.function == 0xF0);
        CHECK(c.kind == ChangeKind::Number);
        CHECK(c.value == std::vector<uint8_t>{ 0xA9, 0x40, 0x00 });
        CHECK(c.was == clean);
        k.data = true;
        c = turned_change(k, 0, std::vector<uint8_t>{ 0x20, 0x00 });
        CHECK(c.at == 0x101);
        CHECK(c.value == c.was);
    }

    TEST_CASE("a game's knobs: yours first, the others' beside, those of another version left out")
    {
        std::vector<uint8_t> clean(0x200, 0);
        clean[0x100] = 24, clean[0x110] = 0x80, clean[0x111] = 1;
        Knob walk{ .at = 0x100, .value = 24, .data = true, .speed = true, .name = "walk" };
        Knob run{ .at = 0x110, .width = 2, .value = 0x180, .data = true, .speed = true, .name = "run \xFF" }; // not UTF-8
        std::string error;
        auto again = decode_knobs(encode_knobs({ walk, run }), error);
        REQUIRE(again);
        REQUIRE(again->size() == 2);
        CHECK((*again)[0].name == "walk");
        CHECK(fits((*again)[0], clean));
        CHECK(fits((*again)[1], clean));
        CHECK_FALSE(fits(Knob{ .at = 0x100, .value = 25, .data = true }, clean));
        CHECK_FALSE(fits(Knob{ .at = 0x1FF, .width = 2, .data = true }, clean));
        CHECK_FALSE(fits(Knob{ .at = 0xFFFFFFFF, .width = 2, .data = true }, clean));
        CHECK_FALSE(decode_knobs("{}", error));
        CHECK(decode_knobs(R"({"format":"snes9x-knobs","knobs":[1,{"at":-5},{"at":3,"value":7}]})", error)->size() == 1);

        GameKnobs all;
        all.mine = { run };
        Knob his = run;
        his.name = "sprint";
        all.others = { { "erik", { walk, his } } };
        auto known = known_knobs(all);
        REQUIRE(known.size() == 2);
        CHECK(known[0].mine);
        CHECK(known[0].theirs);
        CHECK(known[0].others_name == "sprint (erik)");
        CHECK_FALSE(known[1].mine);
        CHECK(known[1].knob.name.empty()); // his name isn't yours
        CHECK(known[1].others_name == "walk (erik)");
    }

    TEST_CASE("a surprise: at least one speed, never to a stop, no more than asked")
    {
        Rng rng(7);
        std::vector<bool> speeds(30, false);
        speeds[3] = speeds[9] = speeds[12] = true;
        for (int i = 0; i < 500; i++)
        {
            auto turns = surprise_turns(speeds, 8, rng);
            CHECK(turns.size() == 8);
            std::set<size_t> which;
            int fast = 0;
            for (auto &t : turns)
            {
                which.insert(t.which);
                CHECK((t.steps && t.steps >= kLeastTurn && t.steps <= kMostTurn));
                fast += speeds[t.which];
                if (speeds[t.which])
                    CHECK((t.steps < -5 || t.steps > -3));
            }
            CHECK(which.size() == 8);
            CHECK((fast == 1 || fast == 2));
        }
        CHECK(surprise_turns({}, 8, rng).empty());
        CHECK(surprise_turns({ false, false }, 8, rng).size() == 2);
        CHECK(surprise_turns({ true }, 8, rng).size() == 1);
    }

    TEST_CASE("a file that's damaged in part, newer, or far too long")
    {
        std::string error;
        size_t unread = 9;
        auto some = decode_knobs(R"({"format":"snes9x-knobs","version":1,"knobs":[{"at":5,"data":true},7,{"x":1}]})", error, &unread);
        REQUIRE(some);
        CHECK(some->size() == 1);
        CHECK(unread == 2);
        CHECK_FALSE(decode_knobs(R"({"format":"snes9x-knobs","version":2,"knobs":[]})", error));
        CHECK(error.find("newer") != std::string::npos);
        auto many = decode_knobs(encode_knobs(std::vector<Knob>(5000, Knob{ .at = 5, .data = true, .name = std::string(9000, 'x') })), error, &unread);
        REQUIRE(many);
        CHECK(many->size() == kMostKnobs);
        CHECK(unread == 3000);
        CHECK((*many)[0].name.size() == 200);
    }

    TEST_CASE("a line for each, and one that's damaged is none")
    {
        Knob k{ .at = 0x18DFC, .width = 2, .value = 384, .data = true, .speed = true, .score = 0.95, .pixels = 9.8, .where = "$83:8DFC", .picture = "018DFC.png" };
        auto again = decode_knob(encode_knob(k));
        REQUIRE(again);
        CHECK(again->at == k.at);
        CHECK(again->width == 2);
        CHECK(again->value == 384);
        CHECK(again->speed);
        CHECK(again->data);
        CHECK(again->where == k.where);
        CHECK(again->picture == k.picture);
        CHECK_FALSE(decode_knob("{\"at\":"));
        CHECK_FALSE(decode_knob("[1]"));
        CHECK_FALSE(decode_knob("{\"at\":\"x\"}")); // a number in the code at 0
    }
}
