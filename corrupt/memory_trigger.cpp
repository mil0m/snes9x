#include "memory_trigger.h"
#include "recipe_json.h"

#include <cctype>

namespace corrupt
{

std::optional<uint32_t> trigger_reads(const MemoryTrigger &t, const MemoryAccess &mem)
{
    if (t.where.last < t.where.first || size_t(t.where.last) >= mem.size(t.where.target))
        return std::nullopt;
    uint32_t v = mem.read(t.where.target, t.where.first);
    if (t.bit >= 0)
        return (v >> (t.bit & 7)) & 1;
    if (t.where.last > t.where.first)
        v |= uint32_t(mem.read(t.where.target, t.where.first + 1)) << 8;
    return v;
}

bool trigger_true(const MemoryTrigger &t, const MemoryAccess &mem)
{
    auto v = trigger_reads(t, mem);
    if (!v)
        return false;
    switch (t.test)
    {
    case TriggerTest::Is: return *v == t.value;
    case TriggerTest::Above: return *v > t.value;
    case TriggerTest::Below: return *v < t.value;
    }
    return false;
}

std::optional<std::string> validate_memory_trigger(const MemoryTrigger &t, const MemoryAccess &mem)
{
    if (auto err = validate_range(t.where, mem))
        return err;
    if (t.where.length() > 2)
        return "a trigger reads one or two bytes";
    if (t.bit < -1 || t.bit > 7)
        return "a trigger's bit is 0 to 7";
    uint32_t max = t.bit >= 0 ? 1 : t.where.length() == 2 ? 0xFFFF : 0xFF;
    if (t.value > max)
        return "the value is past what the place can hold (" + std::to_string(max) + ")";
    return std::nullopt;
}

bool same_condition(const MemoryTrigger &a, const MemoryTrigger &b)
{
    return a.where.target == b.where.target && a.where.first == b.where.first && a.where.last == b.where.last &&
           a.bit == b.bit && a.test == b.test && a.value == b.value;
}

const char *trigger_test_name(TriggerTest test)
{
    switch (test)
    {
    case TriggerTest::Is: return "is";
    case TriggerTest::Above: return "above";
    case TriggerTest::Below: return "below";
    }
    return "is";
}

std::string describe_memory_trigger(const MemoryTrigger &t)
{
    std::string text = target_name(t.where.target);
    text += " " + (t.region.empty() ? hex_address(t.where.first, t.where.target) : t.region);
    if (t.where.last > t.where.first && t.region.empty())
        text += ".." + hex_address(t.where.last, t.where.target);
    if (t.bit >= 0)
        text += " bit " + std::to_string(t.bit);
    text += t.test == TriggerTest::Is ? " is " : t.test == TriggerTest::Above ? " is above " : " is below ";
    return text + std::to_string(t.value);
}

int single_bit(uint8_t bits)
{
    for (int b = 0; b < 8; b++)
        if (bits == uint8_t(1u << b))
            return b;
    return -1;
}

std::optional<uint32_t> typed_address(std::string_view text, Target target)
{
    while (!text.empty() && std::isspace((unsigned char)text.front()))
        text.remove_prefix(1);
    while (!text.empty() && std::isspace((unsigned char)text.back()))
        text.remove_suffix(1);
    auto hex = [](std::string_view s, size_t most) -> std::optional<uint32_t> {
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
    };
    std::optional<uint32_t> at;
    if (auto colon = text.find(':'); colon != std::string_view::npos)
    {
        auto bank_text = text.substr(0, colon);
        if (!bank_text.empty() && bank_text.front() == '$')
            bank_text.remove_prefix(1);
        auto bank = hex(bank_text, 2), low = hex(text.substr(colon + 1), 4);
        if (!bank || !low || target != Target::WRAM)
            return std::nullopt;
        if ((*bank & 0x7F) < 0x40 && *low < 0x2000) // work RAM's first 8 KB, seen from the other banks
            at = *low;
        else if (*bank == 0x7E || *bank == 0x7F)
            at = ((*bank - 0x7E) << 16) | *low;
    }
    else if (auto n = parse_number(text))
    {
        if (*n >= 0 && *n <= 0xFFFFFF)
            at = uint32_t(*n);
    }
    else
        at = hex(text, 6); // "7E0072"
    if (at && target == Target::WRAM && *at >= 0x7E0000 && *at < 0x800000)
        *at -= 0x7E0000;
    LargestMemory largest;
    if (!at || *at >= largest.size(target))
        return std::nullopt;
    return at;
}

} // namespace corrupt
