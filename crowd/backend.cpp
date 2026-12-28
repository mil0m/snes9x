#include "backend.h"

#include "nlohmann/json.hpp"

namespace crowd
{
using json = nlohmann::json;

namespace
{
std::string text_of(const json &j, const char *key)
{
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
}
std::string dumped(const json &j)
{
    return j.dump(-1, ' ', false, json::error_handler_t::replace); // names may be cut or broken
}
} // namespace

Heard Backend::read(std::string_view text)
{
    Heard out;
    // Nothing it may send is deep or long.
    if (text.size() > 8192)
        return out;
    json j = json::parse(text, [](int depth, json::parse_event_t, json &) { return depth <= 3; }, false);
    if (!j.is_object())
        return out;
    Message m;
    m.id = text_of(j, "id").substr(0, 200);
    m.text = text_of(j, "say");
    if (m.text.empty())
        return out;
    if (auto d = j.find("direct"); d != j.end() && d->is_boolean())
        m.direct = d->get<bool>();
    json viewer = j.contains("viewer") && j["viewer"].is_object() ? j["viewer"] : json::object();
    m.viewer.name = clean_name(text_of(viewer, "name"));
    m.viewer.id = text_of(viewer, "id").substr(0, 200);
    if (m.viewer.id.empty())
        m.viewer.id = m.viewer.name;
    auto role = parse_role(text_of(viewer, "role"));
    m.viewer.role = role && *role != Role::Nobody ? *role : Role::Everyone;
    out.messages.push_back(std::move(m));
    return out;
}

std::string Backend::answer(const Message &m, const Answer &a)
{
    if (m.id.empty())
        return {}; // it didn't say which
    json j = { { "id", m.id }, { "result", result_name(a.result) } };
    if (!a.why.empty())
        j["why"] = a.why;
    if (a.result == Result::Later)
        j["again_in"] = a.again_in;
    return dumped(j);
}

std::string Backend::news(const News &n)
{
    json buttons = json::array(), commands = json::array();
    for (auto &b : n.game.buttons)
        buttons.push_back({ { "key", b.key }, { "label", b.label } });
    for (auto &c : n.commands)
        commands.push_back({ { "say", c.say }, { "who", role_name(c.who) } });
    json s = { { "loaded", n.game.loaded },
               { "running", n.game.running },
               { "game", n.game.game },
               { "chaos", n.game.chaos },
               { "mode", n.voting ? "vote" : "at_once" },
               { "buttons", buttons },
               { "rules", n.game.rules },
               { "commands", commands },
               { "waiting", n.waiting },
               { "last", n.last } };
    if (!n.options.empty())
    {
        json options = json::array();
        for (auto &o : n.options)
            options.push_back({ { "say", o.say }, { "text", o.text }, { "votes", o.votes } });
        s["vote"] = { { "ends_in", n.ends_in }, { "options", options } };
    }
    return dumped({ { "status", s } });
}

} // namespace crowd
