#pragma once
#include "area_ops.h"
#include "calls.h"
#include "code_aim.h"
#include "crash_map.h"
#include "echo.h"
#include "memory_trigger.h"
#include "memory.h"
#include "ops.h"
#include "pointer_swap.h"
#include "ram_behaviour.h"
#include "revert_log.h"
#include "script_swap.h"
#include "words.h"
#include "state_jump.h"
#include "strength_map.h"
#include "trigger.h"

#include <string>
#include <vector>

namespace corrupt
{

enum class Pick
{
    Fresh,  // new random addresses on every firing
    Sticky, // pick once, then keep hitting the same addresses
};

struct Rule
{
    std::string name;
    AddressRange range;
    std::string region; // named region the range came from, kept for saving; empty if literal
    // The recipe's area it's on (UX-14), by name: it moves when the area does. Empty: its own
    // place. Never set together with `region`.
    std::string area;
    // A rectangle instead of a plain range: range.first is its top-left byte and range.last
    // its bottom-right one (keep them in step with set_rect).
    std::optional<Rect> rect;
    // Or a shape (UX-17): range.first and range.last are its first and last byte (set_shape).
    std::optional<Shape> shape;
    // The bits of each byte it may change (#90, Region::bits): whatever the op writes, the
    // other bits stay as the game has them.
    uint8_t bits = 0xFF;
    Op op;
    Trigger when;
    uint32_t count = 1;
    Pick pick = Pick::Fresh;
    bool enabled = true;
    double intensity = 1.0; // 0..1, scales count and the op's strength
    bool avoid_hot = false; // skip addresses the crash map has learned are dangerous
    // Test before applying (#52), for a rule on code memory: always, never, or (unset) as the
    // recipe says. The player's switch, when off, beats all three.
    std::optional<bool> test_first;
    Aim aim;                // ROM only: pick bytes by their role in the code map
    RamKindSet behaviour = 0; // work RAM only: pick bytes by what the game does with them (#96)
    bool showing = false;   // work RAM only: pick bytes that do something when they're changed, and can be (#114)
    uint64_t salt = 0;      // mixed into this rule's seed; re-rolling one rule changes it
    // Inputs that move `intensity` while corrupting (UX-19); empty: none.
    std::vector<StrengthMapEntry> strength_map;
    // Base strength on reset (UX-23): 0..100, the strength each run starts at while the map has
    // entries; -1: none, a run starts where the last one left it.
    int strength_reset = -1;
};

// The most bytes a rule picks at a time, in a file and in the editor.
constexpr uint32_t kMaxCount = 1000000;
constexpr uint32_t kEveryWord = 100000; // a word rule's count from here on says "every word" (#133)
constexpr uint64_t kMaxCopied = uint64_t(1) << 22; // bytes a firing of Copy writes at most

// What a rule remembers between frames. Reset when the recipe is (re)started.
struct RuleRuntime
{
    OpState op_state;
    std::vector<uint32_t> sticky;
    uint64_t firings = 0;
    uint64_t notes = 0; // matching ones since the run started (#99)
    // A kill with put_back (#61): writes to undo at a frame, if the byte still holds them.
    struct PutBack
    {
        uint64_t frame;
        WriteEvent write;
    };
    std::vector<PutBack> put_backs;
    MapState map;      // the strength map's (UX-19)
    RevertLog revert;  // what it changed, while its map has a Revert entry (UX-21)
    EchoLog echo;      // an echo's place as the last frames started (#94)
};

// Whether the rule picks from what the game was seen doing: the code map (an aim, or a code
// op) or the jump tables (a jump op).
inline bool needs_aim(const Rule &rule)
{
    return rule.aim.active() || is_code_op(rule.op.type) || is_jump_op(rule.op.type) || is_function_op(rule.op.type) ||
           is_script_op(rule.op.type) || is_state_op(rule.op.type) || is_word_op(rule.op.type) || rule.behaviour || rule.showing;
}

// For a rule that needs aim: the ROM offsets it may pick (worked out once per run), and
// the code map, which code ops read widths from. A jump op gets its slots instead, and a
// function op the functions it may turn off.
struct AimedBytes
{
    const std::vector<uint32_t> *bytes = nullptr;
    std::span<const uint8_t> flags;
    const std::vector<SwapSlot> *swaps = nullptr; // not "slots": a Qt macro
    const std::vector<Function> *functions = nullptr;
    const std::vector<ScriptSlot> *script_slots = nullptr; // a script op's places (#44)
    const std::vector<StateTarget> *states = nullptr;      // a state jump's slots (#33)
    const WordAim *words = nullptr;                        // a word op's words (#133)
    const std::function<bool(uint32_t)> *state_in_play = nullptr; // ...and whether the game is reading one
};

// The offsets the rule may pick from the ROM and code map as they are now. With
// aim.in_busy_functions, only those `busy` marks (none when it's null); with aim.low_risk,
// only those `low_risk` marks (likewise).
std::vector<uint32_t> aim_rule(const Rule &rule, std::span<const uint8_t> rom, std::span<const uint8_t> flags,
                               const HotMask *busy = nullptr, const HotMask *low_risk = nullptr);

// Rules that pick from what the game was seen doing (pointer swaps, turning functions off,
// script ops) don't need their range to match the ROM: a starter written for any game covers a
// big one. Their ROM ranges that start inside the ROM and end past it are trimmed to its last
// byte. Returns how many were.
size_t fit_aimed_ranges(std::vector<Rule> &rules, size_t rom_size);

// Runs one rule for one frame. `frame` counts from activation, starting at 1.
// `scale` multiplies the rule's intensity (the recipe's intensity). With rule.avoid_hot,
// writes to bytes that `hot` marks are skipped, and every other write is the same as without
// it (values are still drawn for the skipped ones). Rules without it, or an empty mask,
// replay exactly as before. Every rule skips the bytes `locked` marks (pass them inside `hot`
// too, for avoiding rules).
std::vector<WriteEvent> tick_rule(const Rule &rule, RuleRuntime &rt, MemoryAccess &mem,
                                  uint64_t seed, uint32_t rule_index, uint64_t frame,
                                  uint16_t pressed_hotkeys, double scale = 1.0, const HotMask *hot = nullptr,
                                  const HotMask *locked = nullptr, const AimedBytes *aimed = nullptr);

std::optional<std::string> validate_rule(const Rule &rule, const MemoryAccess &mem);

// The op as a rule at `intensity` (0..1, its own times the recipe's) runs it: Add's range and
// Flip bits' count shrink toward +-1, never to nothing; other ops are unchanged.
Op scaled_op(const Op &op, double intensity);

// Makes the rule cover a rectangle with its top-left at `start` (range.last follows).
void set_rect(Rule &rule, Target target, uint32_t start, Rect rect);
// Makes the rule cover a shape (its range follows).
void set_shape(Rule &rule, Target target, Shape shape);
// Where the rule works, and putting it somewhere else (its names are left as they are).
inline Region place_of(const Rule &rule)
{
    Region where(rule.range, rule.rect, rule.shape);
    where.bits = rule.bits;
    return where;
}
// A rectangle's range runs over the bytes beside it, and a shape's is only its ends: drops the
// items (`offset_of` each) that aren't in the rule's place.
template <typename T, typename F>
void keep_inside(const Rule &rule, std::vector<T> &items, F offset_of)
{
    if (!rule.rect && !rule.shape)
        return;
    Region place = place_of(rule);
    std::erase_if(items, [&](const T &item) { return !place.contains(offset_of(item)); });
}
inline void set_place(Rule &rule, const Region &where)
{
    rule.range = where;
    rule.rect = where.rect;
    rule.shape = where.shape;
    rule.bits = where.bits;
}

} // namespace corrupt
