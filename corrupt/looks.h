#pragma once
#include "picture_chip.h"
#include "rng.h"

#include <set>
#include <string>

// Everything drawn as something else (#137): which part of the game's pictures to try next.
namespace corrupt
{

struct Look
{
    uint8_t sprite_near = 0, sprite_far = 0, layer_near = 0, layer_far = 0; // the four settings
    auto operator<=>(const Look &) const = default;
    std::string words() const; // "sprites from 5.7 KB further on"
};

// Never the same twice. Mostly sprites, mostly near: the next frames, the next character. `far` is
// how many steps of 8 KB there are to go in what the pictures come from.
class LookPicker
{
  public:
    explicit LookPicker(uint64_t seed = 1) : rng(seed) {}
    Look next(int far);

  private:
    Rng rng;
    std::set<Look> tried;
};

} // namespace corrupt
