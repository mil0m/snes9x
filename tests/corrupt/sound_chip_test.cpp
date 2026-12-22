#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/memory_map.h"
#include "corrupt/picture_chip.h"
#include "corrupt/recipe_json.h"
#include "corrupt/sound_chip.h"

#include <cmath>
#include <set>

using namespace corrupt;

namespace
{
SoundBytes with(std::initializer_list<std::pair<int, int>> set)
{
    SoundBytes s{};
    for (auto [at, v] : set)
        s[size_t(at)] = uint8_t(v);
    return s;
}
SoundRegisters told(const SoundBytes &s, const SoundRegisters &game, double beat = 0, const std::vector<uint8_t> &have = {})
{
    return sound_registers(s.data(), game, beat, have);
}
int pitch_of(const SoundRegisters &r, int voice)
{
    return r[size_t(voice * 16 + 2)] | r[size_t(voice * 16 + 3)] << 8;
}
// A game with voices at pitch 0x1000, its own envelope, and an echo.
SoundRegisters game()
{
    SoundRegisters r{};
    for (size_t v = 0; v < 8; v++)
    {
        r[v * 16] = 60;
        r[v * 16 + 1] = 70;
        r[v * 16 + 3] = 0x10;
        r[v * 16 + 4] = uint8_t(v);
        r[v * 16 + 5] = 0x8E;
        r[v * 16 + 6] = 0x72;
    }
    r[0x0F] = 127;
    r[0x0D] = 40;
    r[0x2C] = 30;
    r[0x3C] = uint8_t(-30);
    r[0x4D] = 0x0F;
    r[0x7D] = 4;
    return r;
}
// The finished sound of a ramp: left is the sample's number, right minus it.
std::vector<int> finish(FinishedSound &f, const SoundBytes &s, int from, int n)
{
    std::vector<int> out;
    for (int i = from; i < from + n; i++)
    {
        int l = i, r = -i;
        f.process(s.data(), l, r);
        out.push_back(l);
    }
    return out;
}
} // namespace

