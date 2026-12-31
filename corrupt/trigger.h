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
    Note,           // fire as the game's music or sounds start a note (#99)
    AtLoad,         // fire once when the run starts, before frame 1 (frame 0): classic ROM corruption
    TurnsTrue,      // fire in the frame the memory trigger `turns` turns true (UX-38)
    TurnsFalse,     // or false
};

// A note the game's sound chip started: one of its eight voices (0..7) and the number of the
// instrument it plays, as the game counts them.
struct Note
{
    uint8_t voice = 0;
    uint8_t instrument = 0;
    bool operator==(const Note &) const = default;
};
// Which notes count (#99).
struct NoteFilter
{
    int voice = 0;       // 1..8; 0: any
    int instrument = -1; // 0..255; -1: any
    bool matches(const Note &n) const
    {
        return (voice == 0 || n.voice + 1 == voice) && (instrument < 0 || n.instrument == instrument);
    }
    bool operator==(const NoteFilter &) const = default;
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
    NoteFilter note;
    uint32_t every_notes = 1; // Note: on every so many of them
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
// Beside the pressed hotkeys (1..9): a note this rule waits for started. The engine counts them.
constexpr uint16_t kNoteBit = 1;

bool should_fire(const Trigger &t, uint64_t frame, Rng &rng, uint16_t pressed_hotkeys);
std::optional<std::string> validate_trigger(const Trigger &t);

const char *trigger_name(TriggerType t);
std::optional<TriggerType> parse_trigger(std::string_view name);

} // namespace corrupt
