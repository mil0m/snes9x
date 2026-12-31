#include "cpu_chip.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <vector>

namespace corrupt
{

using namespace cpu;

namespace
{
constexpr const char *kPlaces = "In how many of the places where the game does that, of 256: 0 is a few (5%), 255 nearly all";

constexpr ChipSetting kSettings[OnePlaces] = {
    { "Sums: wrong by", "Adding and subtracting come out too high or too low: positions, speeds, distances, scores", 1, 2, true, 127 },
    { "Sums: in how many places", kPlaces, 3, 26 },
    { "Comparisons: wrong by", "The game compares with a number next to the right one: limits, walls and ends of lists are a bit off", 1, 2, true, 127 },
    { "Comparisons: in how many places", kPlaces, 3, 51 },
    { "Counting: wrong by", "Counting up or down in memory takes bigger steps, or none: timers, animations, ammunition", 1, 1, true, 127 },
    { "Counting: in how many places", kPlaces, 3, 13 },
    { "Products: wrong by", "Multiplying and dividing on the console's own calculator is off. Not every game uses it", 1, 2, true, 127 },
    { "Products: in how many places", kPlaces, 13, 255 },
    { "Wrong places", "Which places those are: each number is another arrangement, and another broken game", 1, 255 },
};
constexpr ChipHeading kHeadings[] = {
    { "What the processor gets wrong", SumsOff, ProductsPlaces },
    { "Where", Arrangement, Arrangement },
    { "One place at a time", OnePlaces, Count - 1 },
};

// The single places are all alike.
const std::vector<ChipSetting> &all_settings()
{
    static std::list<std::string> texts;
    static const std::vector<ChipSetting> all = [] {
        std::vector<ChipSetting> v(std::begin(kSettings), std::end(kSettings));
        for (size_t k = 1; k <= kOnePlaces; k++)
        {
            auto one = [&](const char *what) { return texts.emplace_back("One place " + std::to_string(k) + ": " + what).c_str(); };
            v.push_back({ one("wrong by"), "What the instruction there adds, compares, counts or multiplies is off by this. Nothing else is", 1, 8, true, 127 });
            v.push_back({ one("address, last two digits"), "Where: the address right after the instruction. Pictures of them: One Sum at a Time... on the Functions page" });
            v.push_back({ one("address, middle two digits"), "Where: the address right after the instruction, its middle two digits" });
            v.push_back({ one("address, first two digits"), "Where: the address right after the instruction, its first two digits: the bank" });
        }
        return v;
    }();
    return all;
}

uint32_t place_at(const CpuBytes &s, size_t i)
{
    return uint32_t(s[i + 1] | s[i + 2] << 8 | s[i + 3] << 16);
}
} // namespace

std::span<const ChipSetting> cpu_settings()
{
    return all_settings();
}

std::span<const ChipHeading> cpu_headings()
{
    return kHeadings;
}

const std::map<std::string, Region> &cpu_regions()
{
    static const std::map<std::string, Region> regions = [] {
        std::map<std::string, Region> r;
        for (uint32_t i = 0; i < kCpuBytes; i++)
            r.emplace(all_settings()[i].name, Region(Target::CPU, i, i));
        r.emplace("Every processor setting", Region(Target::CPU, 0, kCpuBytes - 1));
        return r;
    }();
    return regions;
}

std::string cpu_value_text(uint32_t offset, int value)
{
    int v = uint8_t(value), both = int(int8_t(v));
    if (offset >= kCpuBytes)
        return std::to_string(v);
    if (offset >= OnePlaces && (offset - OnePlaces) % 4)
    {
        char hex[8];
        snprintf(hex, sizeof hex, "$%02X", unsigned(v));
        return hex;
    }
    if (offset >= OnePlaces)
        return v ? std::to_string(std::abs(both)) + (both > 0 ? " too high" : " too low") : "right";
    if (offset == Arrangement)
        return v ? "arrangement " + std::to_string(v) : "the first arrangement";
    if (offset & 1)
        return v ? std::to_string((v * 100 + 128) / 256) + "% of the places" : "a few of the places";
    if (!v)
        return "right";
    std::string n = std::to_string(std::abs(both));
    if (offset == CountsOff)
        return both == -1 ? "doesn't count" : both < 0 ? std::to_string(-both - 1) + " the other way with every step" : n + " more with every step";
    return n + (both > 0 ? " too high" : " too low");
}

bool cpu_slips(const CpuBytes &s)
{
    for (size_t i = OnePlaces; i < Count; i += 4)
        if (s[i] && place_at(s, i))
            return true;
    return s[SumsOff] || s[ComparesOff] || s[CountsOff] || s[ProductsOff];
}

int cpu_slip(const CpuBytes &s, uint32_t pc, int kind)
{
    for (size_t i = OnePlaces; i < Count; i += 4)
        if (s[i] && place_at(s, i) == (pc & 0xFFFFFF))
            return int(int8_t(s[i]));
    size_t at = size_t(kind & 3) * 2;
    if (!s[at])
        return 0;
    uint32_t x = pc ^ (s[Arrangement] * 0x9E3779B9u + 0x5BD1E995u);
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    uint8_t places = s[at + 1] ? s[at + 1] : kFewPlaces;
    return (x & 0xFF) < places ? int(int8_t(s[at])) : 0;
}

CpuBytes cpu_after_crash(const CpuBytes &wore, CpuBytes now, bool gave_up)
{
    if (gave_up)
        return {};
    if (!cpu_slips(wore))
        return now;
    // The checkpoint may have single places a crash before this one took out.
    std::copy(wore.begin() + OnePlaces, wore.end(), now.begin() + OnePlaces);
    if (wore[SumsOff] || wore[ComparesOff] || wore[CountsOff] || wore[ProductsOff])
        now[Arrangement] = uint8_t(wore[Arrangement] + 1);
    else
        for (size_t i = Count; i > OnePlaces;)
            if (i -= 4; now[i] && place_at(now, i))
            {
                now[i] = 0;
                break;
            }
    return now;
}

} // namespace corrupt
