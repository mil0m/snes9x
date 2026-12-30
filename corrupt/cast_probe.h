#pragma once
#include "crash_guard.h"
#include "picture.h"

#include <array>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

// Who is on the screen, and where does the game keep where they are (#104)? Nudges one byte of
// work RAM at a time, ahead and unseen, and looks at the sprite table some frames later: the
// byte whose sprites all stand exactly that much further along, while the rest stayed, is that
// character's position.
namespace corrupt
{

// A sprite as the sprite table has it: 512 bytes of four, then two bits each.
struct SpriteSpot
{
    int x = 0, y = 0; // on screen; x from -256
    bool large = false;
    bool shown() const { return y < 224 && x > -64 && x < 256; }
};
constexpr int kSprites = 128;
using SpriteSpots = std::array<SpriteSpot, kSprites>;
SpriteSpots read_sprites(std::span<const uint8_t> oam);

// A byte that moves sprites.
struct Mover
{
    uint32_t offset = 0;
    int width = 1;     // 2: kept finer than a pixel, in sixteenths, low byte first
    bool down = false; // along y, else x
    bool sure = false; // the other way too: a wall can be in the way of one
    std::vector<uint8_t> sprites;
};

// One of the cast: the sprites that go together, and the bytes that place them.
struct CastMember
{
    std::vector<uint8_t> sprites;
    std::vector<Mover> x, y; // the places in work RAM; one of the two may be empty
    int left = 0, top = 0, right = 0, bottom = 0; // of its sprites' corners, on screen
};

struct CastConfig
{
    int nudge = 5;       // not a tile's size, nor a step many things take
    int back = -3;       // then the other way, by another amount
    uint32_t settle = 4; // frames: a copy made for drawing is written over by then
    uint32_t near = 64;  // bytes around one of its places to look again for a character's other
    size_t batch = 16;   // places nudged together at first: most of memory moves no sprite at all
};

// Looking takes a thousand tries or so, a second or two: some at a time, between two frames of the
// game that plays on, or all at once. Every try is from the instant it started at. `ram` is the core's
// work RAM itself, `candidates` the places worth trying (what the game reads in a frame), `oam`
// gives the sprite table's 544 bytes. After each step the core is as it was before it; the engine
// must not run meanwhile. Given the ROM, every try plays with it as it was at the start: rules that
// change it go on between two steps.
class CastProbe
{
  public:
    using Oam = std::function<std::span<const uint8_t>()>;

    explicit CastProbe(CastConfig config = {}) : cfg(config) {}

    bool start(CoreAccess &core, std::span<const uint32_t> candidates, size_t ram_size,
               std::span<const uint8_t> rom = {}); // false: no state to be had
    // Tries until `frames` more have been played. True when it is done (or was never started).
    bool step(CoreAccess &core, std::span<uint8_t> ram, const Oam &oam, std::span<uint8_t> flags, uint32_t frames,
              std::span<uint8_t> rom = {});
    void stop();
    const SpriteSpots &still_sprites() const { return still; }
    bool looking() const { return !left.empty() || (started && !second_round); }
    double done() const; // 0 to 1, roughly

    std::vector<Mover> movers;
    std::vector<CastMember> cast; // once done, the most sprites first
    uint32_t played = 0;          // frames, unseen

  private:
    struct Nudge
    {
        uint32_t offset;
        int width;
        int by, then; // pixels: the first try, and the other way
    };
    Mover judge(const Nudge &n, const SpriteSpots &now, int by) const;

    CastConfig cfg;
    std::vector<uint8_t> origin, origin_rom;
    std::vector<Nudge> nudges;
    std::vector<std::pair<size_t, size_t>> left; // runs of nudges still to try: from, how many
    size_t piles = 0;
    SpriteSpots still{};
    bool started = false, have_still = false, second_round = false;
};
// Those sprites cut out of a picture of the screen they stood in. `sizes`: across and down, small
// then large. Empty when nothing of them is on it.
Picture cut_out(const Picture &screen, const SpriteSpots &where, const std::vector<uint8_t> &sprites, const std::array<int, 4> &sizes);
std::vector<CastMember> group_cast(const std::vector<Mover> &movers, const SpriteSpots &where);

} // namespace corrupt
