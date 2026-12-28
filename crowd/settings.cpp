#include "settings.h"

#include "nlohmann/json.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace crowd
{
using json = nlohmann::json;

namespace
{
template <class T> void number(const json &j, const char *key, T &out)
{
    if (auto it = j.find(key); it != j.end() && it->is_number())
        if (double v = it->template get<double>(); std::isfinite(v) && std::abs(v) < 1e6)
            out = T(v);
}
void flag(const json &j, const char *key, bool &out)
{
    if (auto it = j.find(key); it != j.end() && it->is_boolean())
        out = it->get<bool>();
}
void text(const json &j, const char *key, std::string &out)
{
    if (auto it = j.find(key); it != j.end() && it->is_string())
        out = it->get<std::string>();
}
std::string trimmed_lower(std::string_view s)
{
    while (!s.empty() && std::isspace(uint8_t(s.front())))
        s.remove_prefix(1);
    while (!s.empty() && std::isspace(uint8_t(s.back())))
        s.remove_suffix(1);
    std::string out(s);
    for (auto &c : out)
        c = char(std::tolower(uint8_t(c)));
    return out;
}
} // namespace

std::string to_text(const Settings &s)
{
    json who = json::object();
    for (size_t i = 0; i < kVerbs; i++)
        who[verb_name(Verb(i))] = role_name(s.who[i]);
    json j = { { "twitch", s.twitch },   { "channel", s.channel },   { "backend", s.backend },
               { "url", s.backend_url }, { "vote", s.vote },         { "round", s.round_s },
               { "gap", s.gap_s },       { "wait", s.viewer_wait_s }, { "chaos_max", s.chaos_max },
               { "who", who } };
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

Settings within_limits(Settings s)
{
    s.round_s = std::clamp(s.round_s, 5, 300);
    s.gap_s = std::clamp(s.gap_s, 0, 300);
    s.viewer_wait_s = std::clamp(s.viewer_wait_s, 0, 3600);
    s.chaos_max = std::clamp(s.chaos_max, 0.0, 1.0);
    return s;
}

Settings settings_from(std::string_view line)
{
    Settings s;
    json j = json::parse(line, nullptr, false);
    if (!j.is_object())
        return s;
    flag(j, "twitch", s.twitch);
    text(j, "channel", s.channel);
    flag(j, "backend", s.backend);
    text(j, "url", s.backend_url);
    flag(j, "vote", s.vote);
    number(j, "round", s.round_s);
    number(j, "gap", s.gap_s);
    number(j, "wait", s.viewer_wait_s);
    number(j, "chaos_max", s.chaos_max);
    if (auto who = j.find("who"); who != j.end() && who->is_object())
        for (size_t i = 0; i < kVerbs; i++)
        {
            std::string name;
            text(*who, verb_name(Verb(i)), name);
            if (auto role = parse_role(name))
                s.who[i] = *role;
        }
    return within_limits(s);
}

std::string channel_name(std::string_view typed)
{
    std::string s = trimmed_lower(typed);
    if (auto at = s.find("twitch.tv/"); at != std::string::npos)
        s = s.substr(at + 10);
    if (auto end = s.find_first_of("/?#", 1); end != std::string::npos)
        s.resize(end);
    if (!s.empty() && (s[0] == '#' || s[0] == '@'))
        s.erase(0, 1);
    if (s.empty() || s.size() > 25)
        return {};
    for (char c : s)
        if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '_')
            return {};
    return s;
}

std::string backend_problem(std::string_view url)
{
    std::string s = trimmed_lower(url);
    bool secure = s.starts_with("wss://");
    if (!secure && !s.starts_with("ws://"))
        return "The address starts with wss:// (or ws:// on this computer).";
    std::string host = s.substr(secure ? 6 : 5);
    host.resize(std::min(host.find_first_of("/?#"), host.size()));
    if (host.find('@') != std::string::npos)
        return "The address can't hold a name or a password.";
    if (host.starts_with('['))
        host.resize(std::min(host.find(']') + 1, host.size()));
    else
        host.resize(std::min(host.find(':'), host.size()));
    if (host.empty() || host.find(' ') != std::string::npos)
        return "The address has no computer in it.";
    if (!secure && host != "localhost" && host != "127.0.0.1" && host != "[::1]")
        return "ws:// only works for this computer (127.0.0.1). Anywhere else, use wss://.";
    return {};
}

} // namespace crowd
