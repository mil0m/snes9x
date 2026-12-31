#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/memory_map.h"
#include "corrupt/picture_chip.h"
#include "corrupt/recipe_json.h"

#include <set>

using namespace corrupt;

namespace
{
constexpr int kLines = 224;

PictureBytes none()
{
    return {};
}
PictureBytes with(std::initializer_list<std::pair<int, int>> set)
{
    PictureBytes s{};
    for (auto [at, v] : set)
        s[size_t(at)] = uint8_t(v);
    return s;
}
} // namespace

TEST_SUITE("picture chip")
{
    TEST_CASE("the memory: 51 one-byte settings, each named and explained, at the documented offsets")
    {
        CHECK(kPictureBytes == 51);
        CHECK(nominal_size(Target::PICTURE) == kPictureBytes);
        CHECK(std::string(target_name(Target::PICTURE)) == "picture");
        CHECK(parse_target("picture") == Target::PICTURE);
        CHECK_FALSE(can_crash(Target::PICTURE));
        CHECK(can_crash(Target::WRAM));
        CHECK_FALSE(is_code_memory(Target::PICTURE));

        auto settings = picture_settings();
        REQUIRE(settings.size() == kPictureBytes);
        std::set<std::string> names;
        for (auto &s : settings)
        {
            CAPTURE(s.name);
            CHECK(std::string(s.name).size() > 3);
            CHECK(std::string(s.about).size() > 10);
            CHECK(s.lowest <= s.highest);
            CHECK(names.insert(s.name).second); // no name twice
        }
        // Recipes name these offsets: they never move.
        CHECK(std::string(settings[picture::ShiftX].name) == "Whole picture: sideways");
        CHECK(picture::ShiftX == 0);
        CHECK(picture::SlabAmount == 12);
        CHECK(picture::Lean == 15);
        CHECK(picture::UpsideDown == 19);
        CHECK(picture::Mode == 21);
        CHECK(picture::Mosaic == 25);
        CHECK(picture::Bg1Source == 26);
        CHECK(picture::TileSize == 38);
        CHECK(picture::M7Zoom == 41);
        CHECK(picture::WaveTall == 45);
        CHECK(picture::Mirror == 46);
        CHECK(picture::SpriteNear == 47);
        CHECK(picture::LayerFar == 50);
    }

    TEST_CASE("the Memory page's map names every setting")
    {
        auto map = fixed_map(Target::PICTURE, kPictureBytes);
        REQUIRE(map.size() == kPictureBytes);
        CHECK(map[picture::Lean].name == "Lean");
        CHECK(map[picture::Lean].range.first == picture::Lean);
        CHECK(map[picture::Lean].range.last == picture::Lean);
        CHECK(map[0].about.find("0: as the game set it") != std::string::npos);
    }

    TEST_CASE("with every setting 0 nothing moves")
    {
        auto s = none();
        for (int y : { 0, 1, 100, 223 })
        {
            CHECK(row_slide(s.data(), y, kLines) == 0);
            for (int layer = 0; layer < 4; layer++)
                CHECK(line_rise(s.data(), layer, y, kLines) == 0);
        }
        for (int layer = 0; layer < 4; layer++)
            CHECK(layer_slide(s.data(), layer) == 0);
        CHECK(picture_roll(s.data(), kLines) == 0);
        CHECK_FALSE(mirrored(s.data()));
        CHECK(sprite_place(s.data(), 100, 50, 16, kLines) == SpritePlace{ 100, 50, false });
        CHECK(sprite_place(s.data(), -8, 250, 16, kLines) == SpritePlace{ -8, 250, false });
        CHECK_FALSE(moves_sprites(s.data()));
        CHECK(warp7(s.data(), { 256, 0, 0, 256 }) == Matrix7{ 256, 0, 0, 256 });
        CHECK(picture_mode(s.data(), 1) == 1);
        CHECK(mosaic_size(s.data()) == 0);
        for (int layer = 0; layer < 4; layer++)
        {
            CHECK(layer_source(s.data(), layer) == layer);
            CHECK(tiles_base(s.data(), layer, 0x2000) == 0x2000);
            CHECK(map_base(s.data(), layer, 0x7C00) == 0x7C00);
        }
        CHECK(sprite_size_select(s.data(), 3) == 3);
    }

    TEST_CASE("the whole picture rolls: every drawn line sideways, and the finished picture down, round the edges")
    {
        auto s = with({ { picture::ShiftX, 40 }, { picture::ShiftY, 10 } });
        CHECK(row_slide(s.data(), 0, kLines) == 40);
        CHECK(row_slide(s.data(), 200, kLines) == 40);
        CHECK(picture_roll(s.data(), kLines) == 10);
        // The layers' own scroll and the sprites' places are left alone: they are on the lines.
        for (int layer = 0; layer < 4; layer++)
        {
            CHECK(layer_slide(s.data(), layer) == 0);
            CHECK(line_rise(s.data(), layer, 77, kLines) == 0);
        }
        CHECK(sprite_place(s.data(), 100, 50, 16, kLines) == SpritePlace{ 100, 50, false });
        CHECK_FALSE(moves_sprites(s.data()));
        // A roll of the picture's whole height is none.
        auto round = with({ { picture::ShiftY, kLines } });
        CHECK(picture_roll(round.data(), kLines) == 0);
        CHECK(picture_roll(round.data(), 239) == kLines);
        CHECK(mirrored(with({ { picture::Mirror, 1 } }).data()));
        CHECK_FALSE(mirrored(with({ { picture::Mirror, 2 } }).data()));
    }

    TEST_CASE("one layer, or the sprites, on their own")
    {
        auto s = with({ { picture::Bg2X, 7 }, { picture::Bg3Y, 5 }, { picture::SpritesX, 3 }, { picture::SpritesY, 10 } });
        CHECK(layer_slide(s.data(), 0) == 0);
        CHECK(layer_slide(s.data(), 1) == 7);
        CHECK(row_slide(s.data(), 9, kLines) == 0);
        CHECK(line_rise(s.data(), 1, 9, kLines) == 0);
        CHECK(line_rise(s.data(), 2, 9, kLines) == -5); // the line shows the row 5 above
        CHECK(sprite_place(s.data(), 10, 10, 8, kLines) == SpritePlace{ 13, 20, false });
        CHECK(sprite_place(s.data(), 254, 50, 16, kLines) == SpritePlace{ 1, 60, false });  // round the right edge
        CHECK(sprite_place(s.data(), 100, 250, 16, kLines) == SpritePlace{ 103, 4, false }); // partly above: -6 + 10
        CHECK(moves_sprites(s.data()));
    }

    TEST_CASE("slabs: a band's lines roll together, within the amount, and the pattern re-deals them")
    {
        auto s = with({ { picture::SlabAmount, 30 }, { picture::SlabHeight, 8 } });
        auto way = [](int slide) { return slide < 128 ? slide : slide - 256; }; // a roll of 250 is 6 to the left
        std::set<int> slides;
        for (int band = 0; band < kLines / 8; band++)
        {
            int first = row_slide(s.data(), band * 8, kLines);
            CHECK(way(first) >= -30);
            CHECK(way(first) <= 30);
            for (int y = band * 8; y < band * 8 + 8; y++)
                CHECK(row_slide(s.data(), y, kLines) == first);
            slides.insert(first);
        }
        CHECK(slides.size() > 8); // not all the same way

        auto other = s;
        other[picture::SlabPattern] = 1;
        int differ = 0;
        for (int band = 0; band < kLines / 8; band++)
            differ += row_slide(s.data(), band * 8, kLines) != row_slide(other.data(), band * 8, kLines);
        CHECK(differ > 14);

        s[picture::SlabHeight] = 0; // 16 lines
        CHECK(row_slide(s.data(), 0, kLines) == row_slide(s.data(), 15, kLines));
    }

    TEST_CASE("lean: nothing at the middle line, more the further from it, either way")
    {
        auto right = with({ { picture::Lean, 32 } }); // a pixel a line
        CHECK(row_slide(right.data(), kLines / 2, kLines) == 0);
        CHECK(row_slide(right.data(), kLines / 2 + 10, kLines) == 10);
        CHECK(row_slide(right.data(), kLines / 2 - 10, kLines) == 256 - 10);
        auto left = with({ { picture::Lean, 256 - 32 } });
        CHECK(row_slide(left.data(), kLines / 2 + 10, kLines) == 256 - 10);
    }

    TEST_CASE("wave: back where it started after one length, and the phase moves it along")
    {
        auto s = with({ { picture::WaveAmount, 20 }, { picture::WaveLength, 40 } });
        CHECK(row_slide(s.data(), 0, kLines) == 0);
        CHECK(row_slide(s.data(), 10, kLines) == 20); // a quarter along: the crest
        CHECK(row_slide(s.data(), 30, kLines) == 256 - 20);
        CHECK(row_slide(s.data(), 40, kLines) == row_slide(s.data(), 0, kLines));
        s[picture::WavePhase] = 64; // a quarter turn
        CHECK(row_slide(s.data(), 0, kLines) == 20);

        auto tall = with({ { picture::WaveTall, 6 }, { picture::WaveLength, 40 } });
        CHECK(row_slide(tall.data(), 10, kLines) == 0);
        CHECK(line_rise(tall.data(), 0, 10, kLines) == 6);
    }

    TEST_CASE("upside down: the top line shows the bottom row, and a sprite's place turns with it")
    {
        auto s = with({ { picture::UpsideDown, 1 } });
        CHECK(line_rise(s.data(), 0, 0, kLines) == kLines - 1);
        CHECK(line_rise(s.data(), 0, kLines - 1, kLines) == -(kLines - 1));
        CHECK(sprite_place(s.data(), 30, 0, 16, kLines) == SpritePlace{ 30, kLines - 16, true });
        CHECK(sprite_place(s.data(), 30, kLines - 16, 16, kLines) == SpritePlace{ 30, 0, true });
        auto even = with({ { picture::UpsideDown, 2 } });
        CHECK(line_rise(even.data(), 0, 0, kLines) == 0);
    }

    TEST_CASE("stretch: lines show rows nearer the top, and sprites follow")
    {
        auto s = with({ { picture::Stretch, 256 - 32 } }); // rows at half the pace: twice as tall
        CHECK(line_rise(s.data(), 0, 0, kLines) == 0);
        CHECK(line_rise(s.data(), 0, 100, kLines) == -50);
        CHECK(sprite_place(s.data(), 0, 50, 16, kLines).y == 100);
        auto squeeze = with({ { picture::Stretch, 64 } }); // rows at twice the pace: half as tall
        CHECK(line_rise(squeeze.data(), 0, 100, kLines) == 100);
        CHECK(sprite_place(squeeze.data(), 0, 100, 16, kLines).y == 50);
        // A pace of nothing, or backwards, can't place a sprite: it stays.
        auto flat = with({ { picture::Stretch, 256 - 64 } });
        CHECK(sprite_place(flat.data(), 0, 100, 16, kLines).y == 100);
    }

    TEST_CASE("the small settings wrap into what the chip can take")
    {
        auto s = with({ { picture::Mode, 8 }, { picture::Mosaic, 15 }, { picture::Bg1Source, 3 }, { picture::Bg1Tiles, 9 },
                        { picture::Bg2Map, 33 }, { picture::SpriteSize, 6 } });
        CHECK(picture_mode(s.data(), 1) == 7);
        CHECK(mosaic_size(s.data()) == 16);
        CHECK(layer_source(s.data(), 0) == 2);
        CHECK(layer_source(s.data(), 1) == 1);
        CHECK(tiles_base(s.data(), 0, 0x7000) == 0x0000); // +1 step, round the end
        CHECK(map_base(s.data(), 1, 0x0400) == 0x0800);
        CHECK(sprite_size_select(s.data(), 0) == 5);
        for (int v = 0; v < 256; v++)
        {
            auto any = with({ { picture::Mode, v }, { picture::Mosaic, v }, { picture::Bg4Source, v }, { picture::Bg3Tiles, v },
                              { picture::Bg4Map, v }, { picture::SpriteSize, v } });
            CHECK(picture_mode(any.data(), 3) <= 7);
            CHECK(mosaic_size(any.data()) <= 16);
            CHECK(layer_source(any.data(), 3) <= 3);
            CHECK((tiles_base(any.data(), 2, 0x3000) & ~0x7000) == 0);
            CHECK((map_base(any.data(), 3, 0x7C00) & ~0x7C00) == 0);
            CHECK(sprite_size_select(any.data(), 0) <= 7);
        }
        CHECK(sprite_heights(0) == std::array<int, 2>{ 8, 16 });
        CHECK(sprite_heights(5) == std::array<int, 2>{ 32, 64 });
    }

    TEST_CASE("mode 7: zoom shrinks the matrix, a quarter turn swaps its columns, and it never overflows")
    {
        Matrix7 plain{ 256, 0, 0, 256 };
        auto zoom = with({ { picture::M7Zoom, 32 } }); // twice as big
        CHECK(warp7(zoom.data(), plain) == Matrix7{ 128, 0, 0, 128 });
        auto out = with({ { picture::M7Zoom, 256 - 32 } });
        CHECK(warp7(out.data(), plain) == Matrix7{ 512, 0, 0, 512 });
        auto turn = with({ { picture::M7Turn, 64 } });
        CHECK(warp7(turn.data(), plain) == Matrix7{ 0, -256, 256, 0 });
        auto lean = with({ { picture::M7Lean, 64 } });
        CHECK(warp7(lean.data(), plain) == Matrix7{ 256, 256, 0, 256 });
        auto far = with({ { picture::M7Zoom, 129 } }); // as far out as it goes
        auto big = warp7(far.data(), { 32767, 32767, -32768, 32767 });
        CHECK(big.a == 32767);
        CHECK(big.c == -32768);
    }

    TEST_CASE("places a rule can name: every setting, and groups of neighbours")
    {
        auto &regions = picture_regions();
        for (uint32_t i = 0; i < kPictureBytes; i++)
        {
            auto it = regions.find(picture_settings()[i].name);
            REQUIRE(it != regions.end());
            CHECK(it->second.target == Target::PICTURE);
            CHECK(it->second.first == i);
            CHECK(it->second.last == i);
        }
        CHECK(regions.at("Whole picture: place").first == picture::ShiftX);
        CHECK(regions.at("Whole picture: place").last == picture::ShiftY);
        CHECK(regions.at("Slabs").length() == 3);
        CHECK(regions.at("Every setting").length() == kPictureBytes);
        for (auto &[name, r] : regions)
            CHECK(r.last < kPictureBytes);
    }

    TEST_CASE("a recipe aims at a setting by name, with no regions file, and runs like on any memory")
    {
        auto parsed = parse_recipe(R"({"format":1,"name":"roll","seed":5,"rules":[
            {"name":"roll","range":"Whole picture: sideways","op":{"type":"random","min":1,"max":255},"when":{"every_frames":2}},
            {"name":"all","target":"picture","op":{"type":"random","min":0,"max":255},"when":{"every_frames":1},"count":4}]})",
                                   {});
        REQUIRE_MESSAGE(parsed.recipe, (parsed.errors.empty() ? "" : parsed.errors[0]));
        auto &rules = parsed.recipe->rules;
        CHECK(rules[0].range.target == Target::PICTURE);
        CHECK(rules[0].range.first == picture::ShiftX);
        CHECK(rules[0].range.last == picture::ShiftX);
        CHECK(rules[0].region == "Whole picture: sideways");
        CHECK(rules[1].range.first == 0);
        CHECK(rules[1].range.last == kPictureBytes - 1); // no range: the whole memory

        // Written and read again, the name is still what it aims at.
        auto again = parse_recipe(write_recipe(*parsed.recipe), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->rules[0].region == "Whole picture: sideways");

        // A game's own region of the same name is looked up first.
        Regions mine{ { "Whole picture: sideways", Region(Target::PICTURE, 4, 5) } };
        auto theirs = parse_recipe(write_recipe(*parsed.recipe), mine);
        REQUIRE(theirs.recipe);
        CHECK(theirs.recipe->rules[0].range.first == 4);

        FakeMemory mem;
        Engine engine;
        engine.set_recipe(*parsed.recipe);
        engine.set_active(true);
        for (int i = 0; i < 10; i++)
            engine.on_frame(mem);
        CHECK(mem.of(Target::PICTURE)[picture::ShiftX] != 0);
        CHECK(std::all_of(engine.event_log().begin(), engine.event_log().end(),
                          [](const LoggedEvent &e) { return e.write.target == Target::PICTURE; }));
        CHECK(clear_chips(mem) > 0);
        CHECK(std::all_of(mem.of(Target::PICTURE).begin(), mem.of(Target::PICTURE).end(), [](uint8_t b) { return b == 0; }));
        CHECK(clear_chips(mem) == 0);
    }
}
