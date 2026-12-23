#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace corrupt
{

// What the game does with a byte of work RAM (#96). Each byte is exactly one of these.
enum class RamKind : uint8_t
{
    Still,   // hasn't changed it
    Flag,    // two values, back and forth
    Counter, // the same step nearly every time
    Smooth,  // small steps up or down
    Jumpy,   // anything else
};
constexpr int kRamKinds = 5;

const char *ram_kind_name(RamKind kind);
std::optional<RamKind> parse_ram_kind(const std::string &name);

// Several kinds at once, as a rule aims at them; 0: any byte.
using RamKindSet = uint8_t;
constexpr RamKindSet kind_bit(RamKind kind) { return RamKindSet(1u << unsigned(kind)); }

// Watches work RAM from frame to frame. look() as a frame starts, before anything is written
// for corruption, and wrote() once it all is: what differs at the next look, the game did.
class RamBehaviour
{
  public:
    static constexpr int kWindow = 300;     // frames; it judges by this one and the one before
    static constexpr int kMinChanges = 4;   // fewer say nothing about how a byte moves
    static constexpr int kSmallStep = 8;

    void look(std::span<const uint8_t> ram);
    void wrote(std::span<const uint8_t> ram);
    void skip() { have_last = false; } // RAM jumped (a loaded state): the next look compares nothing
    void forget();                     // another game

    bool ready() const { return older_full; } // it has watched a whole window
    // Each byte's RamKind; empty until ready.
    std::vector<uint8_t> kinds() const;

  private:
    struct Seen
    {
        uint16_t changes = 0, small = 0, same = 0; // same: by `step`
        int16_t vote = 0;                          // of `step`, the majority so far
        uint8_t step = 0;
        uint8_t first = 0, second = 0; // the values it held, while there are only two
        bool more = false;             // a third
    };
    static void note(Seen &s, uint8_t from, uint8_t to);
    static RamKind judge(const Seen &a, const Seen &b);

    std::vector<uint8_t> last;
    bool have_last = false;
    std::vector<Seen> now, older;
    int frames = 0;
    bool older_full = false;
};

} // namespace corrupt
