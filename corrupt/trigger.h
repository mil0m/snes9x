#pragma once
#include "rng.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace corrupt
{

// Frames are counted from activation: the first frame after turning a recipe on is frame 1.

enum class TriggerType
{
    OnceAtFrame,    // fire on `frame`
    EveryFrames,    // fire on every multiple of `every`
    ChancePerFrame, // fire with probability `chance` each frame
    Hotkey,         // fire on the frame hotkey `hotkey` (1-9) is pressed
    AtLoad,         // fire once when the run starts, before frame 1 (frame 0): classic ROM corruption
    TurnsTrue,      // fire in the frame the memory trigger `turns` turns true (UX-38)
    TurnsFalse,     // or false
};

struct FrameWindow
{
    uint64_t start = 0; // inclusive
    uint64_t end = 0;   // inclusive
};

struct Trigger
{
    TriggerType type = TriggerType::EveryFrames;
    uint64_t frame = 1;
    uint32_t every = 60;
    double chance = 0.0;
    int hotkey = 1;
    std::optional<FrameWindow> window;
    // A gate from the game's memory (#90): the name of one of the game's memory triggers. The
    // rule only fires in frames where it is true (with only_while_not: where it isn't). Empty:
    // no gate. The engine checks it, before should_fire; at_load rules have none.
    std::string only_while;
    bool only_while_not = false;
    // TurnsTrue and TurnsFalse: that trigger's name. What it was the frame before is the engine's
    // to know, so it decides; should_fire says yes. No only_while with these.
    std::string turns;

    bool on_turn() const { return type == TriggerType::TurnsTrue || type == TriggerType::TurnsFalse; }
    // The memory trigger it names, either way; empty: none.
    const std::string &named() const { return on_turn() ? turns : only_while; }
};

constexpr uint16_t hotkey_bit(int hotkey) { return uint16_t(1u << hotkey); }

bool should_fire(const Trigger &t, uint64_t frame, Rng &rng, uint16_t pressed_hotkeys);
std::optional<std::string> validate_trigger(const Trigger &t);

const char *trigger_name(TriggerType t);
std::optional<TriggerType> parse_trigger(std::string_view name);

} // namespace corrupt
