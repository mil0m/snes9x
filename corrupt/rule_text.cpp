#include "rule_text.h"
#include "chips.h"

#include "area_ops.h"
#include "code_aim.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace corrupt
{

namespace
{

std::string hex2(uint8_t v)
{
    char buf[8];
    snprintf(buf, sizeof(buf), "0x%02X", v);
    return buf;
}

std::string plural(long n, const char *word)
{
    return std::to_string(n) + " " + word + (n == 1 ? "" : "s");
}

// "50%", "12.5%", "0.5%": a dampened strength isn't rounded away.
std::string percent(double fraction)
{
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", fraction * 100.0);
    std::string text = buf;
    if (text.size() > 2 && text.compare(text.size() - 2, 2, ".0") == 0)
        text.resize(text.size() - 2);
    return text + "%";
}

} // namespace

std::string describe_strength(const Rule &rule, double all_rules)
{
    double own = std::clamp(rule.intensity, 0.0, 1.0);
    all_rules = std::clamp(all_rules, 0.0, 1.0);
    double e = std::clamp(rule.intensity * all_rules, 0.0, 1.0); // as tick_rule
    std::string text = "At " + percent(e);
    if (all_rules < 1.0)
        text += " (" + percent(own) + " × " + percent(all_rules) + " for all rules)";
    text += ": ";
    if (e <= 0.0)
        return text + "it does nothing.";

    const Op &op = rule.op;
    bool whole = is_area_op(op.type) || (op.type == OpType::Swap && op.a && op.b);
    const char *verb = op.type == OpType::Kill ? "turns off" : whole && op.type == OpType::Swap ? "swaps"
                       : op.type == OpType::PointerSwap || op.type == OpType::ScriptSwap   ? "swaps"
                       : is_word_op(op.type)                                               ? "changes"
                       : op.type == OpType::ScriptNudge                                    ? "nudges an argument of"
                       : op.type == OpType::StateJump                                      ? "sets"
                                                                                           : "changes";
    auto things = [&](long n) {
        if (op.type == OpType::PointerSwap)
            return std::to_string(n) + (n == 1 ? " jump table entry" : " jump table entries");
        if (is_script_op(op.type))
            return std::to_string(n) + (n == 1 ? " script command" : " script commands");
        if (is_word_op(op.type))
            return plural(n, "word");
        if (op.type == OpType::StateJump)
            return std::to_string(n) + (n == 1 ? " state variable" : " state variables");
        return plural(n, is_code_op(op.type) ? "instruction" : op.type == OpType::Kill ? "function" : is_chip(rule.range.target) ? "setting" : "byte");
    };
    // Add and Flip bits also hit softer (scaled_op); the rest only do less of it.
    std::string how;
    Op scaled = scaled_op(op, e);
    if (op.type == OpType::Add || op.type == OpType::ScriptNudge)
    {
        how = ", adding " + std::to_string(scaled.min) + ".." + std::to_string(scaled.max);
        if (scaled.min != op.min || scaled.max != op.max)
            how += " instead of " + std::to_string(op.min) + ".." + std::to_string(op.max);
    }
    else if (op.type == OpType::Bitflip && !op.mask)
    {
        how = ", flipping " + plural(scaled.bits, "bit");
        if (scaled.bits != op.bits)
            how += " instead of " + std::to_string(op.bits);
    }

    if (is_word_op(op.type) && rule.count >= kEveryWord)
        return text + "it changes " + (e < 1 ? percent(e) + " of the game's words" : "every word of the game") + " each time it fires.";

    double expected = rule.count * e;
    std::string what = whole ? std::string(verb) + (op.type == OpType::Swap ? " the pair" : " the whole area") : "";
    if (expected < 1.0)
    {
        char chances[48];
        if (expected <= 0.5)
            snprintf(chances, sizeof(chances), "about 1 in %ld", std::lround(1.0 / expected));
        else
            snprintf(chances, sizeof(chances), "about %s", percent(expected).c_str());
        if (!whole)
            what = std::string(verb) + " " + things(1);
        return text + "it fires on " + chances + " of its chances, and then " + what + how + ".";
    }
    if (!whole)
    {
        long n = std::max(1L, std::lround(expected));
        what = std::string(verb) + " " + (n < long(rule.count) ? std::to_string(n) + " of its " + things(long(rule.count))
                                                              : things(n));
    }
    return text + what + " each time it fires" + how + ".";
}

std::string describe_op(const Rule &rule)
{
    const Op &op = rule.op;
    std::string text;
    switch (op.type)
    {
    case OpType::Add:
        text = "add " + std::to_string(op.min) + ".." + std::to_string(op.max) + (op.clamp ? " clamped" : "");
        break;
    case OpType::Random:
        if (is_chip(rule.range.target) && rule.range.length() == 1) // in the setting's own words (#93)
        {
            auto words = [&](int v) { return chip_value_text(rule.range.target, rule.range.first, v); };
            return op.min == op.max ? "set to " + words(op.min) : "random, " + words(op.min) + " to " + words(op.max);
        }
        text = "random " + std::to_string(op.min) + ".." + std::to_string(op.max);
        break;
    case OpType::Bitflip:
        text = op.mask ? "xor " + hex2(*op.mask) : "flip " + plural(op.bits, "bit");
        break;
    case OpType::Swap:
        if (op.a && op.b) // a fixed pair: count doesn't apply
            return "swap " + hex_address(*op.a, rule.range.target) + " <-> " + hex_address(*op.b, rule.range.target) + (op.width == 2 ? ", 16-bit" : "");
        text = "swap with random";
        break;
    case OpType::Copy:
        text = "copy " + plural(long(op.length), "byte") + " from " +
               target_name(op.from ? op.from->target : rule.range.target);
        break;
    case OpType::Freeze:
        text = op.value ? "freeze at " + hex2(*op.value) : "freeze as hit";
        break;
    case OpType::Follow:
    {
        std::string what = op.from ? std::string(target_name(op.from->target)) + " " + hex_address(op.from->first, op.from->target) : "?";
        if (op.width == 2)
            what += " (16-bit)";
        if (op.follow == FollowHow::Same)
            return "same as " + what;
        if (op.follow == FollowHow::Moves)
        {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.3g", op.amount);
            return "moves as " + what + (op.amount == 1 ? "" : std::string(" does, times ") + buf);
        }
        bool one = is_chip(rule.range.target) && rule.range.length() == 1;
        auto words = [&](int v) { return one ? chip_value_text(rule.range.target, rule.range.first, v) : std::to_string(v); };
        return "follows " + what + ", " + words(op.min) + " to " + words(op.max);
    }
    case OpType::Shuffle:
        text = "shuffle " + plural(op.window, "byte");
        break;
    case OpType::Shift:
        return "shift " + std::to_string(op.dx) + ", " + std::to_string(op.dy) + (op.wrap ? "" : ", no wrap");
    case OpType::Flip:
        return op.axis == Axis::Both ? "flip both ways" : std::string("flip ") + axis_name(op.axis);
    case OpType::Levels:
    {
        if (op.curve == Curve::Invert)
            return "invert";
        char buf[48];
        snprintf(buf, sizeof(buf), "%s %g", curve_name(op.curve), op.amount);
        return buf;
    }
    case OpType::Filter:
        return std::string(kernel_name(op.kernel)) + " filter";
    case OpType::Stamp:
        return "stamp from " + hex_address(op.source, rule.range.target);
    case OpType::Fill:
        if (is_chip(rule.range.target) && rule.range.length() == 1)
            return "set to " + chip_value_text(rule.range.target, rule.range.first, op.value.value_or(0));
        return "fill " + hex2(op.value.value_or(0));
    case OpType::Echo:
    {
        char buf[48];
        snprintf(buf, sizeof(buf), "back to %.3g s ago", op.frames_ago / 60.0);
        return buf;
    }
    case OpType::OpcodeSwap: text = "swap opcodes"; break;
    case OpType::BranchFlip: text = "flip branches"; break;
    case OpType::NopOut: text = "NOP out"; break;
    case OpType::PointerSwap:
        text = std::string("swap pointers") + (op.mutual ? " both ways" : "") + (op.likely ? " (unused entries too)" : "");
        break;
    case OpType::WordSwap:
        text = !op.say.empty() ? "put in words of your own: " + (op.say.size() > 40 ? op.say.substr(0, 40) + "..." : op.say)
               : op.scramble   ? "mix up the letters of words"
                               : "swap words";
        break;
    case OpType::ScriptSwap:
    case OpType::ScriptNudge:
    {
        text = op.type == OpType::ScriptSwap ? "swap script commands"
                                             : "nudge script arguments " + std::to_string(op.min) + ".." + std::to_string(op.max);
        if (op.engine)
        {
            char site[24];
            std::snprintf(site, sizeof site, " (engine at 0x%06X)", *op.engine);
            text += site;
        }
        break;
    }
    case OpType::StateJump:
        text = "jump to another state";
        if (op.engine)
        {
            char site[32];
            std::snprintf(site, sizeof site, " (the jump at 0x%06X)", *op.engine);
            text += site;
        }
        break;
    case OpType::Kill:
        text = op.any ? "turn functions off (any)" : op.showing ? "turn functions off (that show)" : "turn busy functions off";
        if (op.put_back == 1) // skipped beats (#105)
            text += ", for that frame only";
        else if (op.put_back)
        {
            char back[48];
            std::snprintf(back, sizeof back, ", back on after %g s", op.put_back / 60.0);
            text += back;
        }
        break;
    }
    if (is_word_op(op.type) && rule.count >= kEveryWord)
        return text + ", all of them";
    return text + " x" + std::to_string(rule.count);
}

std::string describe_trigger(const Trigger &t)
{
    std::string text;
    switch (t.type)
    {
    case TriggerType::OnceAtFrame: text = "once at frame " + std::to_string(t.frame); break;
    case TriggerType::EveryFrames: text = t.every == 1 ? "every frame" : "every " + std::to_string(t.every) + " frames"; break;
    case TriggerType::ChancePerFrame:
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%.3g%% per frame", t.chance * 100.0);
        text = buf;
        break;
    }
    case TriggerType::Hotkey: text = "button " + std::to_string(t.hotkey); break;
    case TriggerType::Note:
        text = t.every_notes == 1 ? "every note" : "every " + std::to_string(t.every_notes) + " notes";
        if (t.note.voice)
            text += " of voice " + std::to_string(t.note.voice);
        if (t.note.instrument >= 0)
            text += (t.note.voice ? ", instrument " : " of instrument ") + std::to_string(t.note.instrument);
        break;
    case TriggerType::AtLoad: text = "once at load"; break;
    case TriggerType::TurnsTrue: text = "when " + t.turns + " turns true"; break;
    case TriggerType::TurnsFalse: text = "when " + t.turns + " turns false"; break;
    }
    if (t.window)
        text += ", frames " + std::to_string(t.window->start) + "-" + std::to_string(t.window->end);
    if (!t.only_while.empty() && t.type != TriggerType::AtLoad)
        text += (t.only_while_not ? ", while not " : ", while ") + t.only_while;
    return text;
}

