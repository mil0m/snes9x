#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corrupt
{

// A recipe's script (UX-41): whole-number variables, `if`, and triggers of its own, moved by the
// game's memory triggers. Not Lua: everything it remembers is a handful of numbers (ScriptState),
// so a rollback or a test ahead has it as it was, and with no loops it always finishes, whoever
// wrote it. See docs/corruption/2026-12-31-trigger-scripts-plan.md.
//
//     var jumps = 0
//     trigger Three jumps
//
//     on Jumping
//         jumps += 1
//         if jumps > 2
//             jumps = 0
//             fire Three jumps
//         end
//     end

constexpr size_t kMaxScriptBytes = 64 * 1024;
constexpr size_t kMaxScriptVariables = 256;
constexpr size_t kMaxScriptTriggers = 64;
constexpr int kMaxScriptDepth = 64; // ifs and brackets inside each other

struct ScriptError
{
    int line = 0; // from 1; 0: the script as a whole
    std::string what;
};

struct ScriptProgram; // as parsed (trigger_script.cpp)

// What a script remembers between frames.
struct ScriptState
{
    std::vector<int32_t> values;  // the variables', in the order they are declared
    std::vector<uint8_t> on;      // its own triggers: true now
    std::vector<uint8_t> fired;   // of those: only for this frame
    std::vector<uint32_t> times;  // how often each of its own turned true
    std::vector<int8_t> seen;     // every trigger it names, as it saw it last frame; -1: not yet
    bool operator==(const ScriptState &) const = default;
};

class TriggerScript
{
  public:
    TriggerScript(); // an empty one: does nothing
    // Nothing when it has a mistake; then `error` says which. An empty text is an empty script.
    static std::optional<TriggerScript> parse(std::string_view text, ScriptError &error);

    bool empty() const;
    const std::vector<std::string> &own_triggers() const; // declared with `trigger`
    const std::vector<std::string> &variables() const;
    // The triggers of the game it listens to or asks about, each once.
    const std::vector<std::string> &game_triggers() const;
    bool owns(const std::string &trigger) const;

    ScriptState start() const; // the variables as declared, no trigger on
    // One frame. `now`: the game's triggers as read at its start; one that isn't in it is one
    // the game doesn't have: false, and it never turns. `frame` counts from the run's start, for
    // `every N frames`. Blocks see the script's own triggers as the frame before left them.
    void step(ScriptState &state, const std::map<std::string, bool> &now, uint64_t frame) const;

  private:
    std::shared_ptr<const ScriptProgram> program;
};

// The text with one of the game's triggers renamed wherever it is named (not one of the script's own).
std::string rename_in_script(const std::string &text, const std::string &from, const std::string &to);

} // namespace corrupt
