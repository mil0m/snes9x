#include "engine.h"
#include "function_change.h"
#include "recipe_areas.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace corrupt
{

namespace
{

// Whether the rule's own record (RuleRuntime::revert) is kept: for its map's Revert (UX-21),
// and for putting it all back at once (UX-33) in the small memories. The ROM has rom_extent.
bool keeps_record(const Rule &rule)
{
    return has_revert(rule.strength_map) || (rule.range.target != Target::ROM && revert_suits(rule.range.target));
}

} // namespace

void Engine::set_recipe(Recipe recipe)
{
    current = std::move(recipe);
    ScriptError ignored; // a recipe file with a mistake in it doesn't load
    script = TriggerScript::parse(current.script, ignored).value_or(TriggerScript{});
    script_edit++;
    detach_stray_rules(current); // a rule is on an area only while it's where the area is
    ids.clear();
    for (size_t i = 0; i < current.rules.size(); i++)
        ids.push_back(next_id++);
    restart();
}

void Engine::replace_rule(size_t index, Rule rule)
{
    if (index >= current.rules.size())
        return;
    forget_held(ids[index]);
    edit_count++;
    current.rules[index] = std::move(rule);
    detach_stray_rules(current); // edited to another place: it keeps the place, not the area
    aimed.erase(ids[index]);
    swaps.erase(ids[index]);
    kills.erase(ids[index]);
    script_aims.erase(ids[index]);
    state_aims.erase(ids[index]);
    ram_aims.erase(ids[index]);
    run_flags = {}; // an edited rule aims with the map as it is now
    auto old_id = ids[index];
    ids[index] = next_id++;
    rom_extent.rename(old_id, ids[index]); // what it changed is still the rule's to put back
    leave_put_backs(runtimes[index]);
    auto changed = std::move(runtimes[index].revert);
    runtimes[index] = RuleRuntime{};
    if (keeps_record(current.rules[index]))
        runtimes[index].revert = std::move(changed);
    mutes[index] = 0;
}

size_t Engine::add_rule(Rule rule)
{
    edit_count++;
    current.rules.push_back(std::move(rule));
    detach_stray_rules(current);
    ids.push_back(next_id++);
    runtimes.emplace_back();
    mutes.push_back(0);
    return current.rules.size() - 1;
}

void Engine::remove_rule(size_t index)
{
    if (index >= current.rules.size())
        return;
    forget_held(ids[index]);
    edit_count++;
    current.rules.erase(current.rules.begin() + std::ptrdiff_t(index));
    aimed.erase(ids[index]);
    swaps.erase(ids[index]);
    kills.erase(ids[index]);
    script_aims.erase(ids[index]);
    state_aims.erase(ids[index]);
    ram_aims.erase(ids[index]);
    ids.erase(ids.begin() + std::ptrdiff_t(index));
    leave_put_backs(runtimes[index]);
    runtimes.erase(runtimes.begin() + std::ptrdiff_t(index));
    mutes.erase(mutes.begin() + std::ptrdiff_t(index));

    std::deque<LoggedEvent> kept;
    for (auto &ev : log)
    {
        if (ev.rule_index == index)
            continue;
        kept.push_back(ev);
        if (ev.rule_index > index)
            kept.back().rule_index--;
    }
    log = std::move(kept);
}

// The rule goes, but what it turned off for a while still comes back on (#61).
void Engine::leave_put_backs(const RuleRuntime &rt)
{
    left_put_backs.insert(left_put_backs.end(), rt.put_backs.begin(), rt.put_backs.end());
}

void Engine::put_back_due(std::vector<RuleRuntime::PutBack> &backs, MemoryAccess &mem)
{
    for (auto &b : backs)
        if (b.frame <= frame && b.write.offset < mem.size(b.write.target) &&
            mem.read(b.write.target, b.write.offset) == b.write.new_value)
            mem.write(b.write.target, b.write.offset, b.write.old_value);
    std::erase_if(backs, [&](const RuleRuntime::PutBack &b) { return b.frame <= frame; });
}

void Engine::forget_put_backs()
{
    left_put_backs.clear();
    for (auto &rt : runtimes)
        rt.put_backs.clear();
}

void Engine::put_back_all(MemoryAccess &mem)
{
    auto all = std::exchange(left_put_backs, {});
    for (auto &rt : runtimes)
    {
        all.insert(all.end(), rt.put_backs.begin(), rt.put_backs.end());
        rt.put_backs.clear();
    }
    for (auto &b : all)
        b.frame = 0;
    put_back_due(all, mem);
}

bool Engine::change_in(const Change &c, const MemoryAccess &mem) const
{
    if (change_on(c, mem))
        return true;
    if (c.value.empty() || c.at + c.value.size() > mem.size(Target::ROM))
        return false;
    std::vector<uint8_t> now;
    for (size_t i = 0; i < c.value.size(); i++)
        now.push_back(mem.read(Target::ROM, uint32_t(c.at + i)));
    auto under = [&](const std::vector<RuleRuntime::PutBack> &backs) {
        for (auto &b : backs)
            if (b.write.target == Target::ROM && b.write.offset >= c.at && b.write.offset - c.at < now.size() &&
                now[b.write.offset - c.at] == b.write.new_value)
                now[b.write.offset - c.at] = b.write.old_value;
    };
    under(left_put_backs);
    for (auto &rt : runtimes)
        under(rt.put_backs);
    return now == c.value;
}

void Engine::undo_put_backs(std::span<uint8_t> rom) const
{
    auto undo = [&](const std::vector<RuleRuntime::PutBack> &backs) {
        for (auto &b : backs)
            if (b.write.target == Target::ROM && b.write.offset < rom.size() && rom[b.write.offset] == b.write.new_value)
                rom[b.write.offset] = b.write.old_value;
    };
    undo(left_put_backs);
    for (auto &rt : runtimes)
        undo(rt.put_backs);
}

std::optional<size_t> Engine::rule_index(uint64_t id) const
{
    auto i = index_of(id);
    return i ? std::optional<size_t>(*i) : std::nullopt;
}

uint64_t Engine::rule_id(size_t index) const
{
    return index < ids.size() ? ids[index] : 0;
}

void Engine::set_active(bool on, std::optional<uint64_t> fresh)
{
    if (on && !is_active)
    {
        if (current.new_seed && fresh)
            current.seed = *fresh;
        reset_strengths();
        restart();
    }
    if (!on)
    {
        held_firings.clear(); // the run is over: what was held never lands
        held_bytes.clear();
        land_through = 0;
    }
    is_active = on;
    pending_hotkeys = 0;
    flips.clear();
}

void Engine::reroll(uint64_t seed)
{
    current.seed = seed;
    reset_strengths();
    restart();
}

void Engine::reset_strengths()
{
    for (auto &rule : current.rules)
        if (rule.strength_reset >= 0 && !rule.strength_map.empty())
            rule.intensity = std::clamp(rule.strength_reset, 0, 100) / 100.0;
}

void Engine::press_hotkey(int n)
{
    if (is_active && n >= 1 && n <= 9)
        pending_hotkeys |= hotkey_bit(n);
}

void Engine::set_rule_enabled(size_t index, bool enabled)
{
    if (index >= current.rules.size())
        return;
    current.rules[index].enabled = enabled;
    if (!enabled)
        forget_held(ids[index]);
}

void Engine::set_info(std::string name, std::string notes)
{
    current.name = std::move(name);
    current.notes = std::move(notes);
}

void Engine::set_intensity(double intensity)
{
    current.intensity = std::clamp(intensity, 0.0, 1.0);
}

void Engine::set_test_first(double seconds)
{
    seconds = std::clamp(seconds, 0.0, 30.0);
    if (seconds == kTestFirstSeconds)
        current.test_first.reset(); // as a recipe that doesn't say
    else
        current.test_first = seconds;
}

void Engine::set_anchor_state(std::string file)
{
    current.anchor_state = std::move(file);
}

void Engine::rename_region(const std::string &from, const std::string &to)
{
    for (auto &rule : current.rules)
        if (rule.region == from)
            rule.region = to;
}

void Engine::rename_trigger(const std::string &from, const std::string &to)
{
    rename_trigger_in(current, from, to);
    ScriptError ignored;
    if (auto same = TriggerScript::parse(current.script, ignored))
        script = std::move(*same); // its variables go on
}

void Engine::move_region(const std::string &name, const Region &where)
{
    for (size_t i = 0; i < current.rules.size(); i++)
    {
        if (name.empty() || current.rules[i].region != name || place_of(current.rules[i]).same_place(where))
            continue;
        Rule moved = current.rules[i];
        set_place(moved, where);
        replace_rule(i, std::move(moved));
    }
}

void Engine::put_area(RecipeArea area)
{
    auto it = std::find_if(current.areas.begin(), current.areas.end(), [&](auto &a) { return a.name == area.name; });
    if (it == current.areas.end())
    {
        current.areas.push_back(std::move(area));
        return;
    }
    bool moved = !it->where.same_place(area.where);
    it->where = area.where;
    if (!moved)
        return;
    // All of them first: replacing one takes every rule off the area that isn't there yet.
    std::vector<size_t> mine;
    for (size_t i = 0; i < current.rules.size(); i++)
        if (current.rules[i].area == area.name)
            mine.push_back(i);
    for (size_t i : mine)
        set_place(current.rules[i], area.where);
    for (size_t i : mine)
        replace_rule(i, Rule(current.rules[i]));
}

void Engine::rename_area(const std::string &from, const std::string &to)
{
    for (auto &a : current.areas)
        if (a.name == from)
            a.name = to;
    for (auto &rule : current.rules)
        if (rule.area == from)
            rule.area = to;
}

void Engine::remove_area(const std::string &name)
{
    std::erase_if(current.areas, [&](auto &a) { return a.name == name; });
    for (auto &rule : current.rules)
        if (rule.area == name)
            rule.area.clear();
}

void Engine::set_rule_area(size_t index, const std::string &area)
{
    if (index >= current.rules.size())
        return;
    auto it = std::find_if(current.areas.begin(), current.areas.end(), [&](auto &a) { return a.name == area; });
    if (it == current.areas.end() || !it->where.same_place(place_of(current.rules[index])))
        return;
    current.rules[index].area = area;
    current.rules[index].region.clear();
}

void Engine::area_to_region(const std::string &name)
{
    std::erase_if(current.areas, [&](auto &a) { return a.name == name; });
    for (auto &rule : current.rules)
        if (rule.area == name)
        {
            rule.area.clear();
            rule.region = name;
        }
}

void Engine::reorder_rules(const std::vector<size_t> &order)
{
    size_t n = current.rules.size();
    if (order.size() != n)
        return;
    edit_count++;
    std::vector<size_t> new_index(n);
    for (size_t k = 0; k < n; k++)
        new_index[order[k]] = k;
    auto permuted = [&](auto &v) {
        auto old = std::move(v);
        v.clear();
        v.reserve(n);
        for (size_t k = 0; k < n; k++)
            v.push_back(std::move(old[order[k]]));
    };
    permuted(current.rules);
    permuted(ids);
    permuted(runtimes);
    permuted(mutes);
    for (auto &ev : log) // aimed bytes, swaps and kills are by rule id: they follow
        if (ev.rule_index < n)
            ev.rule_index = uint32_t(new_index[ev.rule_index]);
}

void Engine::move_rule(size_t from, size_t to)
{
    size_t n = current.rules.size();
    if (from >= n)
        return;
    to = std::min(to, n - 1);
    if (from == to)
        return;
    std::vector<size_t> order;
    for (size_t i = 0; i < n; i++)
        if (i != from)
            order.push_back(i);
    order.insert(order.begin() + std::ptrdiff_t(to), from);
    reorder_rules(order);
}

void Engine::move_area(const std::string &name, size_t to)
{
    auto &areas = current.areas;
    auto it = std::find_if(areas.begin(), areas.end(), [&](auto &a) { return a.name == name; });
    if (it == areas.end())
        return;
    RecipeArea moved = std::move(*it);
    areas.erase(it);
    to = std::min(to, areas.size());
    areas.insert(areas.begin() + std::ptrdiff_t(to), std::move(moved));

    // Its rules, as one block, next to the nearest area's rules below it, else above it.
    std::vector<size_t> mine, rest;
    for (size_t i = 0; i < current.rules.size(); i++)
        (current.rules[i].area == name ? mine : rest).push_back(i);
    if (mine.empty())
        return;
    auto rules_of = [&](const std::string &area) {
        std::vector<size_t> at; // positions in `rest`
        for (size_t k = 0; k < rest.size(); k++)
            if (current.rules[rest[k]].area == area)
                at.push_back(k);
        return at;
    };
    std::optional<size_t> pos;
    for (size_t a = to + 1; a < areas.size() && !pos; a++)
        if (auto at = rules_of(areas[a].name); !at.empty())
            pos = at.front();
    for (size_t a = to; a-- > 0 && !pos;)
        if (auto at = rules_of(areas[a].name); !at.empty())
            pos = at.back() + 1;
    if (!pos)
        return; // no other area has rules: they stay where they are
    std::vector<size_t> order(rest.begin(), rest.end());
    order.insert(order.begin() + std::ptrdiff_t(*pos), mine.begin(), mine.end());
    reorder_rules(order);
}

void Engine::restart()
{
    runtimes.assign(current.rules.size(), RuleRuntime{});
    mutes.assign(current.rules.size(), 0); // they refer to frames of the previous run
    log.clear();
    aimed.clear(); // the next run aims at the map as it is then
    run_flags = {};
    swaps.clear();
    run_jumps.clear();
    script_aims.clear();
    run_scripts.clear();
    word_aims.clear();
    run_words.reset();
    state_aims.clear();
    ram_aims.clear();
    run_kinds.clear();
    run_showing.clear();
    run_states.clear();
    kills.clear();
    run_functions.clear();
    run_busy = {};
    run_busy_taken = false;
    run_low_risk = {};
    run_low_risk_taken = false;
    flips.clear();
    frame = 0;
    undone.clear();
    pending_hotkeys = 0;
    vetoed.clear(); // frames of the previous run
    held_firings.clear();
    held_bytes.clear();
    left_put_backs.clear();
    before = {};
    rom_extent.clear();
    land_through = 0;
    code_writes = CodeWrites::Land; // whoever holds them says so before the run's first frame
    edit_count++;
    released = false;
}

void Engine::landed(uint32_t i, const std::vector<WriteEvent> &events)
{
    auto &rule = current.rules[i];
    for (auto &e : events)
    {
        log.push_back({ frame, i, e });
        if (is_function_op(rule.op.type) && rule.op.put_back)
            runtimes[i].put_backs.push_back({ frame + rule.op.put_back, e });
    }
    if (keeps_record(rule))
        runtimes[i].revert.record(events);
    if (rule.range.target == Target::ROM)
        rom_extent.record(ids[i], events);
}

size_t Engine::reset_rule(size_t index, MemoryAccess &mem)
{
    if (index >= current.rules.size() || !revert_suits(current.rules[index].range.target))
        return 0;
    forget_held(ids[index]);
    edit_count++; // a test ahead has the changes still in
    auto &rt = runtimes[index];
    size_t back = rt.revert.revert_all(mem) + rom_extent.put_back(ids[index], mem);
    rt.op_state = {}; // a Freeze holds what is there now, not what it held
    rt.put_backs.clear();
    rt.echo = {};
    return back;
}

size_t Engine::fire_at_load(MemoryAccess &mem, const std::function<bool(Target)> &which)
{
    if (!is_active)
        return 0;
    size_t written = 0;
    for (uint32_t i = 0; i < current.rules.size(); i++)
    {
        auto &rule = current.rules[i];
        if (rule.when.type != TriggerType::AtLoad || runtimes[i].firings > 0)
            continue;
        if (which && !which(rule.range.target))
            continue;
        auto events = tick_rule(rule, runtimes[i], mem, Rng::rule_seed(current.seed, rule.salt), i, 0, 0,
                                current.intensity, &hot_and_locked, &rules_locked, aim_for(i, mem));
        landed(i, events);
        written += events.size();
    }
    return written;
}

void Engine::merge_masks()
{
    rules_locked = locked;
    rules_locked.merge(guarded);
    hot_and_locked = hot;
    hot_and_locked.merge(rules_locked);
}

void Engine::set_hot_mask(HotMask mask)
{
    hot = std::move(mask);
    merge_masks();
}

void Engine::set_locked(HotMask mask)
{
    locked = std::move(mask);
    merge_masks();
}

void Engine::set_guarded(HotMask mask)
{
    guarded = std::move(mask);
    merge_masks();
}

size_t Engine::apply_patches(MemoryAccess &mem, const std::function<bool(Target)> &which)
{
    size_t written = 0;
    for (auto &p : current.patches)
    {
        if (which && !which(p.target))
            continue;
        for (uint32_t i = 0; i < p.bytes.size(); i++)
        {
            uint32_t at = p.at + i;
            if (at >= mem.size(p.target) || rules_locked.is_hot(p.target, at) || mem.read(p.target, at) == p.bytes[i])
                continue;
            mem.write_at_start(p.target, at, p.bytes[i]);
            written++;
        }
    }
    return written;
}

Engine::PinsApplied Engine::apply_pins(MemoryAccess &mem)
{
    PinsApplied out;
    size_t size = mem.size(Target::ROM);
    for (auto &pin : current.pins)
    {
        if (pin.offset >= size || locked.is_hot(Target::ROM, pin.offset))
            continue;
        uint8_t now = mem.read(Target::ROM, pin.offset);
        if (now != pin.was)
        {
            out.mismatched++;
            continue;
        }
        if (now == pin.value)
            continue;
        mem.write_at_start(Target::ROM, pin.offset, pin.value);
        out.written++;
    }
    return out;
}

void Engine::add_pins(const std::vector<Pin> &pins)
{
    for (auto &pin : pins)
    {
        rom_extent.forget(pin.offset); // kept: no longer the rule's to put back
        auto it = std::find_if(current.pins.begin(), current.pins.end(),
                               [&](const Pin &p) { return p.offset == pin.offset; });
        if (it != current.pins.end())
            *it = pin;
        else
            current.pins.push_back(pin);
    }
    std::sort(current.pins.begin(), current.pins.end(), [](const Pin &a, const Pin &b) { return a.offset < b.offset; });
}

void Engine::flip_function(uint32_t entry, uint8_t ret, uint8_t clean)
{
    flip_bytes({ entry, { ret }, { clean } });
}

std::optional<bool> Engine::queued_state(uint32_t at, bool on_now, size_t bytes) const
{
    std::optional<bool> state;
    for (auto &f : flips)
        if (f.at == at && f.on.size() == bytes)
            state = f.how == Flip::How::Toggle ? !state.value_or(on_now) : f.how == Flip::How::On;
    return state;
}

Engine::Flip Engine::flip_of(const Change &c, Flip::How how, bool ours_only)
{
    return { c.at, c.value, c.was, how, ours_only, c.stub_at, c.stub };
}

// Whether a stub can go there: the bytes are the stub's already, or filler, and none is locked.
static bool stub_fits(const MemoryAccess &mem, const HotMask &locked, uint32_t at, const std::vector<uint8_t> &stub)
{
    if (stub.empty())
        return true;
    if (at + stub.size() > mem.size(Target::ROM))
        return false;
    uint8_t fill = mem.read(Target::ROM, at);
    bool ours = true, free = fill == 0x00 || fill == 0xFF;
    for (size_t i = 0; i < stub.size(); i++)
    {
        uint8_t now = mem.read(Target::ROM, uint32_t(at + i));
        ours &= now == stub[i];
        free &= now == fill;
        if (locked.is_hot(Target::ROM, uint32_t(at + i)))
            return false;
    }
    return ours || free;
}

void Engine::flip_bytes(Flip f)
{
    if (is_active && !f.on.empty() && f.on.size() == f.off.size())
        flips.push_back(std::move(f));
}

void Engine::went_back(uint64_t reached)
{
    for (auto &c : current.changes)
        if (c.after && c.after >= frame && c.after < reached)
            undone[c.at]++;
}

void Engine::took_out(const std::vector<uint32_t> &rom_bytes)
{
    for (auto &c : current.changes)
        if (c.after && std::any_of(rom_bytes.begin(), rom_bytes.end(), [&](uint32_t at) { return at >= c.at && at < c.at + c.value.size(); }))
            undone[c.at] = kTimesDue;
}

void Engine::add_change(const Change &c)
{
    auto it = std::find_if(current.changes.begin(), current.changes.end(), [&](const Change &o) { return o.at == c.at; });
    if (it != current.changes.end())
    {
        // Another value for one that follows a trigger or a timer: the old bytes go out if they're in, or
        // neither would ever find its own there again. The trigger then sends the new one.
        if (it->value != c.value && (!it->gate.empty() || it->every))
            flips.push_back(flip_of(*it, Flip::How::Off, true));
        before.gated.erase({ c.at, true });
        *it = c;
    }
    else
        current.changes.push_back(c);
    std::sort(current.changes.begin(), current.changes.end(), [](const Change &a, const Change &b) { return a.at < b.at; });
}

void Engine::remove_change(uint32_t at)
{
    std::erase_if(current.changes, [&](const Change &c) { return c.at == at; });
}

Engine::PinsApplied Engine::apply_changes(MemoryAccess &mem)
{
    PinsApplied out;
    size_t size = mem.size(Target::ROM);
    for (auto &c : current.changes)
    {
        if (!c.start_on || c.after || !c.gate.empty() || c.value.empty() || c.value.size() != c.was.size() || c.at + c.value.size() > size)
            continue;
        bool locked_byte = false, is_value = true, is_was = true;
        for (size_t i = 0; i < c.value.size(); i++)
        {
            uint32_t o = uint32_t(c.at + i);
            locked_byte |= locked.is_hot(Target::ROM, o);
            uint8_t now = mem.read(Target::ROM, o);
            is_value &= now == c.value[i];
            is_was &= now == c.was[i];
        }
        if (locked_byte || is_value)
            continue;
        if (!is_was || !stub_fits(mem, locked, c.stub_at, c.stub))
        {
            out.mismatched++;
            continue;
        }
        for (size_t i = 0; i < c.stub.size(); i++)
            mem.write_at_start(Target::ROM, uint32_t(c.stub_at + i), c.stub[i]);
        for (size_t i = 0; i < c.value.size(); i++)
            mem.write_at_start(Target::ROM, uint32_t(c.at + i), c.value[i]);
        out.written++;
    }
    return out;
}

void Engine::add_switch(const Switch &s)
{
    auto it = std::find_if(current.switches.begin(), current.switches.end(),
                           [&](const Switch &o) { return o.entry == s.entry; });
    if (it != current.switches.end())
        *it = s;
    else
        current.switches.push_back(s);
    std::sort(current.switches.begin(), current.switches.end(),
              [](const Switch &a, const Switch &b) { return a.entry < b.entry; });
}

void Engine::remove_switch(uint32_t entry)
{
    std::erase_if(current.switches, [&](const Switch &s) { return s.entry == entry; });
}

void Engine::add_protect(const Protect &p)
{
    auto it = std::find_if(current.protects.begin(), current.protects.end(),
                           [&](const Protect &o) { return o.entry == p.entry; });
    if (it != current.protects.end())
        *it = p;
    else
        current.protects.push_back(p);
    std::sort(current.protects.begin(), current.protects.end(),
              [](const Protect &a, const Protect &b) { return a.entry < b.entry; });
}

void Engine::remove_protect(uint32_t entry)
{
    std::erase_if(current.protects, [&](const Protect &p) { return p.entry == entry; });
}

Engine::PinsApplied Engine::apply_switches(MemoryAccess &mem)
{
    PinsApplied out;
    size_t size = mem.size(Target::ROM);
    for (auto &s : current.switches)
    {
        if (!s.start_off || !s.gate.empty() || s.entry >= size || locked.is_hot(Target::ROM, s.entry))
            continue;
        uint8_t now = mem.read(Target::ROM, s.entry);
        if (now == s.ret)
            continue;
        if (now != s.was)
        {
            out.mismatched++;
            continue;
        }
        mem.write_at_start(Target::ROM, s.entry, s.ret);
        out.written++;
    }
    return out;
}

void Engine::remove_pins(const std::vector<uint32_t> &offsets)
{
    std::erase_if(current.pins, [&](const Pin &p) {
        return std::find(offsets.begin(), offsets.end(), p.offset) != offsets.end();
    });
}

bool Engine::has_patches(Target t) const
{
    for (auto &p : current.patches)
        if (p.target == t)
            return true;
    return false;
}

void Engine::add_patches(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes)
{
    if (t == Target::ROM)
        for (auto &b : bytes)
            rom_extent.forget(b.first);
    add_patch_bytes(current.patches, t, bytes);
}

void Engine::remove_patches(Target t, const std::vector<uint32_t> &offsets)
{
    remove_patch_bytes(current.patches, t, offsets);
}

void Engine::clear_patches(Target t)
{
    std::erase_if(current.patches, [t](const Patch &p) { return p.target == t; });
}

bool Engine::has_at_load(Target t) const
{
    for (auto &rule : current.rules)
        if (rule.enabled && rule.when.type == TriggerType::AtLoad && rule.range.target == t)
            return true;
    return false;
}

namespace
{

// Passes everything through but the writes in `skip` (a frame's vetoes, or all of them for a
// preview), which never land.
struct FilteredMemory : MemoryAccess
{
    MemoryAccess &inner;
    std::function<bool(Target, uint32_t)> skip;
    FilteredMemory(MemoryAccess &inner, std::function<bool(Target, uint32_t)> skip) : inner(inner), skip(std::move(skip)) {}
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override { return inner.read(t, offset); }
    void write(Target t, uint32_t offset, uint8_t value) override
    {
        if (!skip(t, offset))
            inner.write(t, offset, value);
    }
    void write_at_start(Target t, uint32_t offset, uint8_t value) override
    {
        if (!skip(t, offset))
            inner.write_at_start(t, offset, value);
    }
    const uint8_t *data(Target t) const override { return inner.data(t); }
};

// Keeps every write to itself, on top of the memory underneath, which never changes: what a
// preview writes reads back (the ops log what memory holds after a write) and lands nowhere.
struct OverlayMemory : MemoryAccess
{
    MemoryAccess &inner;
    std::unordered_map<uint64_t, uint8_t> written;
    explicit OverlayMemory(MemoryAccess &inner) : inner(inner) {}
    static uint64_t key(Target t, uint32_t offset) { return (uint64_t(t) << 32) | offset; }
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override
    {
        auto it = written.find(key(t, offset));
        return it == written.end() ? inner.read(t, offset) : it->second;
    }
    void write(Target t, uint32_t offset, uint8_t value) override { written[key(t, offset)] = value; }
    // The whole block can't show the overlay; ops that need it read byte by byte.
    const uint8_t *data(Target t) const override { return written.empty() ? inner.data(t) : nullptr; }
};

// What a rule sees while its changes are held back: memory with everything held already in it.
// Its own writes to code memory go there too, and nowhere else.
struct HeldMemory : MemoryAccess
{
    MemoryAccess &inner;
    std::unordered_map<uint64_t, uint8_t> &held;
    HeldMemory(MemoryAccess &inner, std::unordered_map<uint64_t, uint8_t> &held) : inner(inner), held(held) {}
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t offset) const override
    {
        if (is_code_memory(t) && !held.empty())
            if (auto it = held.find(OverlayMemory::key(t, offset)); it != held.end())
                return it->second;
        return inner.read(t, offset);
    }
    void write(Target t, uint32_t offset, uint8_t value) override
    {
        if (is_code_memory(t))
            held[OverlayMemory::key(t, offset)] = value;
        else
            inner.write(t, offset, value);
    }
    const uint8_t *data(Target t) const override
    {
        return is_code_memory(t) && !held.empty() ? nullptr : inner.data(t);
    }
};

} // namespace

