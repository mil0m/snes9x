#include "sound_chip.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <set>

namespace corrupt
{

namespace
{

using namespace sound;

constexpr double kTurn = 6.283185307179586;

// clang-format off
constexpr ChipSetting kSettings[kSoundBytes] = {
    { "Whole sound: pitch", "Everything higher (above 0) or lower (below 0), 8 steps to a semitone", -32, 32, true, 127 },
    { "Whole sound: out of tune", "Bends each voice its own way, up to this many sixteenths of a semitone: 8 is sour, 48 is a broken toy", 4, 48 },
    { "Wobble: how far", "Every note swings up and down, up to this many sixteenths of a semitone", 4, 48 },
    { "Wobble: speed", "How fast it swings, 8 steps to one swing a second; 0 is 5 swings a second", 4, 96 },
    { "Whole sound: quieter", "Turns everything down; 255 is silent", 32, 200 },
    { "Left and right", "1 swaps them, 2 plays the same in both, 3 plays only what differs between them", 1, 3, false, 3 },
    { "Muffled", "Takes the high sounds away, as if under water: the more, the deeper", 60, 200 },
    { "Thin", "Takes the low sounds away, as if from a tiny radio: the more, the thinner", 60, 200 },
    { "Coarse: steps", "Fewer steps of loudness: 1 to 14, from a little rough to almost only noise", 7, 12, false, 14 },
    { "Coarse: speed", "Fewer samples a second: each is held for this many more", 2, 24, false, 64 },
    { "Robot", "Multiplies the sound with a tone, 8 Hz a step: 4 trembles, 20 talks like a robot", 4, 60 },
    { "Stutter", "Every other slice of sound plays the slice before again; slices of 4 milliseconds a step", 15, 80 },
    { "Backwards", "Plays each slice of sound backwards, one slice late; slices of 4 milliseconds a step", 25, 125 },
#define VOICE(n) { "Voice " #n ": pitch", "Voice " #n " alone higher (above 0) or lower (below 0), 8 steps to a semitone", -56, 56, true, 127 }
    VOICE(1), VOICE(2), VOICE(3), VOICE(4), VOICE(5), VOICE(6), VOICE(7), VOICE(8),
#undef VOICE
#define VOICE(n) { "Voice " #n ": instrument", "Voice " #n " plays another of the sounds the game has loaded: this many further on in its own list", 1, 24 }
    VOICE(1), VOICE(2), VOICE(3), VOICE(4), VOICE(5), VOICE(6), VOICE(7), VOICE(8),
#undef VOICE
    { "Voices silenced", "These voices make no sound: 1, 2, 4, 8, 16, 32, 64, 128 for voices 1 to 8; add them up", 1, 255 },
    { "Voices as noise", "These voices hiss instead of playing their instrument: a bit a voice, as for Voices silenced", 1, 255 },
    { "Noise: pitch", "1 to 31: how high the hiss is, whatever the game chose", 8, 31, false, 31 },
    { "Voices bent by the one before", "These voices' pitch follows what the voice before them plays, which growls and rings: a bit a voice (voice 1 has none before it)", 2, 254 },
    { "Notes never let go", "These voices' notes ring on until their next one, in games that end them: a bit a voice, as for Voices silenced", 1, 255 },
    { "Notes: slow start", "1 to 15: notes swell up instead of starting at once; 15 takes 4 seconds", 5, 12, false, 15 },
    { "Notes: die away", "1 to 31: notes fade while they are held; 31 is a pluck", 14, 28, false, 31 },
    { "Echo on voices", "Turns the echo around for these voices, on where it was off: a bit a voice, as for Voices silenced", 1, 255 },
    { "Echo: loudness", "1 to 127: how loud the echo is, whatever the game chose. A game without an echo gets one, on every voice", 30, 110, false, 127 },
    { "Echo: time", "1 to 15: how long until the echo comes, 16 milliseconds a step", 3, 15, false, 15 },
    { "Echo: comes back", "1 to 127: how much of the echo echoes again. It always dies out in the end", 40, 120, false, 127 },
    { "Echo: tone", "1 muffled, 2 thin, 3 hollow, 4 scrambled", 1, 4, false, 4 },
};
constexpr ChipHeading kHeadings[] = {
    { "Whole sound", Pitch, Backwards },
    { "Voices", Voice1Pitch, BentByNeighbour },
    { "Notes", NeverLetGo, DieAway },
    { "Echo", EchoVoices, EchoTone },
};
// clang-format on

// The chip's registers (SPC_DSP.h's names): global ones, and a voice's within its 16.
enum
{
    rFlags = 0x6C, rFeedback = 0x0D, rBent = 0x2D, rNoise = 0x3D, rEchoOn = 0x4D, rEchoTime = 0x7D,
    rEchoLeft = 0x2C, rEchoRight = 0x3C, rKeyOff = 0x5C, rFilter = 0x0F,
    vLeft = 0, vRight, vPitchLow, vPitchHigh, vInstrument, vAttack, vSustain, vGain,
};

int as_signed(uint8_t v)
{
    return int(int8_t(v));
}

std::string plural(int n, const char *one)
{
    return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
}

std::string trimmed(double v, int decimals)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%.*f", decimals, v);
    std::string s = buf;
    if (s.find('.') != std::string::npos)
    {
        while (s.back() == '0')
            s.pop_back();
        if (s.back() == '.')
            s.pop_back();
    }
    return s;
}

std::string semitones(double n)
{
    std::string s = trimmed(n, 2);
    return s + (s == "1" ? " semitone" : " semitones");
}

std::string up_or_down(int eighths)
{
    double n = std::abs(eighths) / 8.0;
    std::string how = std::abs(eighths) == 96 ? "an octave" : semitones(std::round(n * 10) / 10);
    return how + (eighths > 0 ? " up" : " down");
}

std::string voices_text(int bits)
{
    if ((bits & 0xFF) == 0xFF)
        return "all eight voices";
    std::vector<int> list;
    for (int v = 0; v < kVoices; v++)
        if (bits >> v & 1)
            list.push_back(v + 1);
    std::string s = list.size() == 1 ? "voice " : "voices ";
    for (size_t i = 0; i < list.size(); i++)
        s += (i == 0 ? "" : i + 1 == list.size() ? " and " : ", ") + std::to_string(list[i]);
    return s;
}

// Which way, and how much of it, each voice goes out of tune. Fixed, so the same value always
// sounds the same; no two voices are alike.
constexpr double kDetune[kVoices] = { 1.0, -0.72, 0.44, -1.0, 0.83, -0.31, 0.6, -0.88 };

// How the echo is filtered, for Echo: tone 1 to 4.
constexpr int8_t kTones[4][8] = {
    { 16, 16, 16, 16, 16, 16, 16, 15 },    // muffled: the average of eight
    { 80, -72, 0, 0, 0, 0, 0, 0 },         // thin: only what changes
    { 64, 0, 0, 0, 0, 0, 0, 63 },          // hollow: two of them, seven samples apart
    { 34, -52, 27, -18, 44, -35, 22, -20 } // scrambled
};

} // namespace

