#pragma once
#include "cast_probe.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

// One of the characters taken in hand (#129): the places that hold its position are written each frame while it's held, so it is where
// the hand is and nowhere else; let go in a movement, it flies on a little. Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

const Mover *best_place(const std::vector<Mover> &places); // a sure one if there is one; null: none

// Its position as the game keeps it, across and down; nothing where no place is known.
struct CastPosition
{
    std::optional<uint32_t> x, y;
};
CastPosition position_of(const CastMember &who, std::span<const uint8_t> ram);

// The places to write while it's held, with what each holds now: the best of each direction first, then the others kept the same way.
struct HeldPlace
{
    uint32_t offset = 0;
    int width = 1;
    bool down = false;
    uint32_t value = 0;
};
std::vector<HeldPlace> take_hold(const CastMember &who, std::span<const uint8_t> ram);

// That many pixels further, as bytes to write. A place of one byte stops at its ends: what's beyond is in a byte nobody knows of.
std::vector<std::pair<uint32_t, uint8_t>> moved_bytes(const std::vector<HeldPlace> &from, double dx, double dy);

// Where it stands on the screen now: where it stood when it was looked for, and how far its position is from what it was. Games keep
// places on the screen or places in the world, so the way the camera went since counts or doesn't: whichever has sprites there.
struct CastSpot
{
    double left = 0, top = 0, right = 0, bottom = 0;
    bool shown = false; // some of its sprites are there
};
CastSpot spot_of(const CastMember &who, const CastPosition &looked, const CastPosition &now, const std::array<uint16_t, 8> &scroll_then,
                 const std::array<uint16_t, 8> &scroll_now, const SpriteSpots &sprites);

// Let go in a movement.
struct Flight
{
    double vx = 0, vy = 0; // pixels a frame
    bool over() const;
    void next(); // a frame on: slower
};
constexpr double kFastest = 12; // pixels a frame

} // namespace corrupt