std::optional<uint32_t> Engine::index_of(uint64_t id) const
{
    auto it = std::find(ids.begin(), ids.end(), id);
    return it == ids.end() ? std::nullopt : std::optional<uint32_t>(uint32_t(it - ids.begin()));
}

void Engine::rebuild_held_bytes()
{
    held_bytes.clear();
    for (auto &f : held_firings)
        for (auto &w : f.writes)
            held_bytes[OverlayMemory::key(w.target, w.offset)] = w.new_value;
}

void Engine::forget_held(uint64_t rule_id)
{
    if (std::erase_if(held_firings, [&](const HeldFiring &f) { return f.rule_id == rule_id; }))
        rebuild_held_bytes();
}

std::vector<LoggedEvent> Engine::held_events(uint64_t through) const
{
    std::vector<LoggedEvent> out;
    for (auto &f : held_firings)
        if (f.serial <= through)
            if (auto i = index_of(f.rule_id))
                for (auto &w : f.writes)
                    out.push_back({ f.frame, *i, w });
    return out;
}

void Engine::repick_held(uint64_t through, const std::set<uint32_t> &rules, MemoryAccess &mem)
{
    roll_held(mem, [&](const HeldFiring &f, uint32_t rule) { return f.serial <= through && rules.count(rule); });
}