namespace
{
// " (bit 3)", " (bits 0x0C)": a place of some bits (#90).
std::string bits_text(uint8_t bits)
{
    if (bits == 0xFF)
        return {};
    if (int b = single_bit(bits); b >= 0)
        return " (bit " + std::to_string(b) + ")";
    return " (bits " + hex2(bits) + ")";
}
std::string range_text(const Rule &rule);
} // namespace

std::string describe_range(const Rule &rule)
{
    return range_text(rule) + bits_text(rule.bits);
}

namespace
{
std::string range_text(const Rule &rule)
{
    std::string where = target_name(rule.range.target);
    if (is_chip(rule.range.target) && !rule.region.empty())
        return where + " · " + rule.region; // "sound · Echo: time"
    if (!rule.area.empty())
        return where + " " + rule.area;
    if (!rule.region.empty())
        return where + " " + rule.region;
    if (rule.shape)
        return where + " " + std::to_string(rule.shape->bytes()) + " bytes in a shape, " +
               hex_address(rule.range.first, rule.range.target) + ".." + hex_address(rule.range.last, rule.range.target);
    if (rule.rect)
        return where + " " + std::to_string(rule.rect->width) + "x" + std::to_string(rule.rect->height) + " at " +
               hex_address(rule.range.first, rule.range.target) + " (rows of " + std::to_string(rule.rect->row) + ")";
    if (!rule.region.empty())
        return where + " " + rule.region;
    return where + " " + hex_address(rule.range.first, rule.range.target) + ".." +
           hex_address(rule.range.last, rule.range.target);
}
} // namespace

