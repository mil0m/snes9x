#pragma once
#include "calls.h"
#include "crash_map.h"
#include "effect_probe.h"
#include "function_body.h"
#include "patches.h"
#include "picture.h"
#include "rng.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <vector>

// What could happen here (#117)? The game's own code changed one way at a time, ahead and unseen, and only what
// looks unlike everything found so far is kept, as pictures to pick from. Plan: docs/corruption/2026-12-31-spree-plan.md.
namespace corrupt
{

struct WhatIf
{
    enum Kind : uint8_t
    {
        Line,  // a line of one changed (#108)
        Other, // another one in its place (#116)
        kKinds
    };
    Kind kind = Line;
    Change change;      // what is written
    uint32_t other = 0; // Other: which
};

// What is different in a picture and how: by blocks of 4 x 4 pixels, 0 where it's the game's own, else the colour there.
struct PictureSign
{
    static constexpr int W = 64, H = 60;
    std::array<uint16_t, size_t(W) * H> cells{};
    size_t differs = 0; // how many aren't 0
};
PictureSign sign_of(const Picture &with, const Picture &without);
// Of the blocks different in either, the share that are different in the same way in both, 0..1.
double alike(const PictureSign &a, const PictureSign &b);

class WhatIfs
{
  public:
    double too_alike = 0.5; // and it isn't new
    size_t least = 3;       // blocks that differ

    // Whether that's something new; then it is remembered.
    bool take(const FunctionEffect &e);
    void clear() { seen.clear(); }
    size_t size() const { return seen.size(); }

  private:
    std::vector<PictureSign> seen;
};

// What to try next: a function that runs now, by chance or one that gave something new before, then a line of it
// changed, or another in its place. (Itself left out was tried too: that adds little, others often do the same.)
class WhatIfPicker
{
  public:
    struct Game
    {
        const std::vector<Function> &functions;
        const FunctionBodies &bodies;
        std::span<const uint8_t> clean, flags;
        const RomAddresses &where;
        const HotMask &locked;
        std::function<bool(const Change &)> free; // nothing else is changed there
    };
    double again = 0.5; // the share of tries that go to functions that gave something new

    explicit WhatIfPicker(uint64_t seed = 1) : rng(seed) {}
    void start(const Game &game);               // the functions that run now; what was tried and what was new stay
    std::optional<WhatIf> next(const Game &game); // one that wasn't tried yet; none left: nothing
    void was_new(const WhatIf &idea) { hot.insert(idea.change.function); }

  private:
    struct Left
    {
        std::array<std::vector<WhatIf>, WhatIf::kKinds> of; // shuffled
        bool empty() const { return of[WhatIf::Line].empty() && of[WhatIf::Other].empty(); }
    };
    Left &choices(const Game &game, const Function &f);

    Rng rng;
    std::vector<uint32_t> running;
    std::set<uint32_t> hot;
    std::unordered_map<uint32_t, Left> left; // as each function is first picked
    std::set<std::pair<uint32_t, std::vector<uint8_t>>> tried;
};

} // namespace corrupt