void Engine::repick_stale(MemoryAccess &mem)
{
    auto stale = [&](const HeldFiring &f, uint32_t rule) { return f.stale || f.salt != current.rules[rule].salt; };
    if (std::none_of(held_firings.begin(), held_firings.end(), [&](const HeldFiring &f) {
            auto i = index_of(f.rule_id);
            return i && stale(f, *i);
        }))
        return;
    roll_held(mem, stale);
    std::erase_if(held_firings, [](const HeldFiring &f) { return f.writes.empty(); }); // too weak to change anything
}

void Engine::roll_held_again(size_t index)
{
    if (index >= ids.size())
        return;
    for (auto &f : held_firings)
        if (f.rule_id == ids[index])
        {
            f.stale = true;
            f.intensity = current.rules[index].intensity;
        }
}

void Engine::roll_held(MemoryAccess &mem, const std::function<bool(const HeldFiring &, uint32_t)> &which)
{
    // In order, over the ones before it: an Add goes on from what is held.
    held_bytes.clear();
    HeldMemory over(mem, held_bytes);
    for (auto &f : held_firings)
    {
        auto i = index_of(f.rule_id);
        if (i && which(f, *i))
        {
            Rule rule = current.rules[*i];
            rule.intensity = f.intensity;
            RuleRuntime rt;
            rt.firings = f.firings;
            if (!f.first_sticky)
                rt.sticky = runtimes[*i].sticky;
            f.writes = tick_rule(rule, rt, over, Rng::rule_seed(current.seed, rule.salt), *i, f.frame, f.hotkeys, f.scale,
                                 &hot_and_locked, &rules_locked, aim_for(*i, mem));
            f.salt = rule.salt;
            f.stale = false;
            if (f.first_sticky)
                runtimes[*i].sticky = rt.sticky; // later firings keep to the new places
        }
        for (auto &w : f.writes)
            held_bytes[OverlayMemory::key(w.target, w.offset)] = w.new_value;
    }
}

