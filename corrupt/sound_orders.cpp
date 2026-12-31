#include "sound_orders.h"

#include <algorithm>

namespace corrupt
{

void SoundOrders::forget()
{
    *this = {};
}

void SoundOrders::begin_frame()
{
    now.clear();
    writes = 0;
    learning = true;
}

void SoundOrders::end_frame()
{
    if (!learning)
        return;
    learning = false;
    played++;
    if (writes > kTransfer)
    {
        // What was said just before it, and as it began, opened the transfer.
        for (auto *said : { &before, &now })
            for (auto [port, byte] : *said)
                ports[port].transfer[byte] = true;
    }
    else
        for (auto [port, byte] : now)
        {
            Port &p = ports[port];
            p.seen[byte]++;
            p.last_at[byte] = played;
            if (p.last >= 0 && byte != p.last)
            {
                p.changes++;
                p.steps += byte == uint8_t(p.last + 1);
            }
            p.last = byte;
        }
    if (writes)
        before = now;
}

bool SoundOrders::counts(int port) const
{
    const Port &p = ports[size_t(port & 3)];
    return p.changes >= 4 && p.steps * 4 > p.changes * 3;
}

bool SoundOrders::can_swap(int port, int number) const
{
    const Port &p = ports[size_t(port)];
    return number > 0 && number < kCommands && p.seen[size_t(number)] && !p.transfer[size_t(number)] && !counts(port);
}

std::vector<SoundOrder> SoundOrders::orders() const
{
    std::vector<SoundOrder> out;
    for (int port = 0; port < 4; port++)
        for (int n = 1; n < kCommands; n++)
            if (can_swap(port, n))
                out.push_back({ uint8_t(port), uint8_t(n), ports[size_t(port)].seen[size_t(n)], played - ports[size_t(port)].last_at[size_t(n)] });
    return out;
}

void SoundOrders::set_swaps(const std::vector<SoundSwap> &swaps)
{
    plays = {};
    any = false;
    for (auto &s : swaps)
        if (s.port < 4 && s.asked && s.plays && s.asked != s.plays)
        {
            plays[s.port][s.asked] = s.plays;
            any = true;
        }
    if (!any)
        answers = {};
}

std::vector<SoundSwap> SoundOrders::swaps() const
{
    std::vector<SoundSwap> out;
    for (size_t port = 0; port < 4 && any; port++)
        for (size_t n = 1; n < 256; n++)
            if (plays[port][n])
                out.push_back({ uint8_t(port), uint8_t(n), plays[port][n] });
    return out;
}

std::vector<SoundSwap> SoundOrders::mix(Rng &rng) const
{
    std::vector<SoundSwap> out;
    for (int port = 0; port < 4; port++)
    {
        std::vector<uint8_t> from;
        for (int n = 1; n < kCommands; n++)
            if (can_swap(port, n))
                from.push_back(uint8_t(n));
        // One round through all of them (Sattolo's shuffle): nobody stays, nobody comes twice.
        auto to = from;
        for (size_t i = to.size(); i-- > 1;)
            std::swap(to[i], to[size_t(rng.range(0, int64_t(i) - 1))]);
        for (size_t i = 0; i < from.size() && from.size() > 1; i++)
            out.push_back({ uint8_t(port), from[i], to[i] });
    }
    return out;
}

uint8_t SoundOrders::write(int port, uint8_t byte, uint32_t at)
{
    port &= 3;
    if (learning && ++writes <= kTransfer)
        now.push_back({ uint8_t(port), byte });
    if (!any)
        return byte;
    if (at != frame)
        in_frame = 0;
    frame = at;
    uint8_t other = plays[size_t(port)][byte];
    if (++in_frame > kTransfer || !other)
    {
        answers[size_t(port)] = {};
        return byte;
    }
    answers[size_t(port)] = { true, byte, other };
    return other;
}

uint8_t SoundOrders::read(int port, uint8_t byte) const
{
    // The chip often says a number back to show that it heard, and the game waits for its own.
    auto &a = answers[size_t(port & 3)];
    return a.swapped && a.given == byte ? a.asked : byte;
}

std::vector<uint8_t> SoundOrders::pack() const
{
    std::vector<uint8_t> out;
    if (!any)
        return out;
    for (auto &a : answers)
        out.insert(out.end(), { uint8_t(a.swapped), a.asked, a.given });
    for (auto &s : swaps())
        out.insert(out.end(), { s.port, s.asked, s.plays });
    return out;
}

bool SoundOrders::unpack(const uint8_t *bytes, size_t size)
{
    std::vector<SoundSwap> list;
    bool good = size == 0 || (size >= 12 && size % 3 == 0);
    for (size_t i = 12; good && i < size; i += 3)
        list.push_back({ bytes[i], bytes[i + 1], bytes[i + 2] });
    set_swaps(list);
    answers = {};
    in_frame = 0; // states are taken between frames
    for (size_t i = 0; good && size && i < 4; i++)
        answers[i] = { bytes[3 * i] != 0, bytes[3 * i + 1], bytes[3 * i + 2] };
    return good;
}

} // namespace corrupt