std::span<const ChipSetting> sound_settings()
{
    return kSettings;
}

std::span<const ChipHeading> sound_headings()
{
    return kHeadings;
}

const std::map<std::string, Region> &sound_regions()
{
    static const std::map<std::string, Region> regions = [] {
        std::map<std::string, Region> r;
        for (uint32_t i = 0; i < kSoundBytes; i++)
            r.emplace(kSettings[i].name, Region(Target::SOUND, i, i));
        auto group = [&](const char *name, uint32_t first, uint32_t last) {
            r.emplace(name, Region(Target::SOUND, first, last));
        };
        group("Every sound setting", 0, kSoundBytes - 1);
        group("Whole sound", Pitch, Backwards);
        group("Voices: pitch", Voice1Pitch, Voice1Pitch + 7);
        group("Voices: instrument", Voice1Instrument, Voice1Instrument + 7);
        group("Notes", NeverLetGo, DieAway);
        group("Echo", EchoLoudness, EchoTone);
        return r;
    }();
    return regions;
}

std::string sound_value_text(uint32_t offset, int value)
{
    if (offset >= kSoundBytes || uint8_t(value) == 0)
        return "as the game set it";
    int v = uint8_t(value);
    if (offset == Pitch || (offset >= Voice1Pitch && offset < Voice1Instrument))
        return up_or_down(as_signed(uint8_t(value)));
    if (offset >= Voice1Instrument && offset < Silenced)
        return plural(v, "instrument") + " further on";
    switch (offset)
    {
    case OutOfTune: return "up to " + semitones(v / 16.0) + " off";
    case WobbleAmount: return semitones(v / 16.0) + " up and down";
    case WobbleSpeed: return trimmed(v / 8.0, 1) + (v == 8 ? " swing a second" : " swings a second");
    case Quieter: return v == 255 ? "silent" : trimmed(100.0 * (255 - v) / 255.0, 0) + " % as loud";
    case Sides: return v == 1 ? "swapped" : v == 2 ? "the same in both" : "only what differs";
    case Muffled: return "nothing above " + trimmed(std::round(12000 * std::exp2(-v / 40.0) / 10) * 10, 0) + " Hz";
    case Thin: return "nothing below " + trimmed(std::round(80 * std::exp2(v / 42.0) / 10) * 10, 0) + " Hz";
    case CoarseSteps: return plural(1 << (16 - std::min(v, 14)), "step") + " of loudness";
    case CoarseSpeed: return trimmed(std::round(kSoundRate / 100.0 / (v + 1)) * 100, 0) + " samples a second";
    case Robot: return "a tone of " + std::to_string(v * 8) + " Hz";
    case Stutter:
    case Backwards: return "slices of " + std::to_string(v * 4) + " ms";
    case Silenced:
    case AsNoise:
    case NeverLetGo: return voices_text(v);
    case BentByNeighbour: return v == 1 ? "none (voice 1 has none before it)" : voices_text(v & 0xFE);
    case EchoVoices: return "turned around for " + voices_text(v);
    case NoisePitch: return std::to_string(std::min(v, 31)) + " of 31";
    case SlowStart: return std::to_string(std::min(v, 15)) + " of 15";
    case DieAway: return std::to_string(std::min(v, 31)) + " of 31";
    case EchoLoudness: return trimmed(100.0 * std::min(v, 127) / 127.0, 0) + " %";
    case EchoTime: return "after " + std::to_string(std::min(v, 15) * 16) + " ms";
    case EchoComesBack: return trimmed(100.0 * std::min(v, 127) / 128.0, 0) + " % echoes again";
    case EchoTone:
    {
        static const char *const names[] = { "muffled", "thin", "hollow", "scrambled" };
        return names[(v - 1) % 4];
    }
    }
    return std::to_string(v);
}

