#include "recipe.h"
#include "trigger_script.h"

#include <algorithm>

namespace corrupt
{

namespace
{
TriggerScript script_of(const Recipe &recipe)
{
    if (recipe.script.empty())
        return {};
    ScriptError ignored;
    return TriggerScript::parse(recipe.script, ignored).value_or(TriggerScript{});
}

bool uses(const Recipe &recipe, const TriggerScript &script, const std::string &name)
{
    if (name.empty() || script.owns(name))
        return false;
    for (auto &rule : recipe.rules)
    {
        if (rule.when.named() == name)
            return true;
        for (auto &e : rule.strength_map)
            if (e.input.trigger == name)
                return true;
    }
    for (auto &input : recipe.reset_on)
        if (input.trigger == name)
            return true;
    auto follows = [&](auto &s) { return s.gate.trigger == name; };
    if (std::any_of(recipe.switches.begin(), recipe.switches.end(), follows) ||
        std::any_of(recipe.changes.begin(), recipe.changes.end(), follows))
        return true;
    auto &asked = script.game_triggers();
    return std::find(asked.begin(), asked.end(), name) != asked.end();
}
} // namespace

bool uses_trigger(const Recipe &recipe, const std::string &name)
{
    return uses(recipe, script_of(recipe), name);
}

std::vector<std::string> script_triggers(const Recipe &recipe)
{
    return script_of(recipe).own_triggers();
}

void rename_trigger_in(Recipe &recipe, const std::string &from, const std::string &to)
{
    if (script_of(recipe).owns(from))
        return;
    recipe.script = rename_in_script(recipe.script, from, to);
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
    for (auto &s : recipe.switches)
        if (s.gate.trigger == from)
            s.gate.trigger = to;
    for (auto &c : recipe.changes)
        if (c.gate.trigger == from)
            c.gate.trigger = to;
}

MemoryTriggers triggers_of(const Recipe &recipe, const MemoryTriggers &all)
{
    MemoryTriggers out;
    auto script = script_of(recipe);
    for (auto &[name, t] : all)
        if (uses(recipe, script, name))
            out.emplace(name, t).first->second.region.clear();
    return out;
}

} // namespace corrupt