void Engine::drop_held(uint64_t through, const std::set<uint32_t> &rules)
{
    std::erase_if(held_firings, [&](const HeldFiring &f) {
        auto i = index_of(f.rule_id);
        return f.serial <= through && i && rules.count(*i);
    });
    rebuild_held_bytes();
}

EngineTimeline Engine::fork() const
{
    EngineTimeline t;
    t.frame = frame;
    t.runtimes = runtimes;
    for (auto &rule : current.rules)
        t.intensities.push_back(rule.intensity);
    t.hotkeys = pending_hotkeys;
    t.flips = flips;
    t.held_inputs = held_inputs;
    t.last_inputs = last_inputs;
    t.quiet_from = quiet_from;
    t.quiet_target = quiet_target;
    t.code_writes = code_writes;
    t.held = held_firings;
    t.held_bytes = held_bytes;
    t.land_through = land_through;
    t.left_put_backs = left_put_backs;
    t.before = before;
    return t;
}

void Engine::swap_timeline(EngineTimeline &t)
{
    std::swap(frame, t.frame);
    std::swap(runtimes, t.runtimes);
    for (size_t i = 0; i < current.rules.size() && i < t.intensities.size(); i++)
        std::swap(current.rules[i].intensity, t.intensities[i]);
    std::swap(log, t.log);
    std::swap(pending_hotkeys, t.hotkeys);
    std::swap(flips, t.flips);
    std::swap(held_inputs, t.held_inputs);
    std::swap(last_inputs, t.last_inputs);
    std::swap(quiet_from, t.quiet_from);
    std::swap(quiet_target, t.quiet_target);
    std::swap(code_writes, t.code_writes);
    std::swap(held_firings, t.held);
    std::swap(held_bytes, t.held_bytes);
    std::swap(land_through, t.land_through);
    std::swap(left_put_backs, t.left_put_backs);
    std::swap(before, t.before);
    std::swap(rom_extent, t.rom_extent);
}

