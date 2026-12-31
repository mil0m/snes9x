#pragma once
#include "cpu_chip.h"
#include "picture_chip.h"
#include "rng.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

// Settings of a chip to try next, for pictures to pick from: everything drawn as something else (#137), a processor that
// gets things wrong (#138).
namespace corrupt
{

struct SettingsTry
{
    std::vector<std::pair<uint32_t, uint8_t>> set; // every one it is about, those at 0 too
    std::string words;
};

struct Look
{
    uint8_t sprite_near = 0, sprite_far = 0, layer_near = 0, layer_far = 0; // the four settings
    auto operator<=>(const Look &) const = default;
    std::string words() const; // "sprites from 5.7 KB further on"
    SettingsTry settings() const;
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

// Mostly sums, then comparisons: what games live with and people see. Few places, one or two off.
class WearPicker
{
  public:
    explicit WearPicker(uint64_t seed = 1) : rng(seed) {}
    SettingsTry next();

  private:
    Rng rng;
    std::set<CpuBytes> tried;
};

} // namespace corrupt
