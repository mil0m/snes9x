#include "chips.h"
#include "cpu_chip.h"
#include "picture_chip.h"
#include "sound_chip.h"

#include <algorithm>
#include <cstdlib>

namespace corrupt
{

namespace
{

using namespace picture;

constexpr ChipHeading kPictureHeadings[] = {
    { "Whole picture", ShiftX, ShiftY },
    { "Layers and sprites: place", Bg1X, SpritesY },
    { "Bent out of shape", SlabAmount, Stretch },
    { "How it is drawn", Mode, Mosaic },
    { "Layers: what they draw", Bg1Source, TileSize },
    { "Sprites: how they look", SpriteSize, SpriteTiles },
    { "Mode 7", M7Zoom, M7Mirror },
    { "More bends", WaveTall, Mirror },
    { "What things are drawn from", SpriteNear, LayerFar },
};

std::string count(int n, const char *one, const char *many = nullptr)
{
    return std::to_string(n) + " " + (n == 1 ? one : many ? many : (std::string(one) + "s").c_str());
}

std::string layers_text(int bits, bool sprites)
{
    std::string s;
    for (int n = 0; n < 4; n++)
        if (bits >> n & 1)
            s += (s.empty() ? "layer " : ", layer ") + std::to_string(n + 1);
    if (sprites && (bits & 16))
        s += s.empty() ? "sprites" : ", sprites";
    return s.empty() ? "nothing" : s;
}

std::string picture_value_text(uint32_t offset, int value)
{
    int v = uint8_t(value), both = int(int8_t(v));
    if (offset >= kPictureBytes || v == 0)
        return "as the game set it";
    auto way = [&](const char *up, const char *down) {
        return std::to_string(std::abs(both)) + (both > 0 ? std::string(" ") + up : std::string(" ") + down);
    };
    if (offset >= ShiftX && offset <= SpritesY)
        return count(v, "pixel") + (offset % 2 == 0 ? " right" : " down");
    if (offset >= Bg1Source && offset <= Bg4Source)
        return "layer " + std::to_string((v - 1) % 4 + 1) + "'s";
    if (offset >= Bg1Tiles && offset <= Bg4Tiles)
        return std::to_string((v & 7) * 8) + " KB further on";
    if (offset >= Bg1Map && offset <= Bg4Map)
        return std::to_string((v & 31) * 2) + " KB further on";
    switch (offset)
    {
    case SlabAmount: return "up to " + count(v, "pixel") + " to each side";
    case SlabHeight: return count(v, "line") + " high";
    case SlabPattern: return "arrangement " + std::to_string(v);
    case Lean: return way("to the right", "to the left");
    case WaveAmount: return count(v, "pixel") + " to each side";
    case WaveLength: return count(v, "line") + " long";
    case WavePhase: return std::to_string(v * 360 / 256) + "° along";
    case WaveTall: return count(v, "row") + " up and down";
    case UpsideDown: return v & 1 ? "upside down" : "the right way up";
    case Mirror: return v & 1 ? "right to left" : "the right way round";
    case SpriteNear:
    case LayerNear: return std::to_string(v * int(kNearStep)) + " bytes further on";
    case SpriteFar:
    case LayerFar: return std::to_string(v * int(kFarStep / 1024)) + " KB further on";
    case Stretch: return way("steps squeezed", "steps stretched");
    case Mode: return "mode " + std::to_string((v - 1) & 7);
    case MainLayers:
    case SubLayers: return "turned around for " + layers_text(v, true);
    case TileSize: return "turned around for " + layers_text(v, false);
    case Mosaic: return "blocks of " + std::to_string((v - 1) % 15 + 2) + " pixels";
    case SpriteSize: return "size pair " + std::to_string(((v - 1) & 7) + 1) + " of 8";
    case M7Zoom: return way("steps in", "steps out");
    case M7Turn: return "turned " + std::to_string(v * 360 / 256) + "°";
    case M7Lean: return way("steps one way", "steps the other way");
    case M7Mirror: return (v & 3) == 1 ? "sideways" : (v & 3) == 2 ? "upside down" : (v & 3) == 3 ? "both ways" : "not mirrored";
    }
    return std::to_string(v);
}

} // namespace

std::span<const ChipSetting> chip_settings(Target t)
{
    return t == Target::PICTURE ? picture_settings() : t == Target::SOUND ? sound_settings() : t == Target::CPU ? cpu_settings() : std::span<const ChipSetting>{};
}

std::span<const ChipHeading> chip_headings(Target t)
{
    return t == Target::PICTURE ? std::span<const ChipHeading>(kPictureHeadings)
           : t == Target::SOUND ? sound_headings()
           : t == Target::CPU   ? cpu_headings()
                                : std::span<const ChipHeading>{};
}

const std::map<std::string, Region> &chip_regions(Target t)
{
    static const std::map<std::string, Region> none;
    return t == Target::PICTURE ? picture_regions() : t == Target::SOUND ? sound_regions() : t == Target::CPU ? cpu_regions() : none;
}

const Region *find_chip_region(const std::string &name)
{
    for (auto t : { Target::PICTURE, Target::SOUND, Target::CPU })
        if (auto it = chip_regions(t).find(name); it != chip_regions(t).end())
            return &it->second;
    return nullptr;
}

std::string chip_value_text(Target t, uint32_t offset, int value)
{
    return t == Target::CPU ? cpu_value_text(offset, value) : t == Target::SOUND ? sound_value_text(offset, value) : picture_value_text(offset, value);
}

int chip_shown_value(Target t, uint32_t offset, uint8_t byte)
{
    auto settings = chip_settings(t);
    return offset < settings.size() && settings[offset].both_ways ? int(int8_t(byte)) : int(byte);
}

size_t clear_chips(MemoryAccess &mem)
{
    size_t wrote = 0;
    for (auto t : { Target::PICTURE, Target::SOUND, Target::CPU })
        for (uint32_t i = 0, n = uint32_t(mem.size(t)); i < n; i++)
            if (mem.read(t, i))
            {
                mem.write(t, i, 0);
                wrote++;
            }
    return wrote;
}

} // namespace corrupt
