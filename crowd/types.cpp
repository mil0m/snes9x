#include "types.h"

#include <cstdint>

namespace crowd
{
namespace
{
constexpr const char *kRoleNames[kRoles] = { "everyone", "subscriber", "moderator", "streamer", "nobody" };
constexpr const char *kVerbNames[kVerbs] = { "button", "chaos", "reroll", "strength", "rule", "normal", "corrupt", "crashed" };
constexpr const char *kUsage[kVerbs] = { "!1",          "!chaos 80", "!reroll",      "!strength 2 50",
                                         "!rule 2 off", "!normal",   "!corrupt off", "!crashed" };

// The character at `at` and its length in bytes; length 0 when it isn't valid UTF-8.
std::pair<uint32_t, size_t> character(std::string_view s, size_t at)
{
    uint8_t first = uint8_t(s[at]);
    size_t n = first < 0x80 ? 1 : (first >> 5) == 6 ? 2 : (first >> 4) == 14 ? 3 : (first >> 3) == 30 ? 4 : 0;
    if (n == 0 || at + n > s.size())
        return { 0, 0 };
    uint32_t c = n == 1 ? first : first & (0xFF >> (n + 1));
    for (size_t i = 1; i < n; i++)
    {
        uint8_t b = uint8_t(s[at + i]);
        if ((b >> 6) != 2)
            return { 0, 0 };
        c = (c << 6) | (b & 0x3F);
    }
    constexpr uint32_t kLeast[] = { 0, 0, 0x80, 0x800, 0x10000 };
    if (c < kLeast[n] || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF))
        return { 0, 0 };
    return { c, n };
}

bool shown(uint32_t c)
{
    if (c < 0x20 || (c >= 0x7F && c < 0xA0) || c == '<' || c == '>' || c == '&')
        return false;
    if ((c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) || c == 0xFEFF)
        return false;                      // no width, new lines, text direction
    return c < 0xE0000 || c > 0xE0FFF;     // invisible tags
}
} // namespace

const char *role_name(Role r) { return kRoleNames[size_t(r)]; }

std::optional<Role> parse_role(std::string_view name)
{
    for (size_t i = 0; i < kRoles; i++)
        if (name == kRoleNames[i])
            return Role(i);
    return std::nullopt;
}

const char *verb_name(Verb v) { return kVerbNames[size_t(v)]; }
const char *verb_usage(Verb v) { return kUsage[size_t(v)]; }

const char *result_name(Result r)
{
    switch (r)
    {
    case Result::Done: return "done";
    case Result::Waiting: return "waiting";
    case Result::Voted: return "voted";
    case Result::Later: return "later";
    case Result::Refused: return "refused";
    case Result::Failed: return "failed";
    }
    return "failed";
}

bool same_news(const News &a, const News &b)
{
    return a.game == b.game && a.voting == b.voting && a.commands == b.commands && a.options == b.options &&
           a.waiting == b.waiting && a.last == b.last;
}

std::string clean_name(std::string_view name)
{
    std::string out;
    int count = 0;
    for (size_t at = 0; at < name.size() && count < 25;)
    {
        auto [c, n] = character(name, at);
        if (n == 0)
        {
            at++;
            continue;
        }
        if (shown(c) && !(c == ' ' && out.empty()))
        {
            out.append(name.substr(at, n));
            count++;
        }
        at += n;
    }
    while (!out.empty() && out.back() == ' ')
        out.pop_back();
    return out.empty() ? "someone" : out;
}

} // namespace crowd