void Engine::on_frame(MemoryAccess &real)
{
    if (!is_active)
        put_back_all(real); // turned off for a moment, not for good (#105)
    if (!is_active || waiting())
        return;

    frame++;
    // Echoes (#94) remember the frame as it starts, also while they're switched off or muted.
    for (size_t i = 0; i < current.rules.size(); i++)
        if (auto &rule = current.rules[i]; rule.op.type == OpType::Echo)
            runtimes[i].echo.observe(real, rule.range, frame, rule.op.frames_ago);
    // The triggers the rules are gated on (#90) and the maps' trigger inputs (#91), as the
    // frame before left the memory: read once, so every rule and map sees the same answer
    // whatever an earlier rule writes this frame.
    std::map<std::string, bool> triggers_now;
    auto read_triggers = [&](const std::vector<std::string> &names) {
        for (auto &name : names)
            if (auto it = memory_triggers.find(name); it != memory_triggers.end())
                triggers_now[name] = trigger_true(it->second, real);
    };
    read_triggers(named_triggers());
    read_triggers(script.game_triggers());
    // The script (UX-41) next: what it makes of them counts this very frame.
    if (before.script_edit != script_edit)
    {
        before.script = script.start();
        before.script_edit = script_edit;
    }
    script.step(before.script, triggers_now, frame);
    for (size_t i = 0; i < script.own_triggers().size(); i++)
        triggers_now[script.own_triggers()[i]] = before.script.on[i]; // over one of the game's of that name
    auto triggers_were = std::exchange(before.triggers, triggers_now);
    step_strength_maps(triggers_now);
    watch_reset_inputs(triggers_were);
    const uint16_t pressed = pending_hotkeys;
    pending_hotkeys = 0;
    // The notes that started since the last frame (#99), counted also while a rule can't fire, so
    // every fourth note stays every fourth.
    std::vector<uint8_t> note_due(current.rules.size(), 0);
    for (size_t i = 0; i < current.rules.size() && !held_inputs.notes.empty(); i++)
        if (auto &when = current.rules[i].when; when.type == TriggerType::Note)
        {
            uint64_t before = runtimes[i].notes, every = std::max<uint32_t>(1, when.every_notes);
            for (auto &n : held_inputs.notes)
                runtimes[i].notes += when.note.matches(n);
            note_due[i] = runtimes[i].notes / every != before / every;
        }
    held_inputs.notes.clear();
    std::vector<Flip> flipping;
    flipping.swap(flips);
    for (auto &s : current.switches)
        if (s.hotkey >= 1 && s.hotkey <= 9 && (pressed & hotkey_bit(s.hotkey)))
            flipping.push_back({ s.entry, { s.ret }, { s.was } });
    for (auto &c : current.changes)
        if (c.hotkey >= 1 && c.hotkey <= 9 && (pressed & hotkey_bit(c.hotkey)))
            flipping.push_back(flip_of(c));
    // Timers (#61), from the run's start: at the start of each cycle, then after `for_frames`.
    auto timed = [&](Flip f, uint32_t every, uint32_t for_frames) {
        if (!every || !for_frames || for_frames >= every)
            return;
        uint64_t phase = (frame - 1) % every;
        if (phase != 0 && phase != for_frames)
            return;
        f.how = phase == 0 ? Flip::How::On : Flip::How::Off;
        f.ours_only = true;
        flipping.push_back(std::move(f));
    };
    for (auto &s : current.switches)
        timed({ s.entry, { s.ret }, { s.was } }, s.every, s.for_frames);
    for (auto &c : current.changes)
        timed(flip_of(c), c.every, c.for_frames);
    for (auto &c : current.changes)
        if (c.after && c.start_on && c.gate.empty() && !c.every && frame - 1 == c.after && (!undone.count(c.at) || undone.at(c.at) < kTimesDue))
            flipping.push_back(flip_of(c, Flip::How::On, true));
    // Those that follow a trigger (#110): sent as it turns, and once as it's first seen. In between they
    // stay as they are, so what the crash guard put back stays out until the trigger turns again.
    std::map<std::pair<uint32_t, bool>, bool> gated;
    auto follow = [&](Flip f, const Gate &gate, bool change) {
        if (gate.empty())
            return;
        auto it = triggers_now.find(gate.trigger);
        bool in = it != triggers_now.end() && it->second != gate.opposite; // one the game doesn't have: never
        auto sent = before.gated.find({ f.at, change });
        gated[{ f.at, change }] = in;
        if (sent != before.gated.end() && sent->second == in)
            return;
        f.how = in ? Flip::How::On : Flip::How::Off;
        f.ours_only = true;
        flipping.push_back(std::move(f));
    };
    for (auto &s : current.switches)
        follow({ s.entry, { s.ret }, { s.was } }, s.gate, false);
    for (auto &c : current.changes)
        follow(flip_of(c), c.gate, true);
    before.gated = std::move(gated);

    bool quiet = quiet_from && frame > *quiet_from;
    bool vetoes_now = quiet || std::any_of(vetoed.begin(), vetoed.end(), [&](const Veto &v) { return v.frame == frame; });
    auto is_vetoed = [&](Target t, uint32_t offset) {
        return (quiet && t == quiet_target) ||
               std::any_of(vetoed.begin(), vetoed.end(),
                           [&](const Veto &v) { return v.frame == frame && v.target == t && v.offset == offset; });
    };
    FilteredMemory filtered(real, is_vetoed);
    MemoryAccess &mem = vetoes_now ? static_cast<MemoryAccess &>(filtered) : real;

    // What rules turned off for a while comes back on first (#61, not a rule's write): a flip below
    // would find neither the change nor the game's own bytes under a skipped function (#105).
    // Past the vetoes too: a test that filters every write later would leave the function off for good.
    put_back_due(left_put_backs, real); // of rules edited or removed since
    for (auto &rt : runtimes)
        put_back_due(rt.put_backs, real);

    // Kill switches and changes first: the frame runs with them as asked.
    for (auto &f : flipping)
    {
        size_t n = f.on.size();
        if (!n || n != f.off.size() || f.on == f.off || f.at + n > mem.size(Target::ROM))
            continue;
        bool locked_byte = false, is_on = true, is_off = true;
        for (size_t i = 0; i < n; i++)
        {
            locked_byte |= locked.is_hot(Target::ROM, uint32_t(f.at + i));
            uint8_t now = mem.read(Target::ROM, uint32_t(f.at + i));
            is_on &= now == f.on[i];
            is_off &= now == f.off[i];
        }
        if (locked_byte || (f.ours_only && !is_on && !is_off))
            continue;
        const std::vector<uint8_t> *to = nullptr;
        switch (f.how)
        {
        case Flip::How::Toggle: to = is_on ? &f.off : is_off ? &f.on : nullptr; break;
        case Flip::How::On: to = &f.on; break;
        case Flip::How::Off: to = &f.off; break;
        }
        if (!to || (to == &f.on && !stub_fits(mem, locked, f.stub_at, f.stub)))
            continue;
        if (to == &f.on)
            for (size_t i = 0; i < f.stub.size(); i++)
                mem.write(Target::ROM, uint32_t(f.stub_at + i), f.stub[i]);
        for (size_t i = 0; i < n; i++)
            mem.write(Target::ROM, uint32_t(f.at + i), (*to)[i]);
        // The bytes are the flip's now: a rule that had turned the function off for a while
        // doesn't turn it on again when its time is up.
        auto taken = [&](const RuleRuntime::PutBack &b) {
            return b.write.target == Target::ROM && b.write.offset >= f.at && b.write.offset - f.at < n;
        };
        std::erase_if(left_put_backs, taken);
        for (auto &rt : runtimes)
            std::erase_if(rt.put_backs, taken);
    }

    // Held changes whose test is over land as tested, whatever their rule does this frame.
    if (land_through)
    {
        for (auto &f : held_firings)
        {
            auto i = f.serial <= land_through ? index_of(f.rule_id) : std::nullopt;
            if (!i)
                continue;
            std::vector<WriteEvent> wrote;
            for (auto w : f.writes)
            {
                if (w.offset >= mem.size(w.target) || rules_locked.is_hot(w.target, w.offset) ||
                    (vetoes_now && is_vetoed(w.target, w.offset)))
                    continue;
                w.old_value = mem.read(w.target, w.offset);
                if (w.old_value == w.new_value)
                    continue;
                mem.write(w.target, w.offset, w.new_value);
                wrote.push_back(w);
            }
            landed(*i, wrote);
        }
        std::erase_if(held_firings, [&](const HeldFiring &f) { return f.serial <= land_through; });
        land_through = 0;
        rebuild_held_bytes();
    }

    for (uint32_t i = 0; i < current.rules.size(); i++)
    {
        auto &rule = current.rules[i];
        // Revert (UX-21): the rule's changes put back, newest first, and no firing this frame.
        auto &map_state = runtimes[i].map;
        auto &record = runtimes[i].revert;
        if (map_state.revert_firings >= 1 || map_state.revert_bytes >= 1)
        {
            auto firings = size_t(map_state.revert_firings), bytes = size_t(map_state.revert_bytes);
            map_state.revert_firings -= double(firings);
            map_state.revert_bytes -= double(bytes);
            // What is still held back is newest: it never lands.
            bool dropped = false;
            for (size_t k = held_firings.size(); k-- > 0 && (firings || bytes);)
            {
                auto &f = held_firings[k];
                if (f.rule_id != ids[i])
                    continue;
                size_t taken = firings ? f.writes.size() : std::min(bytes, f.writes.size());
                firings ? firings-- : bytes -= taken;
                f.writes.resize(f.writes.size() - taken);
                if (f.writes.empty())
                    held_firings.erase(held_firings.begin() + std::ptrdiff_t(k));
                dropped = true;
            }
            if (dropped)
                rebuild_held_bytes();
            record.revert_firings(firings, mem);
            record.revert_bytes(bytes, mem);
        }
        if (record.empty() &&
            std::none_of(held_firings.begin(), held_firings.end(), [&](const HeldFiring &f) { return f.rule_id == ids[i]; }))
            map_state.revert_firings = map_state.revert_bytes = 0; // nothing to owe
        if (map_state.reverting)
            continue;
        if (frame <= mutes[i])
            continue;
        if (!gate_open(rule.when, triggers_now, triggers_were))
            continue;
        bool code = is_code_memory(rule.range.target);
        if (code && code_writes == CodeWrites::Drop)
            continue;
        auto seed = Rng::rule_seed(current.seed, rule.salt);
        const uint16_t hotkeys = pressed | (note_due[i] ? kNoteBit : 0);
        if (code && code_writes == CodeWrites::Hold && rule.test_first.value_or(hold_by_default))
        {
            HeldFiring f{ 0, ids[i], frame, runtimes[i].firings, hotkeys, rule.intensity, current.intensity,
                          runtimes[i].sticky.empty(), rule.salt, false, {} };
            HeldMemory over(mem, held_bytes);
            f.writes = tick_rule(rule, runtimes[i], over, seed, i, frame, hotkeys, current.intensity, &hot_and_locked,
                                 &rules_locked, aim_for(i, mem));
            if (!f.writes.empty())
            {
                f.serial = next_serial++;
                held_firings.push_back(std::move(f));
            }
            continue;
        }
        auto events = tick_rule(rule, runtimes[i], mem, seed, i, frame, hotkeys, current.intensity, &hot_and_locked,
                                &rules_locked, aim_for(i, mem));
        if (vetoes_now)
            std::erase_if(events, [&](const WriteEvent &e) { return is_vetoed(e.target, e.offset); });
        landed(i, events);
    }

    while (log.size() > kEventLogLimit)
        log.pop_front();
}