TEST_SUITE("sound chip")
{
    TEST_CASE("the memory: 41 one-byte settings, named, explained, under headings, at the documented offsets")
    {
        CHECK(kSoundBytes == 41);
        CHECK(nominal_size(Target::SOUND) == kSoundBytes);
        CHECK(parse_target("sound") == Target::SOUND);
        CHECK_FALSE(can_crash(Target::SOUND));
        CHECK(is_chip(Target::SOUND));
        CHECK_FALSE(is_chip(Target::ARAM));
        CHECK(sound::Quieter == 4);
        CHECK(sound::Backwards == 12);
        CHECK(sound::Voice1Pitch == 13);
        CHECK(sound::Voice1Instrument == 21);
        CHECK(sound::Silenced == 29);
        CHECK(sound::NeverLetGo == 33);
        CHECK(sound::EchoVoices == 36);
        CHECK(sound::EchoTone == 40);
        CHECK(std::string(sound_settings()[sound::Voice1Instrument + 7].name) == "Voice 8: instrument");
        CHECK(std::string(sound_settings()[sound::EchoTime].name) == "Echo: time");
        CHECK(fixed_map(Target::SOUND, kSoundBytes).size() == kSoundBytes);
    }

    TEST_CASE("both chips: every setting is explained, every value has words, headings cover them once, names differ")
    {
        std::set<std::string> names;
        for (auto t : { Target::PICTURE, Target::SOUND })
        {
            auto settings = chip_settings(t);
            REQUIRE(settings.size() == nominal_size(t));
            for (uint32_t i = 0; i < settings.size(); i++)
            {
                auto &s = settings[i];
                CAPTURE(s.name);
                CHECK(names.insert(s.name).second);
                CHECK(std::string(s.about).size() > 10);
                CHECK(s.lowest <= s.highest);
                CHECK(s.lowest >= (s.both_ways ? -128 : 0));
                CHECK(s.highest <= (s.both_ways ? 127 : 255));
                CHECK(chip_value_text(t, i, 0) == "as the game set it");
                for (int v = 1; v < 256; v++)
                    CHECK_FALSE(chip_value_text(t, i, v).empty());
                auto it = chip_regions(t).find(s.name);
                REQUIRE(it != chip_regions(t).end());
                CHECK(it->second.first == i);
                CHECK(it->second.last == i);
            }
            uint32_t next = 0;
            for (auto &h : chip_headings(t))
            {
                CHECK(h.first == next);
                next = h.last + 1;
            }
            CHECK(next == settings.size());
        }
        for (auto &[name, where] : picture_regions())
            CHECK_FALSE(sound_regions().count(name));
        CHECK(chip_settings(Target::WRAM).empty());
        CHECK(find_chip_region("Echo")->target == Target::SOUND);
        CHECK(find_chip_region("Slabs")->target == Target::PICTURE);
        CHECK(find_chip_region("nothing") == nullptr);
    }

    TEST_CASE("values in words")
    {
        auto text = [](int at, int v) { return chip_value_text(Target::SOUND, uint32_t(at), v); };
        CHECK(text(sound::Pitch, 8) == "1 semitone up");
        CHECK(text(sound::Pitch, 256 - 12) == "1.5 semitones down");
        CHECK(text(sound::Pitch, -12) == "1.5 semitones down");
        CHECK(text(sound::Voice1Pitch + 3, 96) == "an octave up");
        CHECK(text(sound::Voice1Instrument, 1) == "1 instrument further on");
        CHECK(text(sound::Silenced, 1 | 4 | 16) == "voices 1, 3 and 5");
        CHECK(text(sound::Silenced, 255) == "all eight voices");
        CHECK(text(sound::BentByNeighbour, 1) == "none (voice 1 has none before it)");
        CHECK(text(sound::EchoTime, 15) == "after 240 ms");
        CHECK(text(sound::Quieter, 255) == "silent");
        CHECK(text(sound::Backwards, 25) == "slices of 100 ms");
        CHECK(text(sound::WobbleSpeed, 8) == "1 swing a second");
        CHECK(chip_value_text(Target::PICTURE, picture::Lean, 250) == "6 to the left");
        CHECK(chip_value_text(Target::PICTURE, picture::Mode, 8) == "mode 7");
        CHECK(chip_value_text(Target::PICTURE, picture::ShiftX, 1) == "1 pixel right");
        CHECK(chip_shown_value(Target::SOUND, sound::Pitch, 255) == -1);
        CHECK(chip_shown_value(Target::SOUND, sound::Quieter, 255) == 255);
    }

    TEST_CASE("with every setting 0 the second chip is told what the game said")
    {
        CHECK(told({}, game(), 0.3) == game());
    }

    TEST_CASE("pitch: one voice, all of them, out of tune, a wobble; never past what the chip takes")
    {
        auto up = told(with({ { sound::Voice1Pitch + 2, 96 } }), game());
        CHECK(pitch_of(up, 2) == 0x2000);
        CHECK(pitch_of(up, 1) == 0x1000);
        auto down = told(with({ { sound::Pitch, 256 - 96 } }), game());
        for (int v = 0; v < 8; v++)
            CHECK(pitch_of(down, v) == 0x0800);
        CHECK(pitch_of(told(with({ { sound::Pitch, 127 }, { sound::Voice1Pitch, 127 } }), game()), 0) == 0x3FFF);
        auto sour = told(with({ { sound::OutOfTune, 16 } }), game());
        std::set<int> pitches;
        for (int v = 0; v < 8; v++)
        {
            pitches.insert(pitch_of(sour, v));
            CHECK(std::abs(std::log2(pitch_of(sour, v) / 4096.0) * 12) <= 1.01); // a semitone at most
        }
        CHECK(pitches.size() == 8);
        auto wobble = with({ { sound::WobbleAmount, 32 } });
        CHECK(pitch_of(told(wobble, game(), 0), 0) == 0x1000);
        CHECK(pitch_of(told(wobble, game(), 0.25), 0) == int(std::lround(4096 * std::exp2(2 / 12.0))));
        CHECK(wobble_rate(wobble.data()) == 5.0);
        CHECK(wobble_rate(with({ { sound::WobbleSpeed, 16 } }).data()) == 2.0);
    }

    TEST_CASE("an instrument is one the game has: the list finds the real ones, and a voice steps through it")
    {
        std::vector<uint8_t> ram(0x10000, 0);
        auto entry = [&](int n, int start, int loop) {
            size_t at = size_t(0x300 + n * 4);
            ram[at] = uint8_t(start), ram[at + 1] = uint8_t(start >> 8);
            ram[at + 2] = uint8_t(loop), ram[at + 3] = uint8_t(loop >> 8);
        };
        auto sample = [&](int at, int blocks, bool loops) {
            for (int b = 0; b < blocks; b++)
            {
                ram[size_t(at + b * 9)] = uint8_t(0xB0 | (b + 1 == blocks ? (loops ? 3 : 1) : 0));
                ram[size_t(at + b * 9 + 1)] = 0x74;
            }
        };
        sample(0x1000, 3, true);
        sample(0x2000, 2, false);
        sample(0x3000, 2, true);
        entry(0, 0x1000, 0x1009);
        entry(1, 0x1000, 0x1009); // the same sound again
        entry(2, 0x2000, 0x7777); // never loops, so where to doesn't matter
        entry(3, 0x3000, 0x3005); // starts again in the middle of a block
        entry(4, 0x4000, 0x4000); // nothing there, for a long while, and then another sound's bytes
        sample(0x5000, 1, true);
        entry(9, 0x5000, 0x5000);
        auto have = instruments(ram.data(), 3);
        CHECK(have == std::vector<uint8_t>{ 0, 2, 9 });

        // Past the first sound the bytes are sounds, not entries, whatever they look like.
        sample(0x330, 1, true);
        entry(10, 0x330, 0x330);
        entry(20, 0x3000, 0x3000);
        CHECK(instruments(ram.data(), 3) == std::vector<uint8_t>{ 0, 2, 9, 10 });

        CHECK_FALSE(changes_instruments(SoundBytes{}.data()));
        auto two = with({ { sound::Voice1Instrument, 1 }, { sound::Voice1Instrument + 1, 1 }, { sound::Voice1Instrument + 2, 2 } });
        CHECK(changes_instruments(two.data()));
        auto r = told(two, game(), 0, have);
        CHECK(r[4] == 2);           // voice 1 played 0
        CHECK(r[16 + 4] == 2);      // voice 2 played 1, which isn't listed: the next one
        CHECK(r[32 + 4] == 0);      // voice 3 played 2: two on, round the end
        CHECK(told(two, game(), 0, {})[4] == 0); // none known: as it was
    }

    TEST_CASE("bits, notes and noise")
    {
        auto r = told(with({ { sound::Silenced, 0x81 }, { sound::AsNoise, 2 }, { sound::NoisePitch, 200 }, { sound::BentByNeighbour, 3 } }), game());
        CHECK(r[0] == 0);
        CHECK(r[1] == 0);
        CHECK(r[16] == 60 * 3 / 8); // a hiss is louder than an instrument: turned down
        CHECK(r[32] == 60);
        CHECK(r[0x70] == 0);
        CHECK(r[0x3D] == 2);
        CHECK(r[0x6C] == 31);
        CHECK(r[0x2D] == 2);
        auto g = game();
        g[0x5C] = 0xFF;
        CHECK(told(with({ { sound::NeverLetGo, 0x0F } }), g)[0x5C] == 0xF0);
        r = told(with({ { sound::SlowStart, 15 }, { sound::DieAway, 20 } }), game());
        CHECK(r[5] == 0x80);
        CHECK(r[6] == (0xE0 | 20));
        g = game();
        g[5] = 0x00; // a voice whose loudness the game drives by hand
        g[7] = 64; // held at half
        r = told(with({ { sound::SlowStart, 3 } }), g);
        CHECK((r[5] & 0x80) != 0);
        CHECK(r[0] == 60 * 64 / 127); // half as loud still
        g[7] = 0xB2; // falling
        r = told(with({ { sound::SlowStart, 3 } }), g);
        CHECK(r[0] == 60);
        CHECK(r[6] == (0xE0 | 0x12));
    }

    TEST_CASE("echo: a game without one gets one; what comes back always dies out")
    {
        SoundRegisters none = game();
        for (int at : { 0x0D, 0x2C, 0x3C, 0x4D, 0x7D, 0x0F })
            none[size_t(at)] = 0;
        none[0x6C] = 0x20; // echo writes off
        auto r = told(with({ { sound::EchoLoudness, 100 } }), none);
        CHECK(r[0x2C] == 100);
        CHECK(r[0x4D] == 0xFF);
        CHECK((r[0x6C] & 0x20) == 0);
        CHECK(r[0x7D] != 0);
        CHECK(r[0x0F] != 0);
        // One the game has keeps its voices and its turned over side.
        r = told(with({ { sound::EchoLoudness, 200 } }), game());
        CHECK(r[0x4D] == 0x0F);
        CHECK(int8_t(r[0x2C]) == 127);
        CHECK(int8_t(r[0x3C]) == -127);
        CHECK(told(with({ { sound::EchoVoices, 0xFF } }), game())[0x4D] == 0xF0);
        CHECK(told(with({ { sound::EchoTime, 99 } }), game())[0x7D] == 15);

        for (int tone = 0; tone <= 5; tone++)
            for (int back : { 1, 60, 127, 128, 200, 255 })
            {
                CAPTURE(tone);
                CAPTURE(back);
                r = told(with({ { sound::EchoTone, tone }, { sound::EchoComesBack, back } }), game());
                double gain = 0;
                for (size_t i = 0; i < 8; i++)
                    gain += std::abs(int8_t(r[0x0F + i * 16])) / 128.0;
                CHECK(gain * std::abs(int8_t(r[0x0D])) / 128.0 <= 0.951);
            }
    }

    TEST_CASE("the finished sound: with every setting 0 it goes through untouched")
    {
        FinishedSound f;
        SoundBytes s{};
        for (int v : { 0, 1, -1, 32767, -32768, 1234 })
        {
            int l = v, r = -v / 2;
            f.process(s.data(), l, r);
            CHECK(l == v);
            CHECK(r == -v / 2);
        }
    }

    TEST_CASE("the finished sound: sides, quieter, coarse")
    {
        auto one = [](std::initializer_list<std::pair<int, int>> set, int l, int r) {
            FinishedSound f;
            f.process(with(set).data(), l, r);
            return std::pair{ l, r };
        };
        CHECK(one({ { sound::Sides, 1 } }, 100, 40) == std::pair{ 40, 100 });
        CHECK(one({ { sound::Sides, 2 } }, 100, 40) == std::pair{ 70, 70 });
        CHECK(one({ { sound::Sides, 3 } }, 100, 40) == std::pair{ 30, 30 });
        CHECK(one({ { sound::Quieter, 255 } }, 30000, -30000) == std::pair{ 0, 0 });
        CHECK(one({ { sound::CoarseSteps, 8 } }, 1000, -1000) == std::pair{ 768, -768 });
        FinishedSound f;
        auto held = finish(f, with({ { sound::CoarseSpeed, 3 } }), 100, 8);
        CHECK(held == std::vector<int>{ 100, 100, 100, 100, 104, 104, 104, 104 });
    }

    TEST_CASE("the finished sound: muffled keeps the low, thin keeps the high")
    {
        auto kept = [](std::initializer_list<std::pair<int, int>> set, double hz) {
            FinishedSound f;
            auto s = with(set);
            double in = 0, out = 0;
            for (int i = 0; i < 16000; i++)
            {
                int l = int(10000 * std::sin(6.283185307 * hz * i / kSoundRate)), r = l;
                double was = l;
                f.process(s.data(), l, r);
                if (i > 4000)
                    in += was * was, out += double(l) * l;
            }
            return std::sqrt(out / in);
        };
        CHECK(kept({ { sound::Muffled, 160 } }, 100) > 0.8);
        CHECK(kept({ { sound::Muffled, 160 } }, 6000) < 0.05);
        CHECK(kept({ { sound::Thin, 160 } }, 100) < 0.1);
        CHECK(kept({ { sound::Thin, 160 } }, 8000) > 0.7);
        CHECK(kept({ { sound::Muffled, 1 } }, 1000) > 0.95); // the first step is barely there
    }

    TEST_CASE("the finished sound: stutter plays a slice twice, backwards turns each round, and both keep time")
    {
        constexpr int kSlice = 2 * 128; // 8 ms
        FinishedSound f;
        auto out = finish(f, with({ { sound::Stutter, 2 } }), 1000, 4 * kSlice);
        int mid = kSlice / 2; // away from the slices' faded edges
        CHECK(out[size_t(mid)] == 1000 + mid);
        CHECK(out[size_t(kSlice + mid)] == 1000 + mid); // again
        CHECK(out[size_t(2 * kSlice + mid)] == 1000 + 2 * kSlice + mid); // and back in time
        CHECK(out[size_t(3 * kSlice + mid)] == 1000 + 2 * kSlice + mid);
        FinishedSound b;
        out = finish(b, with({ { sound::Backwards, 2 } }), 1000, 3 * kSlice);
        CHECK(out[size_t(mid)] == 0); // nothing before the first
        CHECK(out[size_t(kSlice + mid)] == 1000 + kSlice - 1 - mid);
        CHECK(out[size_t(2 * kSlice + mid)] == 1000 + 2 * kSlice - 1 - mid);
        // Off again: straight through.
        CHECK(finish(b, {}, 5, 3) == std::vector<int>{ 5, 6, 7 });
    }

    TEST_CASE("nothing makes the sound leave 16 bits, whatever the settings")
    {
        Rng rng(93);
        FinishedSound f;
        bool ok = true;
        for (int round = 0; round < 60; round++)
        {
            SoundBytes s{};
            for (auto &b : s)
                b = rng.chance(0.5) ? uint8_t(rng.range(0, 255)) : 0;
            for (int i = 0; i < 1500; i++)
            {
                int l = int(rng.range(-32768, 32767)), r = int(rng.range(-32768, 32767));
                f.process(s.data(), l, r);
                ok = ok && l >= -32768 && l <= 32767 && r >= -32768 && r <= 32767;
            }
        }
        CHECK(ok);
    }

    TEST_CASE("a recipe names a setting, and a random value may go below 0")
    {
        auto p = parse_recipe(R"({"format":1,"name":"x","seed":1,"rules":[
            {"name":"a","range":"Voice 3: pitch","op":{"type":"random","min":-8,"max":8},"when":{"every_frames":5}}]})", {});
        REQUIRE(p.recipe);
        CHECK(p.recipe->rules[0].range.target == Target::SOUND);
        CHECK(p.recipe->rules[0].range.first == sound::Voice1Pitch + 2);
        FakeMemory mem;
        CHECK_FALSE(validate_rule(p.recipe->rules[0], mem));
        auto bad = p.recipe->rules[0];
        bad.op.min = -129;
        CHECK(validate_rule(bad, mem));
        // And it comes back out as it went in.
        auto again = parse_recipe(write_recipe(*p.recipe), {});
        REQUIRE(again.recipe);
        CHECK(again.recipe->rules[0].region == "Voice 3: pitch");
        CHECK(again.recipe->rules[0].op.min == -8);
        CHECK_FALSE(parse_recipe(R"({"format":1,"name":"x","seed":1,"rules":[
            {"name":"a","target":"picture","range":"Echo","op":{"type":"random"},"when":{"every_frames":5}}]})", {}).recipe);
    }

    TEST_CASE("clear_chips puts both chips back and nothing else")
    {
        FakeMemory mem;
        mem.write(Target::SOUND, sound::Pitch, 5);
        mem.write(Target::PICTURE, picture::Lean, 5);
        mem.write(Target::ARAM, 7, 5);
        CHECK(clear_chips(mem) == 2);
        CHECK(mem.read(Target::SOUND, sound::Pitch) == 0);
        CHECK(mem.read(Target::PICTURE, picture::Lean) == 0);
        CHECK(mem.read(Target::ARAM, 7) == 5);
        CHECK(clear_chips(mem) == 0);
    }
}
