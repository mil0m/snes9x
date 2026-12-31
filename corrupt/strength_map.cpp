#include "strength_map.h"

#include <algorithm>
#include <cmath>

namespace corrupt
{

namespace
{
bool really_down(const MapInput &input, const HeldInputs &held)
{
    if (!input.key.empty())
        return held.keys.count(input.key) > 0;
    if (input.pad == kAnyPad)
        return std::any_of(held.pads.begin(), held.pads.end(),
                           [&](uint16_t p) { return (p & input.buttons) == input.buttons; });
    if (input.pad < 1 || input.pad > int(held.pads.size()))
        return false;
    return (held.pads[input.pad - 1] & input.buttons) == input.buttons;
}
} // namespace

bool input_down(const MapInput &input, const HeldInputs &held)
{
    if (!input.assigned())
        return false;
    if (!input.trigger.empty())
    {
        auto it = held.triggers.find(input.trigger);
        return it != held.triggers.end() && it->second != input.not_held;
    }
    return really_down(input, held) != input.not_held;
}

uint32_t held_bits(const std::vector<StrengthMapEntry> &map, const HeldInputs &held)
{
    uint32_t bits = 0;
    for (size_t j = 0; j < map.size() && j < 32; j++)
        if (input_down(map[j].input, held))
            bits |= 1u << j;
    return bits;
}

MapState step_strength_map(const std::vector<StrengthMapEntry> &map, uint32_t held, MapState state)
{
    double base = std::clamp(state.base, 0.0, 100.0);
    std::optional<double> set_now;
    state.reverting = false;
    for (size_t j = 0; j < map.size() && j < 32; j++)
    {
        auto &e = map[j];
        if (!e.input.assigned())
            continue;
        bool down = held & (1u << j);
        bool pressed = down && !(state.held & (1u << j));
        switch (e.change)
        {
        case MapChange::SetWhileHeld:
            if (down)
                set_now = e.value;
            break;
        case MapChange::Set:
            if (pressed)
                base = e.value;
            break;
        case MapChange::Add:
            if (pressed)
                base += e.value;
            break;
        case MapChange::Subtract:
            if (pressed)
                base -= e.value;
            break;
        case MapChange::AddWhileHeld:
            if (down)
                base += e.value;
            break;
        case MapChange::SubtractWhileHeld:
            if (down)
                base -= e.value;
            break;
        case MapChange::RevertWhileHeld:
        case MapChange::Revert:
            if (e.change == MapChange::RevertWhileHeld ? down : pressed)
            {
                (e.by == RevertBy::Byte ? state.revert_bytes : state.revert_firings) += e.value;
                state.reverting = true;
            }
            break;
        }
        base = std::clamp(base, 0.0, 100.0);
    }
    state.base = base;
    state.now = std::round(std::clamp(set_now.value_or(base), 0.0, 100.0));
    state.held = held;
    return state;
}

bool is_revert(MapChange change)
{
    return change == MapChange::RevertWhileHeld || change == MapChange::Revert;
}

bool has_revert(const std::vector<StrengthMapEntry> &map)
{
    return std::any_of(map.begin(), map.end(), [](auto &e) { return is_revert(e.change); });
}

static std::optional<std::string> validate_input(const MapInput &in)
{
    if (in.pad > 8 || (in.pad >= 0 && in.buttons == 0) || (in.pad < 0 && in.buttons))
        return "no such pad button";
    if (!in.trigger.empty() && (!in.key.empty() || in.pad >= 0))
        return "a trigger, a key or a pad button, not two";
    return std::nullopt;
}

std::optional<std::string> validate_inputs(const std::vector<MapInput> &inputs)
{
    if (inputs.size() > kMaxMapEntries)
        return "at most " + std::to_string(kMaxMapEntries) + " inputs";
    for (size_t j = 0; j < inputs.size(); j++)
        if (auto err = validate_input(inputs[j]))
            return "input " + std::to_string(j + 1) + ": " + *err;
    return std::nullopt;
}

std::optional<std::string> validate_strength_map(const std::vector<StrengthMapEntry> &map)
{
    if (map.size() > kMaxMapEntries)
        return "a strength map holds at most " + std::to_string(kMaxMapEntries) + " entries";
    for (size_t j = 0; j < map.size(); j++)
    {
        std::string entry = "strength map entry " + std::to_string(j + 1) + ": ";
        if (!(map[j].value >= 0.0 && map[j].value <= 100.0))
            return entry + "the value must be 0 to 100";
        if (auto err = validate_input(map[j].input))
            return entry + *err;
    }
    return std::nullopt;
}

namespace
{
struct ChangeName
{
    MapChange change;
    const char *name;
};
constexpr ChangeName kChanges[] = { { MapChange::SetWhileHeld, "set_while_held" }, { MapChange::Set, "set" },
                                    { MapChange::Add, "add" },
                                    { MapChange::Subtract, "subtract" },
                                    { MapChange::AddWhileHeld, "add_while_held" },
                                    { MapChange::SubtractWhileHeld, "subtract_while_held" },
                                    { MapChange::RevertWhileHeld, "revert_while_held" },
                                    { MapChange::Revert, "revert" } };

struct ButtonName
{
    uint16_t button;
    const char *name;
};
constexpr ButtonName kButtons[] = { { kPadA, "A" },         { kPadB, "B" },       { kPadX, "X" },
                                    { kPadY, "Y" },         { kPadL, "L" },       { kPadR, "R" },
                                    { kPadStart, "Start" }, { kPadSelect, "Select" }, { kPadUp, "Up" },
                                    { kPadDown, "Down" },   { kPadLeft, "Left" }, { kPadRight, "Right" } };
} // namespace

const char *map_change_name(MapChange change)
{
    for (auto &c : kChanges)
        if (c.change == change)
            return c.name;
    return "set_while_held";
}

std::optional<MapChange> map_change_from_name(const std::string &name)
{
    for (auto &c : kChanges)
        if (name == c.name)
            return c.change;
    return std::nullopt;
}

const std::vector<uint16_t> &pad_buttons()
{
    static const std::vector<uint16_t> all = [] {
        std::vector<uint16_t> v;
        for (auto &b : kButtons)
            v.push_back(b.button);
        return v;
    }();
    return all;
}

std::string pad_button_name(uint16_t buttons)
{
    std::string out;
    for (auto &b : kButtons)
        if (buttons & b.button)
            out += (out.empty() ? "" : "+") + std::string(b.name);
    return out;
}

uint16_t pad_button_from_name(const std::string &name)
{
    uint16_t out = 0;
    size_t start = 0;
    while (start <= name.size())
    {
        size_t plus = name.find('+', start);
        std::string part = name.substr(start, plus == std::string::npos ? std::string::npos : plus - start);
        uint16_t one = 0;
        for (auto &b : kButtons)
            if (part == b.name)
                one = b.button;
        if (!one)
            return 0;
        out |= one;
        if (plus == std::string::npos)
            break;
        start = plus + 1;
    }
    return out;
}

std::string describe_input(const MapInput &input)
{
    if (!input.assigned())
        return "Unassigned";
    if (!input.trigger.empty())
        return (input.not_held ? "Not: " : "Trigger: ") + input.trigger;
    std::string what = input.key;
    if (what.empty())
        what = (input.pad == kAnyPad ? "Any pad" : "P" + std::to_string(input.pad)) + ": " + pad_button_name(input.buttons);
    return input.not_held ? "Not held: " + what : what;
}

} // namespace corrupt
