#pragma once
#include "chips.h"

#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>

// The picture chip as a memory (#88): Target::PICTURE is a lens of one-byte settings
// between what the game tells the picture chip and what is drawn. 0 leaves a setting as
// the game set it. This file is the table of what each byte means and the arithmetic; the
// glue (core_picture.cpp) puts it on the core while a frame is drawn and takes it off
// again, so the game never reads any of it back.
// Plan: docs/corruption/2026-12-15-picture-chip-plan.md.
namespace corrupt
{

// Offsets are fixed (recipes name them); new settings go at the end.
namespace picture
{
enum : uint8_t
{
    ShiftX = 0, // the drawn picture, rolled to the right
    ShiftY,     // and down
    Bg1X, Bg1Y, Bg2X, Bg2Y, Bg3X, Bg3Y, Bg4X, Bg4Y,
    SpritesX, SpritesY,
    SlabAmount, SlabHeight, SlabPattern,
    Lean,
    WaveAmount, WaveLength, WavePhase,
    UpsideDown,
    Stretch,
    Mode,
    MainLayers, SubLayers,
    ColourMath,
    Mosaic,
    Bg1Source, Bg2Source, Bg3Source, Bg4Source,
    Bg1Tiles, Bg2Tiles, Bg3Tiles, Bg4Tiles,
    Bg1Map, Bg2Map, Bg3Map, Bg4Map,
    TileSize,
    SpriteSize,
    SpriteTiles,
    M7Zoom, M7Turn, M7Lean, M7Mirror,
    WaveTall, // the wave, up and down
    Mirror,   // the drawn picture, left to right
    // Not in the drawing: where the game's transfers to video memory read from (#137). What they
    // leave there stays until the game sends that part again.
    SpriteNear, SpriteFar, LayerNear, LayerFar,
    Count,
};
constexpr uint32_t kNearStep = 32, kFarStep = 8192; // bytes
} // namespace picture

constexpr size_t kPictureBytes = picture::Count; // 51: memory.cpp's nominal_size says the same
using PictureBytes = std::array<uint8_t, kPictureBytes>;

using PictureSetting = ChipSetting; // chips.h
// One per byte, in offset order.
std::span<const PictureSetting> picture_settings();

// Places a rule or a recipe can name ("range": "Whole picture: sideways"): every setting by
// its name, and a few groups of neighbours ("Whole picture", "Slabs", "Wave", "Mode 7").
const std::map<std::string, Region> &picture_regions();

// --- The arithmetic. `s` is the kPictureBytes settings; `height` the lines on screen. ---

// The drawn picture, after the chip has made it. How far line `y` is rolled to the right,
// round the edge, in pixels (0..255): the whole picture's sideways, slabs, lean and wave.
// Sprites are on the line, so they go with it.
int row_slide(const uint8_t *s, int y, int height);
// How many lines the finished picture is rolled down, round the bottom (0..height-1).
int picture_roll(const uint8_t *s, int height);
// Whether each line is drawn right to left.
bool mirrored(const uint8_t *s);

// How many bytes further on the pictures for the sprites, or the layers' tiles, are read from.
uint32_t picture_reach(const uint8_t *s, bool sprites);

// The layers, through their scroll. How far background layer `layer` (0..3) is moved to
// the right, and what is added to its own row for line `y` (0 normally): its up and down,
// upside down, stretch and the tall wave.
int layer_slide(const uint8_t *s, int layer);
int line_rise(const uint8_t *s, int layer, int y, int height);

struct SpritePlace
{
    int x, y;
    bool turned; // drawn upside down
    bool operator==(const SpritePlace &) const = default;
};
// Where a sprite at (x, y), `tall` lines high, is drawn. x is -256..255 and comes back so;
// y is 0..255 and comes back so (both wrap as the chip's do).
SpritePlace sprite_place(const uint8_t *s, int x, int y, int tall, int height);
// Whether any setting moves the sprites or changes their sizes (their table must be laid
// out again for the frame).
bool moves_sprites(const uint8_t *s);

struct Matrix7
{
    int16_t a, b, c, d; // 8.8 fixed point, as the chip's
    bool operator==(const Matrix7 &) const = default;
};
// The mode 7 matrix with zoom, turn and lean put on it.
Matrix7 warp7(const uint8_t *s, Matrix7 m);

// The small ones. Each gives the game's own value back for a setting of 0.
int picture_mode(const uint8_t *s, int game_mode);             // 0..7
int mosaic_size(const uint8_t *s);                             // 0: the game's; else 2..16
int layer_source(const uint8_t *s, int layer);                 // which layer's map and tiles it draws, 0..3
uint16_t tiles_base(const uint8_t *s, int layer, uint16_t base); // the chip's NameBase (steps of 0x1000)
uint16_t map_base(const uint8_t *s, int layer, uint16_t base);   // the chip's SCBase (steps of 0x400)
int sprite_size_select(const uint8_t *s, int game_select);     // 0..7
// The two lines a sprite of that size choice can be high: small, large.
std::array<int, 2> sprite_heights(int size_select);

} // namespace corrupt