void Engine::keep_showing(std::vector<Function> &functions) const
{
    auto entries = showing_functions ? showing_functions() : std::vector<uint32_t>{};
    std::sort(entries.begin(), entries.end());
    std::erase_if(functions, [&](const Function &f) { return !std::binary_search(entries.begin(), entries.end(), f.entry); });
}

const AimedBytes *Engine::aim_for(uint32_t index, MemoryAccess &mem)
{
    const Rule &rule = current.rules[index];
    if (!needs_aim(rule))
        return nullptr;
    if (is_function_op(rule.op.type))
    {
        auto found = kills.find(ids[index]);
        if (found == kills.end())
        {
            if (run_functions.empty() && learned_functions)
                run_functions = learned_functions();
            if (run_functions.empty())
            {
                aimed_now = {}; // nothing learned yet: try again next time
                return &aimed_now;
            }
            std::vector<Function> in_range;
            for (auto &f : run_functions)
                if (f.entry >= rule.range.first && f.entry <= rule.range.last)
                    in_range.push_back(f);
            keep_inside(rule, in_range, [](const Function &f) { return f.entry; });
            if (rule.op.showing)
            {
                keep_showing(in_range);
                if (in_range.empty())
                {
                    if (frame % 300 == 0)
                        run_functions.clear(); // the ones learned since may be among them
                    aimed_now = {}; // not found out yet
                    return &aimed_now;
                }
            }
            found = kills.emplace(ids[index], busiest(std::move(in_range), rule.op.any ? 0 : kBusiestFunctions)).first;
        }
        else if (!rule.op.any && found->second.size() < kBusiestFunctions && learned_functions && frame % 300 == 0)
        {
            // Still learning (a game's first play): take the list again every 5 s until it's full (#61).
            run_functions = learned_functions();
            std::vector<Function> in_range;
            for (auto &f : run_functions)
                if (f.entry >= rule.range.first && f.entry <= rule.range.last)
                    in_range.push_back(f);
            keep_inside(rule, in_range, [](const Function &f) { return f.entry; });
            if (rule.op.showing)
                keep_showing(in_range);
            found->second = busiest(std::move(in_range), kBusiestFunctions);
        }
        aimed_now = { nullptr, {}, nullptr, &found->second };
        return &aimed_now;
    }
    if (is_script_op(rule.op.type))
    {
        auto found = script_aims.find(ids[index]);
        if (found == script_aims.end())
        {
            if (run_scripts.empty() && script_engines)
                run_scripts = script_engines();
            if (run_scripts.empty())
            {
                aimed_now = {}; // nothing found yet: try again next time
                return &aimed_now;
            }
            found = script_aims
                        .emplace(ids[index], script_slots(run_scripts, rule.range.first, rule.range.last, rule.op.engine,
                                                          rule.op.type == OpType::ScriptNudge))
                        .first;
            keep_inside(rule, found->second, [](const ScriptSlot &s) { return s.offset; });
        }
        aimed_now = {};
        aimed_now.script_slots = &found->second;
        return &aimed_now;
    }
    if (is_word_op(rule.op.type))
    {
        auto found = word_aims.find(ids[index]);
        if (found == word_aims.end())
        {
            if (!run_words && game_words)
                run_words = game_words();
            if (!run_words)
            {
                aimed_now = {};
                return &aimed_now;
            }
            if (run_flags.empty() && code_flags)
                run_flags = code_flags();
            found = word_aims.emplace(ids[index], aim_words(run_words, rule.range.first, rule.range.last, run_flags)).first;
            keep_inside(rule, found->second.at, [&](uint32_t k) { return run_words->words[k].offset; });
        }
        aimed_now = {};
        aimed_now.words = &found->second;
        return &aimed_now;
    }
    if (is_state_op(rule.op.type))
    {
        auto found = state_aims.find(ids[index]);
        if (found == state_aims.end())
        {
            if (run_states.empty() && state_variables)
                run_states = state_variables();
            if (run_states.empty())
            {
                aimed_now = {}; // nothing found yet: try again next time
                return &aimed_now;
            }
            found = state_aims
                        .emplace(ids[index], state_targets(run_states, rule.range.first, rule.range.last, rule.op.engine))
                        .first;
            keep_inside(rule, found->second, [](const StateTarget &t) { return t.address; });
        }
        aimed_now = {};
        aimed_now.states = &found->second;
        aimed_now.state_in_play = state_in_play ? &state_in_play : nullptr;
        return &aimed_now;
    }
    if (is_jump_op(rule.op.type))
    {
        auto found = swaps.find(ids[index]);
        if (found == swaps.end())
        {
            if (run_jumps.empty() && jump_tables)
                run_jumps = jump_tables();
            if (run_jumps.empty())
            {
                aimed_now = {}; // nothing known yet: try again next time
                return &aimed_now;
            }
            found = swaps.emplace(ids[index], swap_slots(run_jumps, rule.range.first, rule.range.last, rule.op.likely)).first;
            keep_inside(rule, found->second, [](const SwapSlot &s) { return s.offset; });
        }
        aimed_now = { nullptr, {}, &found->second };
        return &aimed_now;
    }
    if (rule.behaviour || rule.showing)
    {
        // Later only, never back: a test ahead takes the list the game itself then uses, and a
        // rollback keeps the one it had.
        uint64_t part = frame / kRamKindFrames;
        auto found = ram_aims.find(ids[index]);
        if (found == ram_aims.end() || part > found->second.taken)
        {
            if (rule.behaviour && ram_kinds && (run_kinds.empty() || part != run_kinds_taken))
            {
                run_kinds = ram_kinds();
                run_kinds_taken = part;
            }
            if (rule.showing && ram_showing && (run_showing.empty() || part != run_showing_taken))
            {
                run_showing = ram_showing();
                run_showing_taken = part;
            }
            if ((!rule.behaviour || !run_kinds.empty()) && (!rule.showing || !run_showing.empty())) // not known yet: try again next time
            {
                RamAim aim;
                aim.taken = part;
                for (size_t o = rule.range.first; o <= rule.range.last && o < std::max(run_kinds.size(), run_showing.size()); o++)
                    if ((!rule.behaviour || (rule.behaviour >> run_kinds[o] & 1)) && (!rule.showing || run_showing[o]))
                        aim.bytes.push_back(uint32_t(o));
                keep_inside(rule, aim.bytes, [](uint32_t o) { return o; });
                found = ram_aims.insert_or_assign(ids[index], std::move(aim)).first;
            }
        }
        aimed_now = {};
        if (found != ram_aims.end())
            aimed_now.bytes = &found->second.bytes;
        return &aimed_now;
    }
    if (run_flags.empty() && code_flags)
        run_flags = code_flags();
    std::span<const uint8_t> flags = run_flags;
    if (flags.empty() && !aimed.count(ids[index]))
    {
        aimed_now = { nullptr, flags }; // nothing known yet: try again next time
        return &aimed_now;
    }
    if (rule.aim.in_busy_functions && !run_busy_taken && busy_code)
    {
        run_busy = busy_code();
        run_busy_taken = !run_busy.empty(); // nothing learned yet: ask again next time
    }
    if (rule.aim.in_busy_functions && run_busy.empty() && !aimed.count(ids[index]))
    {
        aimed_now = { nullptr, flags };
        return &aimed_now;
    }
    if (rule.aim.low_risk && !run_low_risk_taken && low_risk_code)
    {
        run_low_risk = low_risk_code();
        run_low_risk_taken = !run_low_risk.empty();
    }
    if (rule.aim.low_risk && run_low_risk.empty() && !aimed.count(ids[index]))
    {
        aimed_now = { nullptr, flags };
        return &aimed_now;
    }
    auto [it, fresh] = aimed.try_emplace(ids[index]);
    if (fresh)
    {
        size_t size = mem.size(Target::ROM);
        if (const uint8_t *raw = mem.data(Target::ROM))
            it->second = aim_rule(rule, { raw, size }, flags, &run_busy, &run_low_risk);
        else
        {
            std::vector<uint8_t> rom(size);
            for (size_t i = 0; i < size; i++)
                rom[i] = mem.read(Target::ROM, uint32_t(i));
            it->second = aim_rule(rule, rom, flags, &run_busy, &run_low_risk);
        }
    }
    aimed_now = { &it->second, flags };
    return &aimed_now;
}

