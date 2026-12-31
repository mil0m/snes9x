#pragma once
#include "memory.h"
#include "rng.h"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace corrupt
{

struct HotMask;

// One byte the engine changed. Only real changes are logged (old != new);
// phase 2 attributes crashes from these.
struct WriteEvent
{
    Target target;
    uint32_t offset;
    uint8_t old_value;
    uint8_t new_value;
};

enum class OpType
{
    Add,     // add a random delta in [min, max], wrap or clamp
    Random,  // write a random value in [min, max]
    Bitflip, // XOR with mask, or flip `bits` random bits
    Swap,    // swap a<->b (fixed) or each picked address with a random one
    Copy,    // copy `length` bytes from a random spot in `from` to each picked address
    Freeze,  // hold `value`, or the value seen when first hit
    Follow,  // follow the value at `from`, one byte or two, in the way `follow` says (#102)
    Shuffle, // permute the `window` bytes starting at each picked address

    // Area ops: act on the rule's whole range or rectangle at once (area_ops.h).
    Shift,  // move it by (dx, dy), wrapping or filling with `value`
    Flip,   // mirror it along `axis`
    Levels, // remap every value through `curve` (with `amount`)
    Filter, // a 3x3 `kernel` over the 2D layout
    Stamp,  // copy the same-sized region at `source` onto it
    Fill,   // set every byte to `value`
    Echo,   // set it back to what it held `frames_ago` frames ago (echo.h, #94)

    // Code ops: ROM only, on opcodes the code map knows (code_aim.h).
    OpcodeSwap, // another opcode of the same length and addressing mode
    BranchFlip, // a conditional branch becomes its opposite
    NopOut,     // the whole instruction becomes NOPs

    // Jump op: ROM only, on jump table entries the tracer found (pointer_swap.h).
    PointerSwap, // an entry gets the target of another entry its dispatcher went to

    // Function op: ROM only, on functions the call graph found (calls.h, #34).
    Kill, // a return (RTS or RTL, as it's called) at a function's entry: the function is skipped

    // Script ops: ROM only, on script commands the tracer found (script_swap.h, #44).
    ScriptSwap,  // a command becomes another of the same engine and length
    ScriptNudge, // one of a command's arguments gets a delta in [min, max]

    // State op: work RAM only, on state variables the tracer found (state_jump.h, #33).
    StateJump, // a state variable gets another value it has held

    // Word op: ROM only, on the words of the game's own text (words.h, #133).
    WordSwap, // a word becomes another of the same length
};

constexpr bool is_jump_op(OpType t) { return t == OpType::PointerSwap; }
constexpr bool is_function_op(OpType t) { return t == OpType::Kill; }
constexpr bool is_script_op(OpType t) { return t == OpType::ScriptSwap || t == OpType::ScriptNudge; }

constexpr bool is_state_op(OpType t) { return t == OpType::StateJump; }
constexpr bool is_word_op(OpType t) { return t == OpType::WordSwap; }

enum class Axis
{
    Horizontal, // each row reversed
    Vertical,   // the rows in reverse order
    Both,
};

enum class Curve
{
    Invert,    // 255 - v
    Posterize, // `amount` levels
    Threshold, // 255 from `amount` up, else 0
    Gamma,     // `amount` above 1 brightens
    Contrast,  // `amount` -1..1
};

enum class Kernel
{
    Blur,
    Sharpen,
    Median,
    Emboss,
    Edges,
    Max,
    Min,
};

// How an op follows a value (#102).
enum class FollowHow
{
    Scaled, // from `min` at its lowest to `max` at its highest (`min` may be the larger)
    Same,   // the value itself, all `width` bytes
    Moves,  // each picked place moves as it moves, `amount` times as far
};
const char *follow_name(FollowHow how);
std::optional<FollowHow> parse_follow(std::string_view name);

const char *axis_name(Axis a);
std::optional<Axis> parse_axis(std::string_view name);
const char *curve_name(Curve c);
std::optional<Curve> parse_curve(std::string_view name);
const char *kernel_name(Kernel k);
std::optional<Kernel> parse_kernel(std::string_view name);

const char *op_name(OpType t);
std::optional<OpType> parse_op(std::string_view name);

struct Op
{
    OpType type = OpType::Random;
    int min = 0;
    int max = 0;
    bool clamp = false;
    int bits = 1;
    std::optional<uint8_t> mask;
    int width = 1;
    std::optional<uint32_t> a;
    std::optional<uint32_t> b;
    std::optional<AddressRange> from;
    uint32_t length = 1;
    std::optional<uint8_t> value;
    int window = 8;
    // Area ops.
    int dx = 0;
    int dy = 0;
    bool wrap = true;
    Axis axis = Axis::Horizontal;
    Curve curve = Curve::Invert;
    double amount = 0.0;
    Kernel kernel = Kernel::Blur;
    uint32_t source = 0; // stamp: the top-left of the region copied from
    uint32_t frames_ago = 60; // echo: 1..kMaxEchoFrames
    // Follow. Its lowest and highest value; empty: learned while it runs.
    FollowHow follow = FollowHow::Scaled;
    std::optional<int> low, high;
    // Pointer swap.
    bool likely = false; // also take targets from entries nobody jumped through yet
    bool mutual = false; // both ways: the donor's entry gets this entry's target
    // Kill: pick from any function learned, not only the 64 that ran in the most frames.
    bool any = false;
    // Kill: only those the game was seen or heard to be different without, and to go on without (#106).
    bool showing = false;
    // Kill: put each function back on after this many frames (#61); 0: it stays off.
    uint32_t put_back = 0;
    // Script ops: only the engine dispatched from this ROM offset (#44); empty: any engine.
    // State jump: only the variables of the jump at this ROM offset; empty: any.
    std::optional<uint32_t> engine;
    // Word swap: its own letters in another order, or words somebody typed (`say` wins).
    bool scramble = false;
    std::string say;
};

// Per-rule state that has to survive between firings.
struct OpState
{
    std::unordered_map<uint64_t, uint8_t> held; // freeze: (target, offset) -> value
    // Follow (#102): the value at the last firing, what it has been between, and the part of a
    // step still owed.
    struct Followed
    {
        bool started = false;
        int last = 0;
        double low = 0, high = 0, owed = 0;
    } followed;
};

// With skip, bytes it marks hot are left alone. The values are still drawn for them, so the
// other addresses get exactly the writes they would have without it.
std::vector<WriteEvent> apply_op(const Op &op, OpState &state, MemoryAccess &mem,
                                 const AddressRange &range, const std::vector<uint32_t> &addresses,
                                 Rng &rng, const HotMask *skip = nullptr);

std::optional<std::string> validate_op(const Op &op, const AddressRange &range, const MemoryAccess &mem);

} // namespace corrupt
