#include "bps.h"

#include <algorithm>
#include <array>

namespace corrupt
{
namespace
{

uint32_t crc32(std::span<const uint8_t> bytes)
{
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; i++)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    uint32_t c = 0xFFFFFFFFu;
    for (auto b : bytes)
        c = table[(c ^ b) & 0xFF] ^ c >> 8;
    return ~c;
}

// The format's numbers: seven bits at a time, the last one marked; no number has two forms.
void number(std::vector<uint8_t> &out, uint64_t n)
{
    for (;;)
    {
        uint8_t low = n & 0x7F;
        n >>= 7;
        if (!n)
        {
            out.push_back(0x80 | low);
            return;
        }
        out.push_back(low);
        n--;
    }
}

void word(std::vector<uint8_t> &out, uint32_t w)
{
    for (int i = 0; i < 4; i++)
        out.push_back(uint8_t(w >> 8 * i));
}

} // namespace

std::vector<uint8_t> bps_patch(std::span<const uint8_t> from, std::span<const uint8_t> to)
{
    enum { AsBefore, Given };
    std::vector<uint8_t> out = { 'B', 'P', 'S', '1' };
    number(out, from.size());
    number(out, to.size());
    number(out, 0); // no notes

    auto same = [&](size_t i) { return i < from.size() && from[i] == to[i]; };
    for (size_t i = 0; i < to.size();)
    {
        size_t end = i;
        if (same(i))
        {
            while (end < to.size() && same(end))
                end++;
            number(out, uint64_t(end - i - 1) << 2 | AsBefore);
        }
        else
        {
            // A byte or two that are the same go along: cheaper than two more commands.
            for (size_t j = i; j < to.size() && j < end + 3; j++)
                if (!same(j))
                    end = j + 1;
            number(out, uint64_t(end - i - 1) << 2 | Given);
            out.insert(out.end(), to.begin() + long(i), to.begin() + long(end));
        }
        i = end;
    }
    word(out, crc32(from));
    word(out, crc32(to));
    word(out, crc32(out));
    return out;
}

} // namespace corrupt
