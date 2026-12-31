#pragma once
#include "crash_detector.h"
#include "patches.h"
#include "policy.h"
#include "rule.h"

#include <optional>
#include <string>
#include <vector>

namespace corrupt
{

struct GameId
{
    std::string title;
    std::string sha256; // lowercase hex of the ROM's SHA-256
    std::string crc32;  // 8 hex digits, informational
};

// A place the recipe names (UX-14): drawn on the pixel map, or typed. Rules say which area
// they are on (`Rule.area`), and paint is the patched bytes inside it.
struct RecipeArea
{
    std::string name;
    Region where;
};

// How far ahead a live ROM change is tested, unless the recipe says (#52). It was 3 until
// 2026-12-21: 1 caught as much and lands three times sooner (the spread test plan's numbers).
constexpr double kTestFirstSeconds = 1;

struct Recipe
{
    static constexpr int kFormat = 1;

    std::string name;
    std::string notes;
    GameId game;
    uint64_t seed = 0;
    double intensity = 1.0; // 0..1, multiplies every rule's intensity (the panel's Chaos slider)
    std::string anchor_state; // phase 3: save state the recipe starts from
    std::vector<Rule> rules;
    std::vector<RecipeArea> areas; // named places (UX-14), in the order they were made
    std::vector<Patch> patches; // painted or imported bytes, applied as a run starts
    std::vector<Pin> pins;      // kept ROM changes (survivors), applied as a run starts, before the rules
    std::vector<Switch> switches; // kill switches (#34): flipped by their hotkeys, some off from the start
    std::vector<Protect> protects; // functions guarded from every rule and from paint (#58)
    std::vector<Change> changes;   // changes in functions (#60): toggled by their hotkeys, most on from the start

    // When the recipe changes the ROM as it starts (rom_at_start, run_control.h): reset the game, so it
    // boots from the changed ROM. False: the changes go in under the running game (UX-34).
    bool reset_at_start = true;
    // Pressing one of these puts everything back to normal while the corruption goes on (UX-40),
    // as the panel's button does.
    std::vector<MapInput> reset_on;

    // Unset means "use the session's choice" (default policy, default detection).
    std::optional<PolicyKind> crash_policy;
    std::optional<RomPolicy> rom_policy; // for changed ROM bytes blamed by use
    // The instant revert (#51), on when unset: a changed ROM byte that sends the CPU into
    // non-code is fixed at once and the frame played again. Off: the guard catches it later.
    std::optional<bool> instant_revert;
    // Test before applying (#52): how many seconds ahead each live ROM change is played,
    // unseen, before it reaches the game (re-rolled or skipped if it crashes). Unset: the
    // default (3); 0: off.
    std::optional<double> test_first; // unset: kTestFirstSeconds
    std::optional<DetectorConfig> crash_detection;
};

// Whether the recipe names this memory trigger (#90): a rule's When, a strength map's input, or
// what resets it.
inline bool uses_trigger(const Recipe &recipe, const std::string &name)
{
    for (auto &rule : recipe.rules)
    {
        if (!name.empty() && rule.when.named() == name)
            return true;
        for (auto &e : rule.strength_map)
            if (e.input.trigger == name)
                return true;
    }
    for (auto &input : recipe.reset_on)
        if (!name.empty() && input.trigger == name)
            return true;
    return false;
}

inline void rename_trigger_in(Recipe &recipe, const std::string &from, const std::string &to)
{
    for (auto &rule : recipe.rules)
    {
        if (rule.when.only_while == from)
            rule.when.only_while = to;
        if (rule.when.turns == from)
            rule.when.turns = to;
        for (auto &e : rule.strength_map)
            if (e.input.trigger == from)
                e.input.trigger = to;
    }
    for (auto &input : recipe.reset_on)
        if (input.trigger == from)
            input.trigger = to;
}

// The triggers of `all` the recipe names, to send along with it (UX-26): their named areas as
// plain addresses, since whoever gets it doesn't have the names.
inline MemoryTriggers triggers_of(const Recipe &recipe, const MemoryTriggers &all)
{
    MemoryTriggers out;
    for (auto &[name, t] : all)
        if (uses_trigger(recipe, name))
            out.emplace(name, t).first->second.region.clear();
    return out;
}

} // namespace corrupt