size_t Engine::aimed_count(size_t index) const
{
    if (index >= ids.size())
        return 0;
    if (auto s = swaps.find(ids[index]); s != swaps.end())
        return s->second.size();
    if (auto k = kills.find(ids[index]); k != kills.end())
        return k->second.size();
    if (auto sc = script_aims.find(ids[index]); sc != script_aims.end())
        return sc->second.size();
    if (auto w = word_aims.find(ids[index]); w != word_aims.end())
        return w->second.at.size();
    if (auto st = state_aims.find(ids[index]); st != state_aims.end())
        return st->second.size();
    if (auto r = ram_aims.find(ids[index]); r != ram_aims.end())
        return r->second.bytes.size();
    auto it = aimed.find(ids[index]);
    return it == aimed.end() ? 0 : it->second.size();
}

std::vector<LoggedEvent> Engine::preview_next(MemoryAccess &mem, std::optional<Target> only)
{
    std::vector<LoggedEvent> out;
    if (!is_active || waiting())
        return out;
    auto snap = snapshot();
    uint16_t hotkeys = pending_hotkeys;
    auto queued = flips;
    OverlayMemory nothing_lands(mem);
    on_frame(nothing_lands);
    for (auto &e : log)
        if (e.frame == frame && (!only || e.write.target == *only))
            out.push_back(e);
    restore(snap);
    pending_hotkeys = hotkeys;
    flips = std::move(queued);
    return out;
}

