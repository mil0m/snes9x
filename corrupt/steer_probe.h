#pragma once
#include "crash_guard.h"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// Where does the game keep where you are (#103)? Holds each way of the d-pad for a moment, ahead
// and unseen, always from the same instant, and compares work RAM with pressing nothing: a
// position goes one way with right and the other with left, on and on while it is held. Then it
// nudges each of the places and sees which others come along, which tells the position itself
// from the copies made of it for drawing.
namespace corrupt
{

enum class SteerAxis
{
    LeftRight,
    UpDown,
};

struct Steered
{
    uint32_t offset = 0;
    int width = 1;           // 2: a word whose low byte alone doesn't show it (finer than a pixel)
    SteerAxis axis = SteerAxis::LeftRight;
    int right = 0, left = 0; // how far it was off after holding right, and left (down, up)
    bool stays = false;      // nudged, it stayed where it was put
    int followers = 0;       // ... and this many of the others came along
};

struct SteerConfig
{
    uint32_t step = 6;     // frames between looks
    uint32_t settle = 3;   // frames a nudge gets to spread
    int nudge = 8;
    size_t nudged = 24;    // at most this many places of an axis are nudged, the first by address
    size_t keep = 200;     // more than this: nothing found that means anything
};

struct SteerResult
{
    bool played = false;        // false: the game's state couldn't be saved
    std::vector<Steered> found; // of both axes, the likeliest first
    uint32_t frames = 0;        // played ahead
};

class SteerProbe
{
  public:
    static constexpr int kLooks = 4;

    explicit SteerProbe(SteerConfig config = {}) : cfg(config) {}

    // Between frames. `ram` is the core's work RAM itself. The core, its buttons and the code
    // map's `flags` are put back after. As with ButtonProbe, the engine must not run meanwhile.
    SteerResult press(CoreAccess &core, std::span<uint8_t> ram, std::span<uint8_t> flags = {});

  private:
    SteerConfig cfg;
};

} // namespace corrupt
