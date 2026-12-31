#include "ops.h"
#include "words.h"
#include "crash_map.h"
#include "echo.h"

#include <algorithm>
#include <cmath>

namespace corrupt
{

namespace
{

struct Writer
{
    MemoryAccess &mem;
    std::vector<WriteEvent> events;
    const HotMask *skip = nullptr;

    void put(Target t, uint32_t offset, uint8_t value)
    {
        if (offset >= mem.size(t) || (skip && skip->is_hot(t, offset)))
            return;
        uint8_t old = mem.read(t, offset);
        if (old == value)
            return;
        mem.write(t, offset, value);
        // Log what memory actually holds: hardware can drop bits (CGRAM has no bit 15).
        uint8_t stored = mem.read(t, offset);
        if (stored != old)
            events.push_back({ t, offset, old, stored });
    }
};

uint64_t key(Target t, uint32_t offset)
{
    return (uint64_t(t) << 32) | offset;
}

void swap_bytes(Writer &w, Target t, uint32_t p, uint32_t q, int width)
{
    if (p == q)
        return;
    for (int i = 0; i < width; i++)
    {
        uint8_t vp = w.mem.read(t, p + i);
        uint8_t vq = w.mem.read(t, q + i);
        w.put(t, p + i, vq);
        w.put(t, q + i, vp);
    }
}

} // namespace

const char *op_name(OpType t)
{
    switch (t)
    {
    case OpType::Add: return "add";
    case OpType::Random: return "random";
    case OpType::Bitflip: return "bitflip";
    case OpType::Swap: return "swap";
    case OpType::Copy: return "copy";
    case OpType::Freeze: return "freeze";
    case OpType::Follow: return "follow";
    case OpType::Shuffle: return "shuffle";
    case OpType::Shift: return "shift";
    case OpType::Flip: return "flip";
    case OpType::Levels: return "levels";
    case OpType::Filter: return "filter";
    case OpType::Stamp: return "stamp";
    case OpType::Fill: return "fill";
    case OpType::Echo: return "echo";
    case OpType::OpcodeSwap: return "opcode_swap";
    case OpType::BranchFlip: return "branch_flip";
    case OpType::NopOut: return "nop_out";
    case OpType::PointerSwap: return "pointer_swap";
    case OpType::Kill: return "kill";
    case OpType::ScriptSwap: return "script_swap";
    case OpType::WordSwap: return "word_swap";
    case OpType::ScriptNudge: return "script_nudge";
    case OpType::StateJump: return "state_jump";
    }
    return "?";
}

const char *axis_name(Axis a)
{
    switch (a)
    {
    case Axis::Horizontal: return "horizontal";
    case Axis::Vertical: return "vertical";
    case Axis::Both: return "both";
    }
    return "?";
}

std::optional<Axis> parse_axis(std::string_view name)
{
    for (auto a : { Axis::Horizontal, Axis::Vertical, Axis::Both })
        if (name == axis_name(a))
            return a;
    return std::nullopt;
}

const char *follow_name(FollowHow how)
{
    switch (how)
    {
    case FollowHow::Scaled: return "scaled";
    case FollowHow::Same: return "same";
    case FollowHow::Moves: return "moves";
    }
    return "?";
}

std::optional<FollowHow> parse_follow(std::string_view name)
{
    for (auto h : { FollowHow::Scaled, FollowHow::Same, FollowHow::Moves })
        if (name == follow_name(h))
            return h;
    return std::nullopt;
}

const char *curve_name(Curve c)
{
    switch (c)
    {
    case Curve::Invert: return "invert";
    case Curve::Posterize: return "posterize";
    case Curve::Threshold: return "threshold";
    case Curve::Gamma: return "gamma";
    case Curve::Contrast: return "contrast";
    }
    return "?";
}

std::optional<Curve> parse_curve(std::string_view name)
{
    for (auto c : { Curve::Invert, Curve::Posterize, Curve::Threshold, Curve::Gamma, Curve::Contrast })
        if (name == curve_name(c))
            return c;
    return std::nullopt;
}

const char *kernel_name(Kernel k)
{
    switch (k)
    {
    case Kernel::Blur: return "blur";
    case Kernel::Sharpen: return "sharpen";
    case Kernel::Median: return "median";
    case Kernel::Emboss: return "emboss";
    case Kernel::Edges: return "edges";
    case Kernel::Max: return "max";
    case Kernel::Min: return "min";
    }
    return "?";
}

std::optional<Kernel> parse_kernel(std::string_view name)
{
    for (auto k : { Kernel::Blur, Kernel::Sharpen, Kernel::Median, Kernel::Emboss, Kernel::Edges, Kernel::Max, Kernel::Min })
        if (name == kernel_name(k))
            return k;
    return std::nullopt;
}

std::optional<OpType> parse_op(std::string_view name)
{
    for (auto t : { OpType::Add, OpType::Random, OpType::Bitflip, OpType::Swap, OpType::Copy, OpType::Freeze, OpType::Follow,
                    OpType::Shuffle, OpType::Shift, OpType::Flip, OpType::Levels, OpType::Filter, OpType::Stamp,
                    OpType::Fill, OpType::Echo, OpType::OpcodeSwap, OpType::BranchFlip, OpType::NopOut, OpType::PointerSwap, OpType::Kill,
                    OpType::ScriptSwap, OpType::ScriptNudge, OpType::StateJump, OpType::WordSwap })
        if (name == op_name(t))
            return t;
    return std::nullopt;
}

std::vector<WriteEvent> apply_op(const Op &op, OpState &state, MemoryAccess &mem,
                                 const AddressRange &range, const std::vector<uint32_t> &addresses,
                                 Rng &rng, const HotMask *skip)
{
    Writer w{ mem, {}, skip };
    const Target t = range.target;

    switch (op.type)
    {
    case OpType::Add:
        for (auto p : addresses)
        {
            int v = mem.read(t, p) + int(rng.range(op.min, op.max));
            v = op.clamp ? std::clamp(v, 0, 255) : (v & 0xFF);
            w.put(t, p, uint8_t(v));
        }
        break;

    case OpType::Random:
        for (auto p : addresses)
            w.put(t, p, uint8_t(rng.range(op.min, op.max)));
        break;

    case OpType::Bitflip:
        for (auto p : addresses)
        {
            uint8_t mask = 0;
            if (op.mask)
                mask = *op.mask;
            else
            {
                int order[8] = { 0, 1, 2, 3, 4, 5, 6, 7 };
                for (int i = 7; i > 0; i--)
                    std::swap(order[i], order[rng.range(0, i)]);
                for (int i = 0; i < op.bits; i++)
                    mask |= uint8_t(1 << order[i]);
            }
            w.put(t, p, mem.read(t, p) ^ mask);
        }
        break;

    case OpType::Swap:
        if (op.a && op.b)
            swap_bytes(w, t, *op.a, *op.b, op.width);
        else
        {
            uint32_t last_start = range.last - uint32_t(op.width - 1);
            for (auto p : addresses)
            {
                uint32_t q = uint32_t(rng.range(range.first, last_start));
                swap_bytes(w, t, std::min(p, last_start), q, op.width);
            }
        }
        break;

    case OpType::Copy:
    {
        if (!op.from)
            break;
        const auto &from = *op.from;
        uint32_t last_src = from.last - (op.length - 1);
        for (auto p : addresses)
        {
            uint32_t src = uint32_t(rng.range(from.first, last_src));
            uint32_t length = std::min<uint32_t>(op.length, range.last - p + 1); // not past the range
            std::vector<uint8_t> block;
            for (uint32_t i = 0; i < length; i++)
                block.push_back(mem.read(from.target, src + i));
            for (uint32_t i = 0; i < length; i++)
                w.put(t, p + i, block[i]);
        }
        break;
    }

    case OpType::Freeze:
        for (auto p : addresses)
        {
            uint8_t hold;
            if (op.value)
                hold = *op.value;
            else
            {
                auto [it, inserted] = state.held.try_emplace(key(t, p), mem.read(t, p));
                hold = it->second;
            }
            w.put(t, p, hold);
        }
        break;

    case OpType::Follow:
    {
        if (!op.from)
            break;
        auto &f = state.followed;
        auto word = [&](Target of, uint32_t at) {
            int v = mem.read(of, at);
            return op.width == 2 ? v | mem.read(of, at + 1) << 8 : v;
        };
        const int now = word(op.from->target, op.from->first);
        // A place of just two bytes is one number, wherever the pick fell.
        const bool number = range.length() == 2 && (op.follow == FollowHow::Moves || (op.follow == FollowHow::Same && op.width == 2));
        const std::vector<uint32_t> places = number ? std::vector<uint32_t>{ range.first } : addresses;
        if (op.follow == FollowHow::Same)
        {
            for (auto p : places)
                for (int i = 0; i < op.width && p + uint32_t(i) <= range.last; i++)
                    w.put(t, p + uint32_t(i), uint8_t(now >> (8 * i)));
            break;
        }
        const int whole = op.width == 2 ? 0x10000 : 0x100;
        if (!f.started)
            f = { true, now, double(now), double(now), 0 };
        if (op.follow == FollowHow::Moves)
        {
            // The short way round: 3 to 254 is five down.
            int step = ((now - f.last) % whole + whole + whole / 2) % whole - whole / 2;
            f.owed += step * op.amount;
            int by = int(f.owed);
            f.owed -= by;
            if (by)
                for (auto p : places)
                {
                    bool two = number || (op.width == 2 && p < range.last);
                    int v = (mem.read(t, p) | (two ? mem.read(t, p + 1) << 8 : 0)) + by;
                    w.put(t, p, uint8_t(v));
                    if (two)
                        w.put(t, p + 1, uint8_t(v >> 8));
                }
            f.last = word(op.from->target, op.from->first); // it may be one of the places written
            break;
        }
        // What it has been between, forgotten slowly while it moves, so one odd value (a loading
        // screen) doesn't flatten the rest of the run.
        f.low = std::min(f.low, double(now));
        f.high = std::max(f.high, double(now));
        if (now != f.last)
        {
            f.low += (now - f.low) / 2000;
            f.high += (now - f.high) / 2000;
        }
        f.last = now;
        double low = op.low ? *op.low : f.low, high = op.high ? *op.high : f.high;
        if (high - low < 1)
            break; // it hasn't moved yet
        double at = std::clamp((now - low) / (high - low), 0.0, 1.0);
        for (auto p : addresses)
            w.put(t, p, uint8_t(int(std::lround(op.min + at * (op.max - op.min)))));
        break;
    }

    case OpType::Shuffle:
        for (auto p : addresses)
        {
            uint32_t end = std::min<uint32_t>(p + uint32_t(op.window) - 1, range.last);
            std::vector<uint8_t> bytes;
            for (uint32_t a = p; a <= end; a++)
                bytes.push_back(mem.read(t, a));
            for (size_t i = bytes.size() - 1; i > 0; i--)
                std::swap(bytes[i], bytes[size_t(rng.range(0, int64_t(i)))]);
            for (uint32_t a = p; a <= end; a++)
                w.put(t, a, bytes[a - p]);
        }
        break;

    case OpType::Shift:
    case OpType::Flip:
    case OpType::Levels:
    case OpType::Filter:
    case OpType::Stamp:
    case OpType::Fill:
        break; // area ops: apply_area_op
    case OpType::Echo:
        break; // apply_echo
    case OpType::OpcodeSwap:
    case OpType::BranchFlip:
    case OpType::NopOut:
        break; // code ops: apply_code_op
    case OpType::PointerSwap:
        break; // apply_pointer_swap
    case OpType::Kill:
        break; // tick_rule writes the returns
    case OpType::ScriptSwap:
    case OpType::ScriptNudge:
        break; // apply_script_swap, apply_script_nudge
    case OpType::StateJump:
        break; // apply_state_jump
    case OpType::WordSwap:
        break; // apply_word_swap
    }

    return w.events;
}

std::optional<std::string> validate_op(const Op &op, const AddressRange &range, const MemoryAccess &mem)
{
    auto size = mem.size(range.target);

    switch (op.type)
    {
    case OpType::Add:
        if (op.min > op.max)
            return "min must not be above max";
        if (op.min < -255 || op.max > 255)
            return "min and max must be within -255..255";
        break;

    case OpType::Random:
        // Below 0 is a byte from the top (-1 is 255): for a chip's both-ways settings (#93).
        if (op.min < -128 || op.min > 255)
            return "min must be within -128..255, got " + std::to_string(op.min);
        if (op.max < -128 || op.max > 255)
            return "max must be within -128..255, got " + std::to_string(op.max);
        if (op.min > op.max)
            return "min must not be above max";
        break;

    case OpType::Bitflip:
        if (!op.mask && (op.bits < 1 || op.bits > 8))
            return "bits must be within 1..8";
        break;

    case OpType::Swap:
        if (op.width != 1 && op.width != 2)
            return "width must be 1 or 2";
        if (op.a.has_value() != op.b.has_value())
            return "a fixed swap needs both a and b";
        if (op.a && (*op.a + op.width - 1 >= size || *op.b + op.width - 1 >= size))
            return "a and b must fit inside " + std::string(target_name(range.target));
        if (!op.a && range.length() < uint32_t(op.width))
            return "range is smaller than width";
        break;

    case OpType::Copy:
        if (!op.from)
            return "copy needs a 'from' range";
        if (auto err = validate_range(*op.from, mem))
            return "from: " + *err;
        if (op.length < 1 || op.length > op.from->length())
            return "length must be within 1.." + std::to_string(op.from->length());
        break;

    case OpType::Freeze:
        break;

    case OpType::Follow:
        if (is_code_memory(range.target))
            return "follow works on memory that changes while the game runs, not on rom";
        if (op.width != 1 && op.width != 2)
            return "width must be 1 or 2";
        if (!op.from)
            return "follow needs a 'from': the value it follows";
        if (uint64_t(op.from->first) + uint64_t(op.width) > mem.size(op.from->target))
            return "from: past the end of " + std::string(target_name(op.from->target));
        if (op.min < -128 || op.min > 255 || op.max < -128 || op.max > 255)
            return "min and max must be within -128..255";
        if (op.amount < -16 || op.amount > 16)
            return "times must be within -16..16";
        if ((op.low && (*op.low < 0 || *op.low > 0xFFFF)) || (op.high && (*op.high < 0 || *op.high > 0xFFFF)))
            return "low and high must be within 0..65535";
        if (op.low && op.high && *op.low >= *op.high)
            return "low must be below high";
        break;

    case OpType::Shuffle:
        if (op.window < 2 || op.window > 256)
            return "window must be within 2..256";
        break;

    case OpType::Shift:
    case OpType::Flip:
    case OpType::Levels:
    case OpType::Filter:
    case OpType::Stamp:
    case OpType::Fill:
        break; // area ops: validate_area_op, which knows the rectangle

    case OpType::Echo:
        if (!echo_suits(range.target))
            return "echo works on memory the game itself changes, not on " + std::string(target_name(range.target));
        if (op.frames_ago < 1 || op.frames_ago > kMaxEchoFrames)
            return "frames_ago must be within 1.." + std::to_string(kMaxEchoFrames);
        break;

    case OpType::OpcodeSwap:
    case OpType::BranchFlip:
    case OpType::NopOut:
    case OpType::PointerSwap:
    case OpType::Kill:
    case OpType::ScriptSwap:
        if (range.target != Target::ROM)
            return std::string(op_name(op.type)) + " works on the rom target only";
        break;
    case OpType::ScriptNudge:
        if (range.target != Target::ROM)
            return std::string(op_name(op.type)) + " works on the rom target only";
        if (op.min > op.max)
            return "min must not be above max";
        if (op.min < -255 || op.max > 255)
            return "min and max must be within -255..255";
        if (op.min == 0 && op.max == 0)
            return "min and max can't both be 0";
        break;
    case OpType::WordSwap:
        if (range.target != Target::ROM)
            return "word_swap works on the rom target only";
        if (op.say.size() > 2000)
            return "say must be at most 2000 letters";
        if (!op.say.empty() && typed_words(op.say).empty())
            return "say needs a word of at most 14 letters, a to z";
        break;
    case OpType::StateJump:
        if (range.target != Target::WRAM)
            return std::string(op_name(op.type)) + " works on the wram target only";
        break;
    }
    return std::nullopt;
}

} // namespace corrupt
