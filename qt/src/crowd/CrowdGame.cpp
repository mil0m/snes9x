#include "crowd/CrowdGame.hpp"

using crowd::Verb;

crowd::GameView CrowdGame::look()
{
    if (since.isValid() && since.elapsed() < 100)
        return seen;
    since.start();
    auto s = status();
    seen = {};
    seen.loaded = s.game_loaded;
    seen.running = s.game_loaded && s.active && !paused();
    seen.game = s.game;
    seen.chaos = s.chaos;
    for (auto &b : s.buttons)
        seen.buttons.push_back({ b.key, b.label });
    for (auto &r : s.rules)
        seen.rules.push_back(r.name.empty() ? r.what : r.name);
    return seen;
}

std::string CrowdGame::perform(const crowd::Action &a)
{
    since.invalidate(); // what it changes is seen at once
    switch (a.verb)
    {
    case Verb::Button: control.press_hotkey(a.number); break;
    case Verb::Chaos: control.set_chaos(a.value); break;
    case Verb::Reroll: control.reroll(); break;
    case Verb::Strength:
    case Verb::Rule:
        if (a.number < 1 || size_t(a.number) > control.rule_count())
            return "There is no rule " + std::to_string(a.number) + ".";
        if (a.verb == Verb::Rule)
            control.set_rule_enabled(size_t(a.number - 1), a.on);
        else
            control.set_rule_strength(size_t(a.number - 1), a.value);
        break;
    case Verb::Normal: control.normal_here(); break;
    case Verb::Corrupt: return control.set_active(a.on);
    case Verb::Crashed: control.mark_crash(); break;
    }
    return {};
}
