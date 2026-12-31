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
        Data,  // a byte it reads (#118)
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
    int left = W, top = H, right = -1, bottom = -1; // around them
};
PictureSign sign_of(const Picture &with, const Picture &without);
// Two small differences in about the same spot: one little thing, twice, whatever each looks like.
bool same_spot(const PictureSign &a, const PictureSign &b);
// Of the blocks that differ, the share inside a box in the screen's pixels (256 across, 224 down), 0..1 (#131).
double share_inside(const PictureSign &s, int left, int top, int right, int bottom);
// Whether it happens to whoever stands in that box: there and close around, and not to the scene.
bool happens_at(const FunctionEffect &e, int left, int top, int right, int bottom);
// Of the blocks different in either, the share that are different in the same way in both, 0..1.
double alike(const PictureSign &a, const PictureSign &b);

// A run by a few of its pictures, against the same ones of the clean run (#121).
using RunSign = std::vector<PictureSign>;
RunSign sign_of(const std::vector<Picture> &with, const std::vector<Picture> &without); // the second half of them: what lasts
// Whether you'd say it's the same thing: most of those pictures are the same by WhatIfs' rule, or neither shows anything there.
bool looks_like(const RunSign &a, const RunSign &b, double too_alike = 0.5);

// The whole screen gone: static, or nothing at all, where there was a scene.
bool wrecked(const FunctionEffect &e);
bool wrecked(const Picture &with, const Picture &without);
// The same of a run by its pictures: gone in most of the second half of them.
bool ends_wrecked(const std::vector<Picture> &with, const std::vector<Picture> &without);

class WhatIfs
{
  public:
    bool wrecks = true; // those count too
    double too_alike = 0.5; // and it isn't new
    size_t least = 3;       // blocks that differ
    bool spots = true;      // two small ones in one spot are the same; not when it's all about who is there (#131)

    // Whether that's something new; then it is remembered.
    bool take(const FunctionEffect &e);
    void clear() { seen.clear(); }
    size_t size() const { return seen.size(); }

  private:
    std::vector<PictureSign> seen;
};

// What to try next: a byte of data the game reads now, or a function that runs now, by chance or one that gave
// something new before: a line of it changed, or another in its place. (Itself left out was tried too: that adds little, others often do the same.)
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
    double data_share = 1.0 / 3; // that go to data, once read() said what is read

    explicit WhatIfPicker(uint64_t seed = 1) : rng(seed) {}
    void start(const Game &game);               // the functions that run now; what was tried and what was new stay
    // The bytes of data the game read in the seconds tried, in order. Each is tried once.
    void read(std::vector<uint32_t> bytes) { data_read = std::move(bytes); data_left = data_read; }
    std::optional<WhatIf> next(const Game &game); // one that wasn't tried yet; none left: nothing
    void was_new(const WhatIf &idea)
    {
        if (idea.kind != WhatIf::Data)
            hot.insert(idea.change.function);
    }

  private:
    struct Left
    {
        std::array<std::vector<WhatIf>, 2> of; // Line and Other, shuffled
        bool empty() const { return of[WhatIf::Line].empty() && of[WhatIf::Other].empty(); }
    };
    std::optional<WhatIf> next_data(const Game &game);
    std::optional<WhatIf> next_code(const Game &game);
    Left &choices(const Game &game, const Function &f);

    Rng rng;
    std::vector<uint32_t> running;
    std::vector<uint32_t> data_read, data_left;
    std::set<uint32_t> hot;
    std::unordered_map<uint32_t, Left> left; // as each function is first picked
    std::set<std::pair<uint32_t, std::vector<uint8_t>>> tried;
};

// Of what a run used (EffectProbe::rom_used), the bytes that are only ever read by the CPU: not code, not pictures or sound a DMA copies.
std::vector<uint32_t> data_bytes(std::span<const uint8_t> flags, const std::function<bool(uint32_t)> &used);

} // namespace corrupt
