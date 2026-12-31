#include "picture_chip.h"

#include <algorithm>
#include <cmath>

namespace corrupt
{

namespace
{

using namespace picture;

// clang-format off
constexpr PictureSetting kSettings[kPictureBytes] = {
    { "Whole picture: sideways", "Rolls the drawn picture that many pixels to the right; what leaves at the right comes back at the left", 1, 255 },
    { "Whole picture: up and down", "Rolls the drawn picture that many lines down; what leaves at the bottom comes back at the top", 1, 223 },
    { "Layer 1: sideways", "Moves background layer 1 that many pixels to the right", 1, 255 },
    { "Layer 1: up and down", "Moves background layer 1 that many pixels down", 1, 255 },
    { "Layer 2: sideways", "Moves background layer 2 that many pixels to the right", 1, 255 },
    { "Layer 2: up and down", "Moves background layer 2 that many pixels down", 1, 255 },
    { "Layer 3: sideways", "Moves background layer 3 that many pixels to the right", 1, 255 },
    { "Layer 3: up and down", "Moves background layer 3 that many pixels down", 1, 255 },
    { "Layer 4: sideways", "Moves background layer 4 that many pixels to the right", 1, 255 },
    { "Layer 4: up and down", "Moves background layer 4 that many pixels down", 1, 255 },
    { "Sprites: sideways", "Moves every sprite that many pixels to the right", 1, 255 },
    { "Sprites: up and down", "Moves every sprite that many pixels down", 1, 255 },
    { "Slabs: how far", "Cuts the drawn picture into bands and rolls each sideways by up to this many pixels, sprites and all", 8, 96 },
    { "Slabs: height", "How many lines high each band is; 0 is 16", 4, 64 },
    { "Slabs: pattern", "Which way each band goes: every value is another arrangement", 0, 255 },
    { "Lean", "Each line of the drawn picture rolls a little more than the one above: above 0 leans right, below 0 left; past 40 or so the picture is hard to read", -40, 40, true, 127 },
    { "Wave: how far", "Bends the drawn picture into a wave, this many pixels to each side", 2, 32 },
    { "Wave: length", "How many lines one wave is; 0 is 32", 8, 120 },
    { "Wave: phase", "Where in the wave the top line is; adding to it every frame makes the wave travel", 0, 255 },
    { "Upside down", "Odd values turn the layers upside down, and the sprites with them", 1, 1 },
    { "Stretch", "Above 0 squeezes the picture up towards the top, below 0 stretches it downward", -96, 96, true, 127 },
    { "Mode", "1 to 8 draws in background mode 0 to 7, whatever the game chose: other colours, depths and layers", 1, 8 },
    { "Layers shown, main screen", "Turns layers' showing around: 1, 2, 4, 8 for layers 1 to 4, 16 for sprites; add them up", 1, 31 },
    { "Layers shown, second screen", "The same for the second screen, the one colours are mixed with", 1, 31 },
    { "Colour mixing", "Flips the colour math: 128 adds where it subtracted, 64 halves, 1 to 32 pick which layers take part", 1, 255 },
    { "Mosaic", "1 to 15: every layer in blocks of 2 to 16 pixels", 1, 15 },
    { "Layer 1 draws", "1 to 4: layer 1 draws that layer's map and tiles instead of its own", 2, 4 },
    { "Layer 2 draws", "1 to 4: layer 2 draws that layer's map and tiles instead of its own", 1, 4 },
    { "Layer 3 draws", "1 to 4: layer 3 draws that layer's map and tiles instead of its own", 1, 4 },
    { "Layer 4 draws", "1 to 4: layer 4 draws that layer's map and tiles instead of its own", 1, 3 },
    { "Layer 1: tiles from", "Reads layer 1's tile graphics from further on in video memory, in steps of 8 KB", 1, 7 },
    { "Layer 2: tiles from", "Reads layer 2's tile graphics from further on in video memory, in steps of 8 KB", 1, 7 },
    { "Layer 3: tiles from", "Reads layer 3's tile graphics from further on in video memory, in steps of 8 KB", 1, 7 },
    { "Layer 4: tiles from", "Reads layer 4's tile graphics from further on in video memory, in steps of 8 KB", 1, 7 },
    { "Layer 1: map from", "Reads layer 1's tile map from further on in video memory, in steps of 2 KB", 1, 31 },
    { "Layer 2: map from", "Reads layer 2's tile map from further on in video memory, in steps of 2 KB", 1, 31 },
    { "Layer 3: map from", "Reads layer 3's tile map from further on in video memory, in steps of 2 KB", 1, 31 },
    { "Layer 4: map from", "Reads layer 4's tile map from further on in video memory, in steps of 2 KB", 1, 31 },
    { "Tile size", "1, 2, 4, 8 for layers 1 to 4: its tiles are 16 pixels where they were 8, and the other way; add them up", 1, 15 },
    { "Sprite sizes", "1 to 8: one of the chip's eight pairs of sprite sizes, whatever the game chose", 1, 8 },
    { "Sprite tiles from", "Reads the sprites' graphics from another part of video memory", 1, 15 },
    { "Mode 7: zoom", "On a mode 7 picture: above 0 zooms in, below 0 zooms out", -96, 96, true, 127 },
    { "Mode 7: turn", "On a mode 7 picture: turns it, 256 steps for a full turn", 1, 255 },
    { "Mode 7: lean", "On a mode 7 picture: slants it, above 0 one way, below 0 the other", -96, 96, true, 127 },
    { "Mode 7: mirror", "On a mode 7 picture: 1 mirrors it sideways, 2 upside down, 3 both", 1, 3 },
    { "Wave: up and down", "A wave in the layers: each line shows a row up to this many above or below its own (length and phase as for the wave)", 2, 24 },
    { "Mirror", "Odd values draw the picture right to left", 1, 1 },
    { "Sprites drawn from: near", "The game's pictures for its sprites are read from further on in the ROM or work RAM, in steps of 32 bytes: another pose, another character. Shows as the game sends new ones", 1, 255 },
    { "Sprites drawn from: far", "The same in steps of 8 KB: other parts of the game, and what was never a picture. Adds to near", 1, 40 },
    { "Layers drawn from: near", "The tiles of the backgrounds, the text and the boxes are read from further on, in steps of 32 bytes. Many games send them only as a place loads", 1, 255 },
    { "Layers drawn from: far", "The same in steps of 8 KB. Adds to near", 1, 40 },
};
// clang-format on

int as_signed(uint8_t v)
{
    return int(int8_t(v));
}

int floor_div(int a, int b) // b > 0
{
    return a >= 0 ? a / b : -((-a + b - 1) / b);
}

// A small integer mix, for the slabs: the same band and pattern always give the same slide.
uint32_t mix(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

double wave_at(const uint8_t *s, int y)
{
    int length = s[WaveLength] ? s[WaveLength] : 32;
    constexpr double kTurn = 6.283185307179586;
    return std::sin(kTurn * (double(y) / length + s[WavePhase] / 256.0));
}

bool is_odd(uint8_t v)
{
    return v & 1;
}

} // namespace

std::span<const PictureSetting> picture_settings()
{
    return kSettings;
}

const std::map<std::string, Region> &picture_regions()
{
    static const std::map<std::string, Region> regions = [] {
        std::map<std::string, Region> r;
        for (uint32_t i = 0; i < kPictureBytes; i++)
            r.emplace(kSettings[i].name, Region(Target::PICTURE, i, i));
        auto group = [&](const char *name, uint32_t first, uint32_t last) {
            r.emplace(name, Region(Target::PICTURE, first, last));
        };
        group("Every setting", 0, kPictureBytes - 1);
        group("Whole picture: place", ShiftX, ShiftY);
        group("Layers: places", Bg1X, Bg4Y);
        group("Sprites: place", SpritesX, SpritesY);
        group("Slabs", SlabAmount, SlabPattern);
        group("Wave", WaveAmount, WavePhase);
        group("Layers shown", MainLayers, SubLayers);
        group("Layers draw each other", Bg1Source, Bg4Source);
        group("Layers: tiles from", Bg1Tiles, Bg4Tiles);
        group("Layers: maps from", Bg1Map, Bg4Map);
        group("Mode 7", M7Zoom, M7Mirror);
        group("Sprites drawn from", SpriteNear, SpriteFar);
        group("Layers drawn from", LayerNear, LayerFar);
        return r;
    }();
    return regions;
}

uint32_t picture_reach(const uint8_t *s, bool sprites)
{
    return sprites ? s[SpriteNear] * kNearStep + s[SpriteFar] * kFarStep : s[LayerNear] * kNearStep + s[LayerFar] * kFarStep;
}

int row_slide(const uint8_t *s, int y, int height)
{
    int dx = s[ShiftX];
    if (s[SlabAmount])
    {
        int band = y / (s[SlabHeight] ? s[SlabHeight] : 16);
        int reach = s[SlabAmount];
        dx += int(mix(uint32_t(band) * 0x9E3779B9u + s[SlabPattern] * 0x85EBCA6Bu + 1) % uint32_t(2 * reach + 1)) - reach;
    }
    if (s[Lean])
        dx += floor_div(as_signed(s[Lean]) * (y - height / 2), 32);
    if (s[WaveAmount])
        dx += int(std::lround(s[WaveAmount] * wave_at(s, y)));
    return ((dx % 256) + 256) % 256;
}

int picture_roll(const uint8_t *s, int height)
{
    return height > 0 ? s[ShiftY] % height : 0;
}

bool mirrored(const uint8_t *s)
{
    return is_odd(s[Mirror]);
}

int layer_slide(const uint8_t *s, int layer)
{
    return s[Bg1X + 2 * (layer & 3)];
}

int line_rise(const uint8_t *s, int layer, int y, int height)
{
    int row = is_odd(s[UpsideDown]) ? height - 1 - y : y;
    if (s[Stretch])
        row = floor_div(row * (64 + as_signed(s[Stretch])), 64);
    int rise = row - y - s[Bg1Y + 2 * (layer & 3)];
    if (s[WaveTall])
        rise += int(std::lround(s[WaveTall] * wave_at(s, y)));
    return rise;
}

bool moves_sprites(const uint8_t *s)
{
    return s[SpritesX] || s[SpritesY] || is_odd(s[UpsideDown]) || s[Stretch] || s[SpriteSize];
}

SpritePlace sprite_place(const uint8_t *s, int x, int y, int tall, int height)
{
    SpritePlace p{ x, y, false };
    if (int dx = s[SpritesX])
    {
        p.x = x + dx;
        if (p.x >= 256) // off the right edge: back in at the left
            p.x -= 256;
    }
    // A sprite partly above the top has a y just under 256.
    int top = y >= 256 - tall ? y - 256 : y;
    int scale = 64 + as_signed(s[Stretch]);
    if (s[Stretch] && scale >= 8)
        top = floor_div(top * 64, scale);
    if (is_odd(s[UpsideDown]))
    {
        top = height - top - tall;
        p.turned = true;
    }
    top += s[SpritesY];
    p.y = ((top % 256) + 256) % 256;
    return p;
}

Matrix7 warp7(const uint8_t *s, Matrix7 m)
{
    if (!s[M7Zoom] && !s[M7Turn] && !s[M7Lean])
        return m;
    constexpr double kTurn = 6.283185307179586;
    double zoom = std::pow(2.0, -as_signed(s[M7Zoom]) / 32.0); // zooming in: the matrix shrinks
    double angle = kTurn * s[M7Turn] / 256.0;
    double lean = as_signed(s[M7Lean]) / 64.0;
    // Screen step -> lean -> zoom -> turn -> the game's own matrix.
    double t11 = zoom * std::cos(angle), t12 = zoom * (lean * std::cos(angle) - std::sin(angle));
    double t21 = zoom * std::sin(angle), t22 = zoom * (lean * std::sin(angle) + std::cos(angle));
    auto fit = [](double v) { return int16_t(std::clamp<long>(std::lround(v), -32768, 32767)); };
    return { fit(m.a * t11 + m.b * t21), fit(m.a * t12 + m.b * t22), fit(m.c * t11 + m.d * t21), fit(m.c * t12 + m.d * t22) };
}

int picture_mode(const uint8_t *s, int game_mode)
{
    return s[Mode] ? (s[Mode] - 1) & 7 : game_mode & 7;
}

int mosaic_size(const uint8_t *s)
{
    return s[Mosaic] ? (s[Mosaic] - 1) % 15 + 2 : 0;
}

int layer_source(const uint8_t *s, int layer)
{
    uint8_t v = s[Bg1Source + (layer & 3)];
    return v ? (v - 1) & 3 : layer & 3;
}

uint16_t tiles_base(const uint8_t *s, int layer, uint16_t base)
{
    return uint16_t((base + ((s[Bg1Tiles + (layer & 3)] & 7) << 12)) & 0x7000);
}

uint16_t map_base(const uint8_t *s, int layer, uint16_t base)
{
    return uint16_t((base + ((s[Bg1Map + (layer & 3)] & 0x1F) << 10)) & 0x7C00);
}

int sprite_size_select(const uint8_t *s, int game_select)
{
    return s[SpriteSize] ? (s[SpriteSize] - 1) & 7 : game_select & 7;
}

std::array<int, 2> sprite_heights(int size_select)
{
    constexpr int kHeights[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 32, 64 }, { 32, 32 } };
    return { kHeights[size_select & 7][0], kHeights[size_select & 7][1] };
}

} // namespace corrupt
