#include "commands.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace crowd
{
namespace
{
// Words in lower case. Chat programs add an invisible character to say the same line twice.
std::vector<std::string> words(std::string_view text)
{
    std::vector<std::string> out;
    std::string word;
    auto end = [&] {
        if (!word.empty())
            out.push_back(std::move(word));
        word.clear();
    };
    for (size_t i = 0; i < text.size() && out.size() < 5; i++)
    {
        uint8_t c = uint8_t(text[i]);
        if (c == 0xF3 && i + 3 < text.size() && uint8_t(text[i + 1]) == 0xA0) // U+E0000 and on
            i += 3;
        else if (c <= ' ')
            end();
        else
            word += char(std::tolower(c));
    }
    end();
    return out;
}

// A whole number of at most three digits, with a % allowed after it.
std::optional<int> small_number(std::string_view s)
{
    if (s.ends_with('%'))
        s.remove_suffix(1);
    if (s.empty() || s.size() > 3)
        return std::nullopt;
    int n = 0;
    for (char c : s)
    {
        if (c < '0' || c > '9')
            return std::nullopt;
        n = n * 10 + (c - '0');
    }
    return n;
}

std::optional<bool> on_off(std::string_view s)
{
    if (s == "on")
        return true;
    if (s == "off")
        return false;
    return std::nullopt;
}

int percent(double v) { return int(std::lround(v * 100)); }

std::string rule_text(const Action &a, const GameView &game)
{
    std::string out = "rule " + std::to_string(a.number);
    size_t i = size_t(a.number - 1);
    if (i < game.rules.size() && !game.rules[i].empty())
        out += " (" + game.rules[i] + ")";
    return out;
}

std::string button_text(const Action &a, const GameView &game)
{
    for (auto &b : game.buttons)
        if (b.key == a.number && !b.label.empty())
            return b.label;
    return "button " + std::to_string(a.number);
}
} // namespace

Parsed parse_command(std::string_view text, bool bare_numbers)
{
    auto w = words(text.substr(0, 200));
    if (w.empty())
        return {};
    if (bare_numbers && w.size() == 1 && w[0].size() == 1 && w[0][0] >= '1' && w[0][0] <= '9')
        return { Action{ Verb::Button, w[0][0] - '0' }, {} };
    if (w[0].size() < 2 || w[0][0] != '!')
        return {};
    std::string name = w[0].substr(1);
    auto wrong = [](Verb v) { return Parsed{ {}, std::string("Say it like ") + verb_usage(v) }; };
    auto arg = [&](size_t i) { return i < w.size() ? std::string_view(w[i]) : std::string_view(); };

    if (name.size() == 1 && name[0] >= '1' && name[0] <= '9')
        return { Action{ Verb::Button, name[0] - '0' }, {} };
    if (name == "button")
    {
        auto n = small_number(arg(1));
        return n && *n >= 1 && *n <= 9 ? Parsed{ Action{ Verb::Button, *n }, {} } : wrong(Verb::Button);
    }
    if (name == "chaos")
    {
        auto n = small_number(arg(1));
        return n && *n <= 100 ? Parsed{ Action{ Verb::Chaos, 0, *n / 100.0 }, {} } : wrong(Verb::Chaos);
    }
    if (name == "strength")
    {
        auto rule = small_number(arg(1)), n = small_number(arg(2));
        return rule && *rule >= 1 && n && *n <= 100 ? Parsed{ Action{ Verb::Strength, *rule, *n / 100.0 }, {} }
                                                     : wrong(Verb::Strength);
    }
    if (name == "rule")
    {
        auto rule = small_number(arg(1));
        auto on = on_off(arg(2));
        return rule && *rule >= 1 && on ? Parsed{ Action{ Verb::Rule, *rule, 0, *on }, {} } : wrong(Verb::Rule);
    }
    if (name == "corrupt")
    {
        auto on = on_off(arg(1));
        return on ? Parsed{ Action{ Verb::Corrupt, 0, 0, *on }, {} } : wrong(Verb::Corrupt);
    }
    if (name == "reroll")
        return { Action{ Verb::Reroll }, {} };
    if (name == "normal")
        return { Action{ Verb::Normal }, {} };
    if (name == "crashed")
        return { Action{ Verb::Crashed }, {} };
    return {}; // another bot's command
}

std::string say(const Action &a)
{
    switch (a.verb)
    {
    case Verb::Button: return "!" + std::to_string(a.number);
    case Verb::Chaos: return "!chaos " + std::to_string(percent(a.value));
    case Verb::Reroll: return "!reroll";
    case Verb::Strength: return "!strength " + std::to_string(a.number) + " " + std::to_string(percent(a.value));
    case Verb::Rule: return "!rule " + std::to_string(a.number) + (a.on ? " on" : " off");
    case Verb::Normal: return "!normal";
    case Verb::Corrupt: return a.on ? "!corrupt on" : "!corrupt off";
    case Verb::Crashed: return "!crashed";
    }
    return {};
}

std::string describe(const Action &a, const GameView &game)
{
    switch (a.verb)
    {
    case Verb::Button: return button_text(a, game);
    case Verb::Chaos: return "Chaos " + std::to_string(percent(a.value)) + "%";
    case Verb::Reroll: return "Re-roll";
    case Verb::Strength: return rule_text(a, game) + " at " + std::to_string(percent(a.value)) + "%";
    case Verb::Rule: return rule_text(a, game) + (a.on ? " on" : " off");
    case Verb::Normal: return "Back to normal";
    case Verb::Corrupt: return a.on ? "Corruption on" : "Corruption off";
    case Verb::Crashed: return "It crashed";
    }
    return {};
}

std::string describe_done(const Action &a, const GameView &game)
{
    switch (a.verb)
    {
    case Verb::Button: return "pressed " + button_text(a, game);
    case Verb::Chaos: return "set Chaos to " + std::to_string(percent(a.value)) + "%";
    case Verb::Reroll: return "re-rolled";
    case Verb::Strength: return "set " + rule_text(a, game) + " to " + std::to_string(percent(a.value)) + "%";
    case Verb::Rule: return (a.on ? "turned on " : "turned off ") + rule_text(a, game);
    case Verb::Normal: return "went back to normal";
    case Verb::Corrupt: return a.on ? "turned corruption on" : "turned corruption off";
    case Verb::Crashed: return "said it crashed";
    }
    return {};
}

std::string problem_with(const Action &a, const GameView &game)
{
    if (!game.loaded)
        return "No game is running.";
    bool any_time = a.verb == Verb::Corrupt || a.verb == Verb::Normal || a.verb == Verb::Crashed;
    if (!game.running && !any_time)
        return "Corruption is off right now.";
    if (a.verb == Verb::Button &&
        std::none_of(game.buttons.begin(), game.buttons.end(), [&](auto &b) { return b.key == a.number; }))
        return "There is no button " + std::to_string(a.number) + ".";
    if ((a.verb == Verb::Rule || a.verb == Verb::Strength) && (a.number < 1 || size_t(a.number) > game.rules.size()))
        return "There is no rule " + std::to_string(a.number) + ".";
    return {};
}

std::string cheat_sheet(const News &news)
{
    std::string out;
    auto add = [&](const std::string &s) { out += (out.empty() ? "" : " \xC2\xB7 ") + s; };
    for (auto &c : news.commands)
    {
        if (c.who != Role::Everyone)
            continue;
        if (c.say != verb_usage(Verb::Button))
            add(c.say);
        else
            for (auto &b : news.game.buttons)
                add("!" + std::to_string(b.key) + " " + b.label);
    }
    return out;
}

} // namespace crowd