std::vector<uint8_t> instruments(const uint8_t *ram, uint8_t directory)
{
    std::vector<uint8_t> list;
    std::set<uint32_t> seen;
    uint32_t base = uint32_t(directory) << 8;
    // The list has no length of its own. Where the first sound after it starts, it has ended:
    // reading on would take the sounds' own bytes for entries.
    uint32_t end = base + 256 * 4;
    for (uint32_t n = 0; n < 256 && base + n * 4 < end; n++)
    {
        uint32_t entry = (base + n * 4) & 0xFFFF;
        auto word = [&](uint32_t at) { return uint32_t(ram[at & 0xFFFF] | ram[(at + 1) & 0xFFFF] << 8); };
        uint32_t start = word(entry), loop = word(entry + 2);
        // A sample is blocks of 9 bytes, the last one marked, and it starts again at a block of
        // its own (or never does). Anything else would play as noise.
        if (start < 0x200 || seen.count(start))
            continue;
        uint32_t at = start;
        bool ends = false, loops = false, sounds = false;
        int empty = 0; // blocks of nothing but zeros in a row: memory nobody filled, not a sound
        for (int blocks = 0; blocks < 4096 && at + 9 <= 0x10000; blocks++, at += 9)
        {
            uint8_t header = ram[at];
            if (header >> 4 > 12)
                break; // no encoder writes such a block
            bool any = false;
            for (int i = 1; i < 9; i++)
                any = any || ram[at + uint32_t(i)] != 0;
            sounds = sounds || any;
            empty = any || header ? 0 : empty + 1;
            if (empty == 16)
                break;
            if (header & 1)
            {
                ends = true;
                loops = header & 2;
                break;
            }
        }
        if (!ends || !sounds || (loops && (loop < start || loop > at || (loop - start) % 9 != 0)))
            continue;
        seen.insert(start);
        if (start > base)
            end = std::min(end, start);
        list.push_back(uint8_t(n));
    }
    return list;
}

double wobble_rate(const uint8_t *s)
{
    return s[WobbleSpeed] ? s[WobbleSpeed] / 8.0 : 5.0;
}

bool changes_instruments(const uint8_t *s)
{
    return std::any_of(s + Voice1Instrument, s + Voice1Instrument + kVoices, [](uint8_t v) { return v != 0; });
}

