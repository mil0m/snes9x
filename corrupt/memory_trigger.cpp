#include "memory_trigger.h"
#include "recipe_json.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>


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
    return v && test_holds(t, *v);
}

bool test_holds(const MemoryTrigger &t, uint32_t reads)
{
    switch (t.test)
    {
    case TriggerTest::Is: return reads == t.value;
    case TriggerTest::Above: return reads > t.value;
    case TriggerTest::Below: return reads < t.value;
    case TriggerTest::AnyOf:
        return std::any_of(t.values.begin(), t.values.end(), [&](auto &v) { return reads >= v.first && reads <= v.second; });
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
    if (t.test == TriggerTest::AnyOf)
    {
        if (t.bit >= 0)
            return "a bit is 0 or 1: it needs no list";
        if (t.values.empty())
            return "the list of values is empty";
        if (t.values.size() > kMaxListedValues)
            return "a list holds up to " + std::to_string(kMaxListedValues) + " values or ranges";
        for (auto &[first, last] : t.values)
            if (last > max || first > last)
                return "a value is past what the place can hold (" + std::to_string(max) + ")";
        return std::nullopt;
    }
    if (t.value > max)
        return "the value is past what the place can hold (" + std::to_string(max) + ")";
    return std::nullopt;
}

bool same_condition(const MemoryTrigger &a, const MemoryTrigger &b)
{
    return a.where.target == b.where.target && a.where.first == b.where.first && a.where.last == b.where.last &&
           a.bit == b.bit && a.test == b.test &&
           (a.test == TriggerTest::AnyOf ? tidy(a.values) == tidy(b.values) : a.value == b.value);
}

const char *trigger_test_name(TriggerTest test)
{
    switch (test)
    {
    case TriggerTest::Is: return "is";
    case TriggerTest::Above: return "above";
    case TriggerTest::Below: return "below";
    case TriggerTest::AnyOf: return "any_of";
    }
    return "is";
}

ValueList tidy(ValueList values)
{
    for (auto &[first, last] : values)
        if (last < first)
            std::swap(first, last);
    std::sort(values.begin(), values.end());
    values.erase(std::unique(values.begin(), values.end()), values.end());
    return values;
}

std::string values_text(const ValueList &values)
{
    std::string text;
    for (auto &[first, last] : values)
    {
        const char *form = last > 0xFF ? "$%04X" : "$%02X";
        char buf[16];
        snprintf(buf, sizeof(buf), form, unsigned(first));
        text += (text.empty() ? "" : ", ") + std::string(buf);
        if (last != first)
        {
            snprintf(buf, sizeof(buf), form, unsigned(last));
            text += "-" + std::string(buf);
        }
    }
    return text;
}

std::optional<ValueList> typed_values(std::string_view text)
{
    size_t at = 0;
    auto blank = [&] {
        while (at < text.size() && std::isspace(uint8_t(text[at])))
            at++;
    };
    auto one = [&]() -> std::optional<uint32_t> {
        blank();
        if (at < text.size() && text[at] == '#') // the assembler's way
            at++;
        int base = 10;
        if (at < text.size() && text[at] == '$')
            base = 16, at++;
        else if (at + 1 < text.size() && text[at] == '0' && (text[at + 1] == 'x' || text[at + 1] == 'X'))
            base = 16, at += 2;
        uint32_t v = 0;
        auto [end, err] = std::from_chars(text.data() + at, text.data() + text.size(), v, base);
        if (err != std::errc() || v > 0xFFFF)
            return std::nullopt;
        at = size_t(end - text.data());
        return at < text.size() && std::isalnum(uint8_t(text[at])) ? std::nullopt : std::optional(v); // "0B" is no number
    };
    ValueList out;
    for (blank(); at < text.size(); blank())
    {
        auto first = one();
        if (!first)
            return std::nullopt;
        auto last = first;
        blank();
        if (at < text.size() && text[at] == '-')
        {
            at++;
            if (!(last = one()))
                return std::nullopt;
        }
        out.emplace_back(*first, *last);
        blank();
        if (at < text.size() && text[at] == ',')
            at++;
    }
    if (out.empty())
        return std::nullopt;
    return tidy(std::move(out));
}

std::string describe_memory_trigger(const MemoryTrigger &t)
{
    std::string text = target_name(t.where.target);
    text += " " + (t.region.empty() ? hex_address(t.where.first, t.where.target) : t.region);
    if (t.where.last > t.where.first && t.region.empty())
        text += ".." + hex_address(t.where.last, t.where.target);
    if (t.bit >= 0)
        text += " bit " + std::to_string(t.bit);
    if (t.test == TriggerTest::AnyOf)
        return text + " is one of " + values_text(t.values);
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

} // namespace corrupt
