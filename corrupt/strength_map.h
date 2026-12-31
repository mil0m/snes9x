#pragma once
#include "trigger.h"
#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace corrupt
{

// Strength maps (UX-19): an input that sets, raises or lowers a rule's strength while you
// play. The map is part of the rule; the engine steps it at the start of each frame from what
// is held (HeldInputs), and its state rides in the rule's runtime, so runs ahead and restores
// carry it. See docs/corruption/2026-12-19-strength-map-plan.md.

// The pads' buttons, one 16-bit word per joypad (the core has eight).
using Pads = std::array<uint16_t, 8>;

// The SNES pad's buttons, as the core's joypad words hold them.
constexpr uint16_t kPadB = 1 << 15, kPadY = 1 << 14, kPadSelect = 1 << 13, kPadStart = 1 << 12, kPadUp = 1 << 11,
                   kPadDown = 1 << 10, kPadLeft = 1 << 9, kPadRight = 1 << 8, kPadA = 1 << 7, kPadX = 1 << 6,
                   kPadL = 1 << 5, kPadR = 1 << 4;
constexpr int kAnyPad = 0; // MapInput::pad: any of the eight
constexpr size_t kMaxMapEntries = 32;

struct MapInput
{
    // A front end's input, as its settings write it ("Keyboard q"); the engine only compares.
    std::string key;
    // Or the game's pad: 1..8, or kAnyPad, with the buttons that must all be down.
    int pad = -1;
    uint16_t buttons = 0;
    // Or one of the game's memory triggers (#91), by name: down while it is true.
    std::string trigger;
    // Counts while it is up instead (UX-20): "a press" is letting go. Inert while unassigned.
    bool not_held = false;

    bool is_pad() const { return pad >= 0 && buttons != 0; }
    bool assigned() const { return !key.empty() || is_pad() || !trigger.empty(); }
    bool operator==(const MapInput &) const = default;
};

enum class MapChange
{
    SetWhileHeld,      // the value while down; let go and it's what it was
    Set,               // each press
    Add,               // each press
    Subtract,          // each press
    AddWhileHeld,      // every frame it's down
    SubtractWhileHeld, // every frame it's down
    // Put the rule's own changes back, newest first (UX-21): `value` of them a frame while
    // down, or a press. The rule doesn't fire in a frame it reverts; the strength stays.
    RevertWhileHeld,
    Revert,
};

// What one step of a revert is (UX-21): all the bytes one firing changed, or one byte.
enum class RevertBy
{
    Firing,
    Byte,
};

struct StrengthMapEntry
{
    MapInput input;
    MapChange change = MapChange::SetWhileHeld;
    double value = 100; // 0..100, decimals allowed
    RevertBy by = RevertBy::Firing; // a revert's step
    bool operator==(const StrengthMapEntry &) const = default;
};

// What is held this frame.
struct HeldInputs
{
    std::set<std::string> keys;
    Pads pads{};
    // The game's triggers some rule names, as the engine read them at the frame's start (#91).
    // A name that isn't here is a trigger the game doesn't have: never down, also not held.
    std::map<std::string, bool> triggers;
    // The notes the game started since the last frame (#99).
    std::vector<Note> notes;
};

// A map's state between frames. `base` keeps decimals (0..100); `now` is what the rule uses,
// a whole number. Negative: not started (the engine starts it from the rule's strength).
struct MapState
{
    double base = -1;
    double now = -1;
    uint32_t held = 0; // bit j: entry j counted as down last frame (a not-held input: up)
    // Reverts owed (UX-21): whole ones are done this frame, the rest carried.
    double revert_firings = 0, revert_bytes = 0;
    bool reverting = false; // a revert entry acted this frame: the rule doesn't fire
    double from = -1; // the strength it started at (or the hand set since): going back to before that gives it back
    bool started() const { return base >= 0; }
};

bool input_down(const MapInput &input, const HeldInputs &held);
// Bit j set: entry j's input is down.
uint32_t held_bits(const std::vector<StrengthMapEntry> &map, const HeldInputs &held);
// One frame: the entries top to bottom; a Set While Held that's down decides `now`.
MapState step_strength_map(const std::vector<StrengthMapEntry> &map, uint32_t held, MapState state);

bool is_revert(MapChange change);
bool has_revert(const std::vector<StrengthMapEntry> &map); // keep a record of the rule's changes

std::optional<std::string> validate_inputs(const std::vector<MapInput> &inputs); // at most kMaxMapEntries
std::optional<std::string> validate_strength_map(const std::vector<StrengthMapEntry> &map);

// Names, for the recipe file and the app.
const char *map_change_name(MapChange change); // "set_while_held", ...
std::optional<MapChange> map_change_from_name(const std::string &name);
const std::vector<uint16_t> &pad_buttons(); // the twelve, in the order a pad dialog lists them
std::string pad_button_name(uint16_t button); // "A"; several: "A+B"
uint16_t pad_button_from_name(const std::string &name); // 0 if unknown
std::string describe_input(const MapInput &input); // "Unassigned", "P2: L", "Any pad: Start", the key, "Trigger: Airborne"

} // namespace corrupt