SoundRegisters sound_registers(const uint8_t *s, const SoundRegisters &game, double beat, const std::vector<uint8_t> &have)
{
    SoundRegisters r = game;
    double all = as_signed(s[Pitch]) / 8.0;
    if (s[WobbleAmount])
        all += s[WobbleAmount] / 16.0 * std::sin(kTurn * beat);
    for (int v = 0; v < kVoices; v++)
    {
        uint8_t *voice = &r[size_t(v) * 0x10];
        double bend = all + as_signed(s[Voice1Pitch + v]) / 8.0 + kDetune[v] * s[OutOfTune] / 16.0;
        if (bend != 0)
        {
            int pitch = (voice[vPitchLow] | voice[vPitchHigh] << 8) & 0x3FFF;
            pitch = std::clamp(int(std::lround(pitch * std::exp2(bend / 12.0))), 0, 0x3FFF);
            voice[vPitchLow] = uint8_t(pitch);
            voice[vPitchHigh] = uint8_t(pitch >> 8);
        }
        if (int n = s[Voice1Instrument + v]; n && !have.empty())
        {
            // From the one it plays; from the next after it when that one isn't in the list.
            auto it = std::lower_bound(have.begin(), have.end(), voice[vInstrument]);
            size_t from = size_t(it - have.begin());
            if (it == have.end() || *it != voice[vInstrument])
                n--;
            voice[vInstrument] = have[(from + size_t(n)) % have.size()];
        }
        if (s[SlowStart] || s[DieAway])
        {
            // Both need the chip's own envelope; one the game drives by hand (GAIN) gets a plain one.
            if (!(voice[vAttack] & 0x80))
            {
                // Held at a level: that level goes into the volume, or every note would be at full.
                if (int level = voice[vGain]; level < 0x80)
                    for (int side : { vLeft, vRight })
                        voice[side] = uint8_t(as_signed(voice[side]) * level / 127);
                // One that falls by itself keeps falling as fast.
                voice[vAttack] = 0x8F;
                voice[vSustain] = uint8_t(0xE0 | (voice[vGain] >= 0x80 && voice[vGain] < 0xC0 ? voice[vGain] & 0x1F : 0));
            }
            if (s[SlowStart])
                voice[vAttack] = uint8_t((voice[vAttack] & 0xF0) | (15 - std::min<int>(s[SlowStart], 15)));
            if (s[DieAway])
                voice[vSustain] = uint8_t(0xE0 | std::min<int>(s[DieAway], 31));
        }
        if (s[AsNoise] >> v & 1) // a hiss is at full swing all the time, some three times an instrument
            for (int side : { vLeft, vRight })
                voice[side] = uint8_t(as_signed(voice[side]) * 3 / 8);
        if (s[Silenced] >> v & 1)
            voice[vLeft] = voice[vRight] = 0;
    }
    r[rNoise] |= s[AsNoise];
    if (s[NoisePitch])
        r[rFlags] = uint8_t((r[rFlags] & 0xE0) | std::min<int>(s[NoisePitch], 31));
    r[rBent] ^= uint8_t(s[BentByNeighbour] & 0xFE);
    r[rKeyOff] &= uint8_t(~s[NeverLetGo]);

    // The echo. The second chip keeps it in a buffer of its own, so its length and place are free.
    r[rEchoOn] ^= s[EchoVoices];
    if (s[EchoLoudness])
    {
        if (!r[rEchoOn]) // a game without one: on every voice, with something to hear
            r[rEchoOn] = 0xFF;
        r[rFlags] &= uint8_t(~0x20);
        if (!(r[rEchoTime] & 0x0F))
            r[rEchoTime] = 8;
        bool filter = false;
        for (int i = 0; i < 8; i++)
            filter = filter || r[size_t(rFilter + i * 0x10)] != 0;
        if (!filter)
            r[rFilter] = 127;
        if (!r[rFeedback])
            r[rFeedback] = 40;
        uint8_t loud = uint8_t(std::min<int>(s[EchoLoudness], 127));
        r[rEchoLeft] = as_signed(r[rEchoLeft]) < 0 ? uint8_t(-loud) : loud; // a game may turn one side over
        r[rEchoRight] = as_signed(r[rEchoRight]) < 0 ? uint8_t(-loud) : loud;
    }
    if (s[EchoTime])
        r[rEchoTime] = uint8_t(std::min<int>(s[EchoTime], 15));
    if (s[EchoTone])
        for (int i = 0; i < 8; i++)
            r[size_t(rFilter + i * 0x10)] = uint8_t(kTones[(s[EchoTone] - 1) % 4][i]);
    if (s[EchoComesBack])
        r[rFeedback] = uint8_t(std::min<int>(s[EchoComesBack], 127));
    if (s[EchoLoudness] || s[EchoTone] || s[EchoComesBack])
    {
        // Never more back than the filter would let grow: at most 95 % of a loop comes round.
        int gain = 0;
        for (int i = 0; i < 8; i++)
            gain += std::abs(as_signed(r[size_t(rFilter + i * 0x10)]));
        int back = as_signed(r[rFeedback]);
        int most = gain ? int(0.95 * 128 * 128 / gain) : 127;
        r[rFeedback] = uint8_t(std::clamp(back, -std::min(most, 127), std::min(most, 127)));
    }
    return r;
}

