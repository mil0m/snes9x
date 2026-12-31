#include "rule.h"

#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace corrupt
{

namespace
{

// Trigger draws (chance_per_frame) get their own stream so they never shift the op's values.
constexpr uint64_t kTriggerSalt = 0x7472696767657221ULL;
// Thinning draws (intensity below one address) get theirs too.
constexpr uint64_t kThinSalt = 0x7468696e6e696e67ULL;

std::vector<uint32_t> pick_distinct(const AddressRange &range, uint32_t count, Rng &rng)
{
    uint32_t span = range.length();
    std::vector<uint32_t> out;

    if (count >= span)
    {
        for (uint32_t a = range.first; a <= range.last; a++)
            out.push_back(a);
        return out;
    }

    if (count > span / 2)
    {
        // Dense: partial Fisher-Yates over the whole span.
        std::vector<uint32_t> all(span);
        for (uint32_t i = 0; i < span; i++)
            all[i] = range.first + i;
        for (uint32_t i = 0; i < count; i++)
            std::swap(all[i], all[size_t(rng.range(i, span - 1))]);
        all.resize(count);
        return all;
    }

    // Sparse: rejection keeps it cheap for big ranges like all of WRAM.
    std::unordered_set<uint32_t> seen;
    while (out.size() < count)
    {
        auto a = uint32_t(rng.range(range.first, range.last));
        if (seen.insert(a).second)
            out.push_back(a);
    }
    return out;
}

// Scales toward zero but never all the way: a nonzero setting stays at least +-1,
// so a low intensity means "gentle", not "does nothing".
int scale(int value, double intensity)
{
    int scaled = int(std::lround(value * intensity));
    if (scaled == 0 && value != 0)
        return value > 0 ? 1 : -1;
    return scaled;
}

} // namespace

Op scaled_op(const Op &op, double intensity)
{
    if (intensity >= 1.0)
        return op;
    Op out = op;
    if (op.type == OpType::Add || op.type == OpType::ScriptNudge)
    {
        out.min = scale(op.min, intensity);
        out.max = scale(op.max, intensity);
        if (op.type == OpType::ScriptNudge && out.min == 0 && out.max == 0) // a nudge of nothing isn't gentler
            (op.max > 0 ? out.max : out.min) = op.max > 0 ? 1 : -1;
    }
    else if (op.type == OpType::Bitflip && !op.mask)
        out.bits = std::max(1, scale(op.bits, intensity));
    else if (op.type == OpType::Follow) // nearer its first value, or a shorter way
    {
        out.max = op.min + scale(op.max - op.min, intensity);
        out.amount = op.amount * intensity;
    }
    return out;
}

namespace
{
// A place of some bits (#90): whatever is written, only those bits of the byte change. Reads
// show the memory as it is, so no op has to know.
struct BitsMemory : MemoryAccess
{
    MemoryAccess &inner;
    uint8_t bits;
    BitsMemory(MemoryAccess &inner, uint8_t bits) : inner(inner), bits(bits) {}
    uint8_t merged(Target t, uint32_t offset, uint8_t value) const
    {
        return uint8_t((inner.read(t, offset) & ~bits) | (value & bits));
    }
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override { return inner.read(t, offset); }
    void write(Target t, uint32_t offset, uint8_t value) override { inner.write(t, offset, merged(t, offset, value)); }
    void write_at_start(Target t, uint32_t offset, uint8_t value) override
    {
        inner.write_at_start(t, offset, merged(t, offset, value));
    }
    const uint8_t *data(Target t) const override { return inner.data(t); }
};

std::vector<WriteEvent> fire_rule(const Rule &rule, RuleRuntime &rt, MemoryAccess &mem, uint64_t seed, uint32_t rule_index,
                                  uint64_t frame, uint16_t pressed_hotkeys, double scale, const HotMask *hot,
                                  const HotMask *locked, const AimedBytes *aimed);
} // namespace

std::vector<WriteEvent> tick_rule(const Rule &rule, RuleRuntime &rt, MemoryAccess &mem,
                                  uint64_t seed, uint32_t rule_index, uint64_t frame,
                                  uint16_t pressed_hotkeys, double scale, const HotMask *hot,
                                  const HotMask *locked, const AimedBytes *aimed)
{
    if (rule.bits == 0xFF)
        return fire_rule(rule, rt, mem, seed, rule_index, frame, pressed_hotkeys, scale, hot, locked, aimed);
    BitsMemory some_bits(mem, rule.bits);
    auto events = fire_rule(rule, rt, some_bits, seed, rule_index, frame, pressed_hotkeys, scale, hot, locked, aimed);
    // What landed: the op's value in the place's bits, the rest as it was.
    for (auto &e : events)
        e.new_value = uint8_t((e.old_value & ~rule.bits) | (e.new_value & rule.bits));
    std::erase_if(events, [](const WriteEvent &e) { return e.new_value == e.old_value; });
    return events;
}

namespace
{
// Shuffle, Copy and Swap reach on from the bytes they pick, along the range: over the edge of a
// rectangle or a shape. What they write past it doesn't land; what is drawn stays the same.
struct PlaceMemory : MemoryAccess
{
    MemoryAccess &inner;
    const Region &place;
    PlaceMemory(MemoryAccess &inner, const Region &place) : inner(inner), place(place) {}
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override { return inner.read(t, offset); }
    void write(Target t, uint32_t offset, uint8_t value) override
    {
        if (place.contains(offset))
            inner.write(t, offset, value);
    }
    const uint8_t *data(Target t) const override { return inner.data(t); }
};

std::vector<WriteEvent> fire_rule(const Rule &rule, RuleRuntime &rt, MemoryAccess &mem, uint64_t seed, uint32_t rule_index,
                                  uint64_t frame, uint16_t pressed_hotkeys, double scale, const HotMask *hot,
                                  const HotMask *locked, const AimedBytes *aimed)
{
    double intensity = std::clamp(rule.intensity * scale, 0.0, 1.0);
    if (!rule.enabled || intensity <= 0.0)
        return {};

    Rng trigger_rng = Rng::for_firing(seed ^ kTriggerSalt, rule_index, frame);
    if (!should_fire(rule.when, frame, trigger_rng, pressed_hotkeys))
        return {};

    // Below one address, intensity becomes the chance to fire at all, so a gentle
    // setting still means "less" for count-1 rules. Skipped frames aren't firings,
    // which keeps the values of the firings that do happen replayable.
    // More words than the game has are all of them, and half strength is then half of them.
    uint32_t most = is_word_op(rule.op.type) && aimed && aimed->words && !aimed->words->at.empty()
                        ? uint32_t(std::min<size_t>(rule.count, aimed->words->at.size()))
                        : rule.count;
    double expected = most * intensity;
    if (expected < 1.0)
    {
        Rng thin = Rng::for_firing(seed ^ kThinSalt, rule_index, frame);
        if (!thin.chance(expected))
            return {};
    }

    // An aimed rule with nothing to aim at (no code map, or no jump tables yet) fires on nothing.
    bool swapping = is_jump_op(rule.op.type);
    bool killing = is_function_op(rule.op.type);
    bool scripting = is_script_op(rule.op.type);
    bool jumping = is_state_op(rule.op.type);
    bool wording = is_word_op(rule.op.type);
    bool aiming = needs_aim(rule) && !swapping && !killing && !scripting && !jumping && !wording;
    if (aiming && (!aimed || !aimed->bytes || aimed->bytes->empty()))
        return {};
    if (swapping && (!aimed || !aimed->swaps || aimed->swaps->empty()))
        return {};
    if (killing && (!aimed || !aimed->functions || aimed->functions->empty()))
        return {};
    if (scripting && (!aimed || !aimed->script_slots || aimed->script_slots->empty()))
        return {};
    if (jumping && (!aimed || !aimed->states || aimed->states->empty()))
        return {};
    if (wording && (!aimed || !aimed->words || aimed->words->at.empty()))
        return {};

    Rng rng = Rng::for_firing(seed, rule_index, rt.firings++);
    const HotMask *skip = rule.avoid_hot && hot && !hot->empty() ? hot
                          : locked && !locked->empty()              ? locked
                                                                    : nullptr;
    if (rule.op.type == OpType::Echo)
    {
        if (frame <= rule.op.frames_ago)
            return {}; // the run isn't that old yet
        Area area = rule.shape ? rule.shape->bounds(rule.range.target) : area_of(rule.range, rule.rect);
        return apply_echo(rt.echo, frame - rule.op.frames_ago, area, mem, skip, rule.shape ? &*rule.shape : nullptr);
    }
    if (is_area_op(rule.op.type))
        return rule.shape ? apply_area_op(rule.op, rule.shape->bounds(rule.range.target), mem, rng, skip, &*rule.shape)
                          : apply_area_op(rule.op, area_of(rule.range, rule.rect), mem, rng, skip);

    uint32_t count = std::max<uint32_t>(1, uint32_t(std::lround(expected)));
    // A rectangle picks among its cells; a plain range as before, so old recipes replay.
    auto pick = [&](uint32_t n) {
        if (swapping) // slot numbers
            return pick_distinct({ rule.range.target, 0, uint32_t(aimed->swaps->size() - 1) }, n, rng);
        if (killing) // function numbers
            return pick_distinct({ rule.range.target, 0, uint32_t(aimed->functions->size() - 1) }, n, rng);
        if (scripting) // slot numbers
            return pick_distinct({ rule.range.target, 0, uint32_t(aimed->script_slots->size() - 1) }, n, rng);
        if (wording) // word numbers
            return pick_distinct({ rule.range.target, 0, uint32_t(aimed->words->at.size() - 1) }, n, rng);
        if (jumping) // slot numbers, of variables the game is using now
            return pick_states(*aimed->states, n, rng, aimed->state_in_play ? *aimed->state_in_play : nullptr);
        if (aiming)
        {
            auto &bytes = *aimed->bytes;
            auto picks = pick_distinct({ rule.range.target, 0, uint32_t(bytes.size() - 1) }, n, rng);
            for (auto &p : picks)
                p = bytes[p];
            return picks;
        }
        if (rule.shape) // its bytes, as a rectangle's cells
        {
            auto picks = pick_distinct({ rule.range.target, 0, rule.shape->bytes() - 1 }, n, rng);
            for (auto &p : picks)
                p = rule.shape->nth(p);
            return picks;
        }
        if (!rule.rect)
            return pick_distinct(rule.range, n, rng);
        Area area = area_of(rule.range, rule.rect);
        auto cells = pick_distinct({ rule.range.target, 0, area.cells() - 1 }, n, rng);
        for (auto &c : cells)
            c = area.cell(c);
        return cells;
    };

    std::vector<uint32_t> addresses;
    if (rule.pick == Pick::Sticky && killing)
    {
        // Kept as the functions' entries: the list grows and changes while the game is learned (#61).
        auto &functions = *aimed->functions;
        if (rt.sticky.empty())
            for (uint32_t i : pick(rule.count))
                rt.sticky.push_back(functions[i].entry);
        for (size_t k = 0; k < rt.sticky.size() && k < count; k++)
            for (uint32_t i = 0; i < functions.size(); i++)
                if (functions[i].entry == rt.sticky[k])
                    addresses.push_back(i);
    }
    else if (rule.pick == Pick::Sticky)
    {
        if (rt.sticky.empty())
            rt.sticky = pick(rule.count);
        addresses.assign(rt.sticky.begin(), rt.sticky.begin() + std::min<size_t>(count, rt.sticky.size()));
    }
    else
        addresses = pick(count);

    if (is_code_op(rule.op.type))
        return apply_code_op(rule.op, mem, aimed->flags, addresses, rng, skip);
    if (swapping)
        return apply_pointer_swap(*aimed->swaps, addresses, rule.op.mutual, mem, rng, skip);
    if (rule.op.type == OpType::ScriptSwap)
        return apply_script_swap(*aimed->script_slots, addresses, mem, rng, skip);
    if (rule.op.type == OpType::ScriptNudge)
    {
        Op scaled = scaled_op(rule.op, intensity); // gentler at lower strength, like Add
        return apply_script_nudge(*aimed->script_slots, addresses, scaled.min, scaled.max, mem, rng, skip);
    }
    if (wording)
        return apply_word_swap(*aimed->words, addresses, rule.op, mem, rng, skip);
    if (jumping)
        return apply_state_jump(*aimed->states, addresses, mem, rng, skip);
    if (killing)
    {
        std::vector<WriteEvent> events;
        for (uint32_t i : addresses)
        {
            const Function &f = (*aimed->functions)[i];
            uint8_t ret = return_byte(f.type);
            if (!ret || f.entry >= mem.size(Target::ROM) || (skip && skip->is_hot(Target::ROM, f.entry)))
                continue;
            uint8_t old = mem.read(Target::ROM, f.entry);
            if (old == ret)
                continue;
            mem.write(Target::ROM, f.entry, ret);
            events.push_back({ Target::ROM, f.entry, old, ret });
        }
        return events;
    }
    bool reaches = rule.op.type == OpType::Shuffle || rule.op.type == OpType::Copy ||
                   (rule.op.type == OpType::Swap && !rule.op.a);
    if (reaches && (rule.rect || rule.shape))
    {
        Region place = place_of(rule);
        PlaceMemory inside(mem, place);
        auto events = apply_op(scaled_op(rule.op, intensity), rt.op_state, inside, rule.range, addresses, rng, skip);
        std::erase_if(events, [&](const WriteEvent &e) { return !place.contains(e.offset); });
        return events;
    }
    return apply_op(scaled_op(rule.op, intensity), rt.op_state, mem, rule.range, addresses, rng, skip);
}
} // namespace

size_t fit_aimed_ranges(std::vector<Rule> &rules, size_t rom_size)
{
    size_t fitted = 0;
    for (auto &r : rules)
    {
        bool aimed = is_jump_op(r.op.type) || is_function_op(r.op.type) || is_script_op(r.op.type) ||
                     is_word_op(r.op.type);
        if (aimed && r.range.target == Target::ROM && !r.rect && !r.shape && rom_size && r.range.first < rom_size &&
            r.range.last >= rom_size)
        {
            r.range.last = uint32_t(rom_size - 1);
            fitted++;
        }
    }
    return fitted;
}

std::vector<uint32_t> aim_rule(const Rule &rule, std::span<const uint8_t> rom, std::span<const uint8_t> flags,
                               const HotMask *busy, const HotMask *low_risk)
{
    if (rule.range.target != Target::ROM || flags.empty() || is_jump_op(rule.op.type) || is_function_op(rule.op.type) ||
        is_script_op(rule.op.type) || is_state_op(rule.op.type) || is_word_op(rule.op.type))
        return {};
    auto out = is_code_op(rule.op.type) ? code_op_targets(rule.op.type, rom, flags, rule.range.first, rule.range.last, rule.aim)
                                        : aimed_bytes(rom, flags, rule.range.first, rule.range.last, rule.aim);
    if (rule.aim.in_busy_functions)
        std::erase_if(out, [&](uint32_t o) { return !busy || !busy->is_hot(Target::ROM, o); });
    if (rule.aim.low_risk)
        std::erase_if(out, [&](uint32_t o) { return !low_risk || !low_risk->is_hot(Target::ROM, o); });
    keep_inside(rule, out, [](uint32_t o) { return o; });
    return out;
}

std::optional<std::string> validate_rule(const Rule &rule, const MemoryAccess &mem)
{
    if (auto err = validate_range(rule.range, mem))
        return "range: " + *err;
    if (rule.rect && rule.shape)
        return "a rule's place is a rect or a shape, not both";
    if (rule.bits == 0)
        return "only_bits: a place needs at least one bit";
    Area area = rule.shape ? rule.shape->bounds(rule.range.target) : area_of(rule.range, rule.rect);
    if (rule.shape)
    {
        if (auto err = validate_shape(*rule.shape, rule.range))
            return "shape: " + *err;
        if (is_area_op(rule.op.type))
            if (auto err = validate_area(area, mem))
                return "shape: around it, " + *err;
    }
    if (rule.rect)
    {
        if (auto err = validate_area(area, mem))
            return "rect: " + *err;
        if (area.last() != rule.range.last)
            return "rect: its bottom-right byte doesn't match the range";
    }
    if (auto err = validate_op(rule.op, rule.range, mem))
        return std::string("op: ") + *err;
    if (auto err = validate_area_op(rule.op, area, mem))
        return std::string("op: ") + *err;
    if (rule.test_first && !is_code_memory(rule.range.target))
        return "test_first works on the rom target only (nothing else is tested)";
    if (rule.aim.active())
    {
        if (rule.range.target != Target::ROM)
            return "role and classes work on the rom target only";
        if (is_area_op(rule.op.type))
            return "role and classes don't go with area ops";
        if ((rule.aim.role == Role::Data || rule.aim.role == Role::Dma) &&
            (!rule.aim.classes.empty() || !rule.aim.except.empty()))
            return "classes only pick code, not data";
    }
    if (rule.behaviour)
    {
        if (rule.behaviour >> kRamKinds)
            return "behaviour: an unknown kind";
        if (rule.range.target != Target::WRAM)
            return "behaviour works on the wram target only";
        if (is_area_op(rule.op.type) || is_state_op(rule.op.type))
            return std::string("behaviour doesn't go with ") + op_name(rule.op.type);
    }
    if (rule.showing)
    {
        if (rule.range.target != Target::WRAM)
            return "showing works on the wram target only";
        if (is_area_op(rule.op.type) || is_state_op(rule.op.type))
            return std::string("showing doesn't go with ") + op_name(rule.op.type);
    }
    if (auto err = validate_trigger(rule.when))
        return "when: " + *err;
    if (rule.op.type == OpType::Echo && rule.when.type == TriggerType::AtLoad)
        return "when: an echo can't fire as the run starts, there is nothing to go back to yet";
    if (rule.op.type == OpType::Follow && rule.when.type == TriggerType::AtLoad)
        return "when: following a value takes a running game, it can't fire as the run starts";
    if (rule.count < 1)
        return "count must be at least 1";
    if (rule.count > kMaxCount)
        return "count must be at most " + std::to_string(kMaxCount);
    if (rule.op.type == OpType::Copy && uint64_t(rule.count) * rule.op.length > kMaxCopied)
        return "count: that many copies of that length is more than 4 MB at a time, which would stop the game";
    if (rule.intensity < 0.0 || rule.intensity > 1.0)
        return "intensity must be within 0..1";
    if (auto err = validate_strength_map(rule.strength_map))
        return *err;
    if (rule.strength_reset < -1 || rule.strength_reset > 100)
        return "the base strength on reset must be 0 to 100";
    return std::nullopt;
}

void set_shape(Rule &rule, Target target, Shape shape)
{
    rule.range = { target, shape.first(), shape.last() };
    rule.rect.reset();
    rule.shape = std::move(shape);
    rule.bits = 0xFF;
    rule.region.clear();
    rule.area.clear();
}

void set_rect(Rule &rule, Target target, uint32_t start, Rect rect)
{
    rule.shape.reset();
    rule.rect = rect;
    rule.range = { target, start, start };
    rule.range.last = area_of(rule.range, rule.rect).last();
    rule.bits = 0xFF;
    rule.region.clear();
    rule.area.clear();
}

} // namespace corrupt