std::string describe_aim(const Aim &aim)
{
    auto names = [](const std::vector<OpClass> &list) {
        std::string out;
        for (auto c : list)
            out += (out.empty() ? "" : ", ") + std::string(class_name(c));
        return out;
    };
    std::string role;
    switch (aim.role)
    {
    case Role::Any: break;
    case Role::Opcode: role = "opcodes"; break;
    case Role::Operand: role = "operands"; break;
    case Role::Code: role = "code"; break;
    case Role::Data: role = "data"; break;
    case Role::Dma: role = "DMA bytes"; break;
    case Role::Used: role = "used bytes"; break;
    }
    std::string text = role;
    if (!aim.classes.empty())
        text = role.empty() ? "only " + names(aim.classes) : role + " of " + names(aim.classes);
    if (!aim.except.empty())
        text = (text.empty() ? std::string("code") : text) + " except " + names(aim.except);
    if (aim.in_busy_functions)
        text = (text.empty() ? std::string("bytes") : text) + " inside busy functions";
    if (aim.low_risk)
        text = (text.empty() ? std::string("bytes") : text) + " where a change is low risk";
    return text;
}

std::string describe_rule(const Rule &rule)
{
    std::string aim = describe_aim(rule.aim);
    if (rule.behaviour)
    {
        std::vector<std::string> kinds;
        for (int i = 0; i < kRamKinds; i++)
            if (rule.behaviour >> i & 1)
                kinds.push_back(ram_kind_name(RamKind(i)));
        for (size_t i = 0; i < kinds.size(); i++)
            aim += (!i ? "only " : i + 1 == kinds.size() ? " or " : ", ") + kinds[i];
        aim += " bytes";
    }
    if (rule.showing)
        aim += rule.behaviour ? " that show" : "only bytes that show";
    return describe_range(rule) + ": " + describe_op(rule) + ", " + describe_trigger(rule.when) +
           (aim.empty() ? "" : ", " + aim) + (rule.avoid_hot ? ", avoiding danger" : "") +
           (!rule.test_first ? "" : *rule.test_first ? ", always tested first" : ", never tested first");
}

Rule default_rule()
{
    Rule r;
    r.name = "new rule";
    r.range = { Target::WRAM, 0x2000, 0x1FFFF };
    r.op = { .type = OpType::Random, .min = 0, .max = 255 };
    r.when = { .type = TriggerType::EveryFrames, .every = 120 };
    r.count = 1;
    return r;
}

SizedMemory::SizedMemory()
{
    for (auto t : kAllTargets)
        sizes[size_t(t)] = nominal_size(t);
}

} // namespace corrupt