void Engine::veto(uint64_t at, Target target, const std::vector<uint32_t> &offsets)
{
    for (uint32_t o : offsets)
        vetoed.push_back({ at, target, o });
}

void Engine::drop_vetoes_through(uint64_t at)
{
    std::erase_if(vetoed, [&](const Veto &v) { return v.frame <= at; });
}

EngineSnapshot Engine::snapshot() const
{
    return { frame, ids, runtimes, held_firings, land_through, left_put_backs, before };
}

void Engine::restore(const EngineSnapshot &snap)
{
    frame = snap.frame;
    held_firings = snap.held;
    std::erase_if(held_firings, [&](const HeldFiring &f) { return !index_of(f.rule_id); }); // rules since gone
    land_through = snap.land_through;
    rebuild_held_bytes();
    left_put_backs = snap.left_put_backs;
    before = snap.before;
    for (size_t j = 0; j < snap.rule_ids.size() && j < snap.runtimes.size(); j++)
        if (!index_of(snap.rule_ids[j])) // edited or removed since
            leave_put_backs(snap.runtimes[j]);
    for (size_t i = 0; i < ids.size(); i++)
    {
        double from = runtimes[i].map.from;
        runtimes[i] = RuleRuntime{};
        for (size_t j = 0; j < snap.rule_ids.size() && j < snap.runtimes.size(); j++)
            if (snap.rule_ids[j] == ids[i])
                runtimes[i] = snap.runtimes[j];
        // A strength map's strength is the one it had then (UX-19).
        if (i < current.rules.size() && runtimes[i].map.started())
            current.rules[i].intensity = runtimes[i].map.now / 100.0;
        else if (i < current.rules.size() && from >= 0) // before the map had moved it
            current.rules[i].intensity = from;
    }
    pending_hotkeys = 0;
    while (!log.empty() && log.back().frame > frame)
        log.pop_back();
}

void Engine::reroll_rule(size_t index, uint64_t salt)
{
    if (index < current.rules.size())
        current.rules[index].salt = salt;
}

void Engine::mute_rule_until(size_t index, uint64_t until)
{
    if (index < mutes.size())
    {
        mutes[index] = until;
        forget_held(ids[index]); // quiet means nothing of its lands
    }
}

uint64_t Engine::muted_until(size_t index) const
{
    return index < mutes.size() ? mutes[index] : 0;
}

void Engine::set_rule_intensity(size_t index, double intensity)
{
    if (index < current.rules.size())
    {
        current.rules[index].intensity = intensity;
        if (index < runtimes.size() && runtimes[index].map.started())
        {
            runtimes[index].map.base = runtimes[index].map.now = std::round(intensity * 100.0);
            runtimes[index].map.from = intensity;
        }
    }
}

void Engine::set_rule_strength_map(size_t index, std::vector<StrengthMapEntry> map)
{
    if (index >= current.rules.size())
        return;
    current.rules[index].strength_map = std::move(map);
    edit_count++; // a test ahead has the old map's state
    // As held now: an input that is already down (or a not-held one that is up) isn't a press.
    if (index < runtimes.size())
    {
        runtimes[index].map.held = held_bits(current.rules[index].strength_map, held_inputs);
        if (!keeps_record(current.rules[index]))
            runtimes[index].revert = {}; // nothing will put it back that way: no record (UX-21)
    }
}

void Engine::set_rule_strength_reset(size_t index, int reset)
{
    if (index < current.rules.size())
        current.rules[index].strength_reset = std::clamp(reset, -1, 100);
}

bool Engine::gate_open(const Trigger &when, const std::map<std::string, bool> &now, const std::map<std::string, bool> &was)
{
    if (when.named().empty())
        return true;
    auto it = now.find(when.named());
    if (it == now.end())
        return false; // a trigger the game doesn't have: never, whichever way it is asked
    if (!when.on_turn())
        return it->second != when.only_while_not;
    auto then = was.find(when.turns);
    return then != was.end() && then->second != it->second && it->second == (when.type == TriggerType::TurnsTrue);
}

std::vector<std::string> Engine::named_triggers() const
{
    std::vector<std::string> out;
    auto add = [&](const std::string &name) {
        if (!name.empty() && std::find(out.begin(), out.end(), name) == out.end())
            out.push_back(name);
    };
    for (auto &rule : current.rules)
    {
        add(rule.when.named());
        for (auto &e : rule.strength_map)
            add(e.input.trigger);
    }
    for (auto &input : current.reset_on)
        add(input.trigger);
    for (auto &s : current.switches)
        add(s.gate.trigger);
    for (auto &c : current.changes)
        add(c.gate.trigger);
    return out;
}

std::vector<std::string> Engine::missing_triggers() const
{
    std::vector<std::string> out;
    auto names = named_triggers();
    names.insert(names.end(), script.game_triggers().begin(), script.game_triggers().end());
    for (auto &name : names)
        if (!memory_triggers.count(name) && !script.owns(name) && std::find(out.begin(), out.end(), name) == out.end())
            out.push_back(name);
    return out;
}

void Engine::step_strength_maps(const std::map<std::string, bool> &triggers)
{
    // As read this frame; for a map that starts now too, so a trigger already true isn't a press.
    held_inputs.triggers = triggers;
    last_inputs.triggers = triggers;
    for (size_t i = 0; i < current.rules.size() && i < runtimes.size(); i++)
    {
        auto &rule = current.rules[i];
        if (rule.strength_map.empty())
            continue;
        auto &state = runtimes[i].map;
        if (!state.started())
        {
            state.from = rule.intensity;
            state.base = state.now = std::round(rule.intensity * 100.0);
            state.held = held_bits(rule.strength_map, last_inputs); // as they were: no press at the start (UX-20)
        }
        state = step_strength_map(rule.strength_map, held_bits(rule.strength_map, held_inputs), state);
        rule.intensity = state.now / 100.0;
    }
}

namespace
{
uint32_t down_bits(const std::vector<MapInput> &inputs, const HeldInputs &held)
{
    uint32_t bits = 0;
    for (size_t j = 0; j < inputs.size() && j < kMaxMapEntries; j++)
        if (input_down(inputs[j], held))
            bits |= uint32_t(1) << j;
    return bits;
}
} // namespace

void Engine::watch_reset_inputs(const std::map<std::string, bool> &triggers_were)
{
    before.reset_asked.clear();
    uint32_t down = down_bits(current.reset_on, held_inputs);
    uint32_t pressed = down & ~before.reset_held.value_or(down_bits(current.reset_on, last_inputs)); // as the maps start
    before.reset_held = down;
    for (size_t j = 0; j < current.reset_on.size() && j < kMaxMapEntries && before.reset_asked.empty(); j++)
    {
        auto &input = current.reset_on[j];
        bool new_here = !input.trigger.empty() && !triggers_were.count(input.trigger); // it hasn't turned: nobody asked before
        if ((pressed >> j & 1) && !new_here)
            before.reset_asked = describe_input(input);
    }
}

bool Engine::set_script(const std::string &text)
{
    ScriptError ignored;
    auto parsed = TriggerScript::parse(text, ignored);
    if (!parsed)
        return false;
    script = std::move(*parsed);
    current.script = text;
    script_edit++;
    edit_count++;
    return true;
}

void Engine::set_reset_on(std::vector<MapInput> inputs)
{
    current.reset_on = std::move(inputs);
    before.reset_held = down_bits(current.reset_on, held_inputs);
    edit_count++;
}

EngineStatus Engine::status() const
{
    EngineStatus s;
    s.active = is_active;
    s.frame = frame;
    s.seed = current.seed;
    s.recipe_name = current.name;
    for (auto &rt : runtimes)
        s.firings += rt.firings;
    return s;
}

} // namespace corrupt
