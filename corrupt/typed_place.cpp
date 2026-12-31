#include "typed_place.h"
#include "recipe_json.h"

#include <cctype>
#include <cstdio>
#include <regex>
#include <utility>

namespace corrupt
{

namespace
{

constexpr uint32_t kWorkRam = 0x7E0000, kWorkRamEnd = 0x800000;

std::string_view trimmed(std::string_view text)
{
    while (!text.empty() && std::isspace((unsigned char)text.front()))
        text.remove_prefix(1);
    while (!text.empty() && std::isspace((unsigned char)text.back()))
        text.remove_suffix(1);
    return text;
}

std::optional<uint32_t> hex(std::string_view s, size_t most)
{
    if (s.empty() || s.size() > most)
        return std::nullopt;
    uint32_t v = 0;
    for (char c : s)
    {
        if (!std::isxdigit((unsigned char)c))
            return std::nullopt;
        v = v * 16 + uint32_t(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
    }
    return v;
}

struct Address
{
    uint32_t value = 0;
    bool work_ram = false; // it had a bank that says so: `value` is the offset in work RAM
    bool decimal = false;
};

std::optional<Address> read_address(std::string_view text)
{
    text = trimmed(text);
    if (auto colon = text.find(':'); colon != std::string_view::npos)
    {
        auto bank_text = text.substr(0, colon), low_text = text.substr(colon + 1);
        if (!bank_text.empty() && bank_text.front() == '$')
            bank_text.remove_prefix(1);
        auto bank = hex(bank_text, 2), low = hex(low_text, 4);
        if (!bank || !low)
            return std::nullopt;
        if ((*bank & 0x7F) < 0x40 && *low < 0x2000) // work RAM's first 8 KB, seen from the other banks
            return Address{ *low, true, false };
        if (*bank == 0x7E || *bank == 0x7F)
            return Address{ ((*bank - 0x7E) << 16) | *low, true, false };
        return std::nullopt;
    }
    if (auto n = parse_number(text))
    {
        if (*n < 0 || *n > 0xFFFFFF)
            return std::nullopt;
        return Address{ uint32_t(*n), false, std::isdigit((unsigned char)text.front()) && text.find_first_of("xX") == std::string_view::npos };
    }
    if (auto v = hex(text, 6)) // "7E0072"
        return Address{ *v, false, false };
    return std::nullopt;
}

} // namespace

std::optional<uint32_t> typed_address(std::string_view text, Target target)
{
    auto at = read_address(text);
    if (!at || (at->work_ram && target != Target::WRAM))
        return std::nullopt;
    if (target == Target::WRAM && at->value >= kWorkRam && at->value < kWorkRamEnd)
        at->value -= kWorkRam;
    LargestMemory largest;
    if (at->value >= largest.size(target))
        return std::nullopt;
    return at->value;
}

std::optional<TypedPlace> typed_place(std::string_view text, Target current, size_t size)
{
    if (text.size() > 80) // nothing that long is one, and std::regex recurses
        return std::nullopt;
    std::string plain(text);
    for (auto dash : { "\xE2\x80\x93", "\xE2\x80\x94" }) // en and em dashes
        for (size_t at; (at = plain.find(dash)) != std::string::npos;)
            plain.replace(at, 3, "-");
    static const std::regex form(R"(\s*([$:0-9a-fx]+?)(?:\s*(?:-|\.\.\.?|\s+to\s+)\s*([$:0-9a-fx]+)|\s*\+\s*([$0-9a-fx]+)|(?:\s*[,(]\s*|\s+)([$0-9a-fx]+)\s*bytes?\)?)?\s*)",
                                 std::regex::icase | std::regex::optimize);
    std::smatch m;
    if (!std::regex_match(plain, m, form))
        return std::nullopt;
    auto first = read_address(m[1].str());
    if (!first)
        return std::nullopt;

    TypedPlace place;
    auto settle = [&](Address &a) { // from the address as written to an offset
        if (!a.work_ram && a.value >= kWorkRam && a.value < kWorkRamEnd && (current == Target::WRAM || a.value >= size))
        {
            a.value -= kWorkRam;
            a.work_ram = true;
        }
    };
    settle(*first);
    place.target = first->work_ram ? Target::WRAM : current;
    place.first = place.last = first->value;

    if (m[2].matched)
    {
        auto end = read_address(m[2].str());
        if (end && end->decimal && !first->decimal) // "$7E1600-1619": the end is hex like the start
            end = read_address("$" + m[2].str());
        if (!end)
            return std::nullopt;
        settle(*end);
        if (end->work_ram && place.target != Target::WRAM)
            return std::nullopt; // from one memory into another
        if (end->value < place.first && end->value < 0x10000 && !end->work_ram)
            end->value += place.first & 0xFF0000; // "$7F1234-$1300": in the start's bank
        place.last = end->value;
        if (place.last < place.first)
            std::swap(place.first, place.last);
        place.range = true;
    }
    else if (m[3].matched || m[4].matched)
    {
        auto bytes = parse_number(m[3].matched ? m[3].str() : m[4].str());
        if (!bytes || *bytes < 1 || *bytes > 0x1000000)
            return std::nullopt;
        place.last = place.first + uint32_t(*bytes - 1);
        place.range = true;
    }
    return place;
}

std::string work_ram_address(uint32_t offset)
{
    char text[16];
    std::snprintf(text, sizeof text, "$%06X", kWorkRam + offset);
    return text;
}

} // namespace corrupt