void FinishedSound::reset()
{
    *this = {};
}

void FinishedSound::slices(const uint8_t *s, Pair &p)
{
    int want = (s[Stutter] ? s[Stutter] : s[Backwards]) * kSoundRate / 250; // 4 ms a step
    if (want != length)
    {
        length = want;
        at = 0;
        again = false;
        now.assign(size_t(length), {});
        before.assign(size_t(length), {});
    }
    if (!length)
        return;
    // A millisecond of fade at each edge, or every slice would start with a click.
    double edge = std::min({ 1.0, (at + 1) / 32.0, (length - at) / 32.0 });
    Pair out = p;
    if (s[Stutter] && again)
        out = before[size_t(at)];
    else
        now[size_t(at)] = p;
    if (s[Backwards])
    {
        if (s[Stutter]) // both: the slice played again is the one that goes backwards
            out = again ? before[size_t(length - 1 - at)] : p;
        else
            out = before[size_t(length - 1 - at)];
    }
    p.l = int(out.l * edge);
    p.r = int(out.r * edge);
    if (++at == length)
    {
        at = 0;
        if (!s[Stutter] || !again)
            std::swap(now, before);
        again = s[Stutter] && !again;
    }
}

void FinishedSound::process(const uint8_t *s, int &left, int &right)
{
    Pair p{ left, right };
    switch (s[Sides] ? std::min<int>(s[Sides], 3) : 0)
    {
    case 1: std::swap(p.l, p.r); break;
    case 2: p.l = p.r = (p.l + p.r) / 2; break;
    case 3: p.l = p.r = (p.l - p.r) / 2; break;
    }
    if (length || s[Stutter] || s[Backwards])
        slices(s, p);
    if (s[Robot])
    {
        tone += s[Robot] * 8.0 / kSoundRate;
        tone -= std::floor(tone);
        double by = std::sin(kTurn * tone);
        p.l = int(p.l * by);
        p.r = int(p.r * by);
    }
    if (s[CoarseSpeed])
    {
        if (hold <= 0)
        {
            held = p;
            hold = s[CoarseSpeed] + 1;
        }
        hold--;
        p = held;
    }
    else
        hold = 0;
    if (s[CoarseSteps])
    {
        int step = 1 << std::min<int>(s[CoarseSteps], 14);
        p.l = p.l / step * step;
        p.r = p.r / step * step;
    }
    // Two one-pole filters in a row each, so what is taken away is clearly gone.
    auto filter = [](double (&state)[2][2], double by, double *v, bool keep_low) {
        for (int side = 0; side < 2; side++)
            for (int i = 0; i < 2; i++)
            {
                state[side][i] += by * (v[side] - state[side][i]);
                v[side] = keep_low ? state[side][i] : v[side] - state[side][i];
            }
    };
    double v[2] = { double(p.l), double(p.r) };
    if (s[Muffled])
        filter(low, 1 - std::exp(-kTurn * 12000 * std::exp2(-s[Muffled] / 40.0) / kSoundRate), v, true);
    if (s[Thin])
        filter(high, 1 - std::exp(-kTurn * 80 * std::exp2(s[Thin] / 42.0) / kSoundRate), v, false);
    if (s[Quieter])
        for (double &x : v)
            x *= (255 - s[Quieter]) / 255.0;
    left = std::clamp(int(std::lround(v[0])), -32768, 32767);
    right = std::clamp(int(std::lround(v[1])), -32768, 32767);
}

} // namespace corrupt
