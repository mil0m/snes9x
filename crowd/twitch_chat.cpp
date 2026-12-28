#include "twitch_chat.h"

#include <map>

namespace crowd
{
namespace
{
// A tag's value as it was before IRC took its spaces and semicolons.
std::string unescaped(std::string_view v)
{
    std::string out;
    for (size_t i = 0; i < v.size(); i++)
    {
        if (v[i] != '\\')
        {
            out += v[i];
            continue;
        }
        if (++i == v.size())
            break;
        out += v[i] == 's' ? ' ' : v[i] == ':' ? ';' : v[i] == 'r' ? '\r' : v[i] == 'n' ? '\n' : v[i];
    }
    return out;
}

struct Line
{
    std::map<std::string, std::string, std::less<>> tags;
    std::string_view who; // "ann" of ":ann!ann@ann.tmi.twitch.tv"
    std::string_view command;
    std::string_view to;   // the first thing after the command
    std::string_view rest; // after the ':'
    std::string tag(std::string_view name) const
    {
        auto it = tags.find(name);
        return it == tags.end() ? std::string() : it->second;
    }
};

std::string_view take(std::string_view &s, char until)
{
    auto end = s.find(until);
    auto out = s.substr(0, end);
    s = end == std::string_view::npos ? std::string_view() : s.substr(end + 1);
    return out;
}

Line parse(std::string_view s)
{
    Line l;
    if (s.starts_with('@'))
    {
        s.remove_prefix(1);
        auto tags = take(s, ' ');
        while (!tags.empty())
        {
            auto pair = take(tags, ';');
            auto key = take(pair, '=');
            l.tags.emplace(key, unescaped(pair));
        }
    }
    if (s.starts_with(':'))
    {
        s.remove_prefix(1);
        auto from = take(s, ' ');
        l.who = from.substr(0, from.find('!'));
    }
    l.command = take(s, ' ');
    if (s.starts_with(':'))
        l.rest = s.substr(1);
    else
    {
        l.to = take(s, ' ');
        if (auto colon = s.find(':'); colon != std::string_view::npos)
            l.rest = s.substr(colon + 1);
    }
    return l;
}

// "broadcaster/1,subscriber/12" has the badge "subscriber".
bool has_badge(std::string_view badges, std::string_view name)
{
    while (!badges.empty())
    {
        auto badge = take(badges, ',');
        if (badge.substr(0, badge.find('/')) == name)
            return true;
    }
    return false;
}

Role role_of(const Line &l)
{
    // Shared Chat: said in another channel's chat, with that channel's badges.
    if (auto source = l.tag("source-room-id"); !source.empty() && source != l.tag("room-id"))
        return Role::Everyone;
    auto badges = l.tag("badges");
    if (has_badge(badges, "broadcaster"))
        return Role::Streamer;
    if (l.tag("mod") == "1" || has_badge(badges, "moderator") || has_badge(badges, "lead_moderator"))
        return Role::Moderator;
    if (l.tag("subscriber") == "1" || has_badge(badges, "subscriber") || has_badge(badges, "founder") ||
        has_badge(badges, "vip"))
        return Role::Subscriber;
    return Role::Everyone;
}
} // namespace

std::vector<std::string> TwitchChat::greet()
{
    joined = false;
    return { "CAP REQ :twitch.tv/tags twitch.tv/commands", "NICK justinfan" + std::to_string(number), "JOIN #" + channel };
}

Heard TwitchChat::read(std::string_view text)
{
    Heard out;
    while (!text.empty())
    {
        auto one = take(text, '\n');
        if (one.ends_with('\r'))
            one.remove_suffix(1);
        if (one.empty())
            continue;
        Line l = parse(one);
        if (l.command == "PING")
            out.send.push_back("PONG :" + std::string(l.rest));
        else if (l.command == "RECONNECT")
            out.reconnect = true;
        else if (l.command == "ROOMSTATE" && l.to == "#" + channel) // sent on joining a channel there is
            joined = true;
        else if (l.command == "PRIVMSG" && l.to == "#" + channel)
        {
            Message m;
            m.id = l.tag("id");
            m.viewer.id = l.tag("user-id");
            if (m.viewer.id.empty())
                m.viewer.id = l.who;
            auto name = l.tag("display-name");
            m.viewer.name = clean_name(name.empty() ? l.who : std::string_view(name));
            m.viewer.role = role_of(l);
            m.text = l.rest;
            out.messages.push_back(std::move(m));
        }
    }
    return out;
}

} // namespace crowd
