#include "value_search.h"

#include <algorithm>

namespace corrupt
{

const char *value_test_words(ValueTest test)
{
    switch (test)
    {
    case ValueTest::Same: return "stayed the same";
    case ValueTest::Changed: return "changed";
    case ValueTest::Up: return "went up";
    case ValueTest::Down: return "went down";
    case ValueTest::Is: return "is";
    }
    return "";
}

std::string bit_test_words(ValueTest test, uint32_t number)
{
    switch (test)
    {
    case ValueTest::Up: return "turned on";
    case ValueTest::Down: return "turned off";
    case ValueTest::Is: return number ? "is on" : "is off";
    default: return value_test_words(test);
    }
}

uint32_t ValueSearch::value(std::span<const uint8_t> bytes, uint32_t place) const
{
    if (bits())
        return (bytes[place >> 3] >> (place & 7)) & 1;
    uint32_t v = bytes[place];
    if (bytes_wide == 2)
        v |= uint32_t(bytes[place + 1]) << 8;
    return v;
}

bool ValueSearch::inside(std::span<const uint8_t> bytes, uint32_t place) const
{
    return bits() ? size_t(place >> 3) < bytes.size() : size_t(place) + size_t(bytes_wide) <= bytes.size();
}

void ValueSearch::start(std::span<const uint8_t> bytes, int width)
{
    steps.clear();
    bytes_wide = width == 2 ? 2 : width == kBit ? kBit : 1;
    Step first;
    size_t places = bits() ? bytes.size() * 8 : bytes.size() >= size_t(bytes_wide) ? bytes.size() - size_t(bytes_wide) + 1 : 0;
    first.at.reserve(places);
    first.was.reserve(places);
    for (uint32_t o = 0; o < places; o++)
    {
        first.at.push_back(o);
        first.was.push_back(uint16_t(value(bytes, o)));
    }
    steps.push_back(std::move(first));
}

void ValueSearch::clear()
{
    steps.clear();
}

const std::string &ValueSearch::last_answer() const
{
    static const std::string none;
    return steps.empty() ? none : steps.back().said;
}

size_t ValueSearch::answer(ValueTest test, std::span<const uint8_t> bytes, uint32_t number)
{
    if (steps.empty())
    {
        if (test != ValueTest::Is)
            return 0;
        start(bytes, number > kMaxValue1 && !bits() ? 2 : bytes_wide);
    }
    const Step &from = steps.back();
    Step next;
    for (size_t i = 0; i < from.at.size(); i++)
    {
        uint32_t o = from.at[i];
        if (!inside(bytes, o))
            continue; // the memory shrank: nothing past its end
        uint32_t now = value(bytes, o), was = from.was[i];
        bool keep = false;
        switch (test)
        {
        case ValueTest::Same: keep = now == was; break;
        case ValueTest::Changed: keep = now != was; break;
        case ValueTest::Up: keep = now > was; break;
        case ValueTest::Down: keep = now < was; break;
        case ValueTest::Is: keep = now == number; break;
        }
        if (keep)
        {
            next.at.push_back(o);
            next.was.push_back(uint16_t(now));
        }
    }
    if (bits())
        next.said = bit_test_words(test, number);
    else
    {
        next.said = value_test_words(test);
        if (test == ValueTest::Is)
            next.said += " " + std::to_string(number);
    }
    steps.push_back(std::move(next));
    return left();
}

size_t ValueSearch::only(const std::vector<uint32_t> &places, const std::string &said, std::span<const uint8_t> bytes,
                         int width)
{
    if (steps.empty())
        start(bytes, width == 2 ? 2 : 1);
    if (bits())
        return left();
    Step next;
    for (uint32_t o : places)
        if (inside(bytes, o) && holds(o))
        {
            next.at.push_back(o);
            next.was.push_back(uint16_t(value(bytes, o)));
        }
    next.said = said;
    steps.push_back(std::move(next));
    return left();
}

bool ValueSearch::undo()
{
    if (steps.size() < 2)
        return false;
    steps.pop_back();
    return true;
}

std::vector<ValueHit> ValueSearch::hits(std::span<const uint8_t> bytes, size_t max) const
{
    std::vector<ValueHit> out;
    if (steps.empty())
        return out;
    const Step &s = steps.back();
    for (size_t i = 0; i < s.at.size() && out.size() < max; i++)
    {
        uint32_t o = s.at[i];
        uint32_t now = inside(bytes, o) ? value(bytes, o) : s.was[i];
        if (bits())
            out.push_back({ o >> 3, s.was[i], now, int(o & 7) });
        else
            out.push_back({ o, s.was[i], now });
    }
    return out;
}

bool ValueSearch::holds(uint32_t offset, int bit) const
{
    if (bits())
    {
        if (bit < 0 || bit > 7)
            return false;
        offset = offset * 8 + uint32_t(bit);
    }
    if (steps.empty())
        return false;
    auto &at = steps.back().at;
    return steps.size() == 1 ? std::binary_search(at.begin(), at.end(), offset)
                             : std::find(at.begin(), at.end(), offset) != at.end();
}

} // namespace corrupt
