#include "sound_orders.h"

#include <algorithm>

namespace corrupt
{

std::vector<SoundSwap> tidy_swaps(std::vector<SoundSwap> swaps)
{
    std::stable_sort(swaps.begin(), swaps.end(), [](auto &a, auto &b) { return std::pair(a.port, a.asked) < std::pair(b.port, b.asked); });
    std::vector<SoundSwap> out;
    for (auto &s : swaps)
    {
        if (!out.empty() && out.back().port == s.port && out.back().asked == s.asked)
            out.pop_back();
        out.push_back(s);
    }
    std::erase_if(out, [](auto &s) { return s.port > 3 || !s.asked || !s.plays || s.asked == s.plays; });
    return out;
}

void SoundOrders::forget()
{
    *this = {};
}

void SoundOrders::begin_frame()
{
    now.clear();
    writes = 0;
    news = false;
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
        if (!was_moving)
            for (auto *said : { &before, &now })
                for (auto [port, byte] : *said)
                    ports[port].transfer[byte] = true;
    }
    else if (!was_moving) // the frame it ends in has its last data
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
    // Some games send only a little of it each frame: it goes on until one without anything new.
    slow = writes > kTransfer ? 0 : slow + 1;
    was_moving = writes > kTransfer || (was_moving && news && (slow < kSlow || counting()));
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
    // An answer still open stays: the game may be waiting for its own number.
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

bool SoundOrders::counting() const
{
    return std::any_of(moving.run.begin(), moving.run.end(), [](int n) { return n >= kCounting; });
}

uint8_t SoundOrders::write(int port, uint8_t byte, uint32_t at)
{
    port &= 3;
    if (learning && ++writes <= kTransfer)
        now.push_back({ uint8_t(port), byte });
    size_t p = size_t(port);
    if (at != moving.frame)
    {
        moving.slow = moving.in_frame > kTransfer ? uint8_t(0) : uint8_t(std::min(moving.slow + 1, 255));
        moving.going_on = (moving.in_frame > kTransfer || (moving.going_on && moving.news && moving.slow < kSlow)) && at == moving.frame + 1;
        moving.in_frame = 0;
        moving.news = false;
        if (at != moving.frame + 1) // a frame without a word: nobody was in the middle of anything
            moving.run = {};
        for (size_t q = 0; q < 4; q++) // nor on a port nobody wrote in that frame
            if (!(moving.wrote >> q & 1))
                moving.run[q] = 0;
        moving.wrote = 0;
    }
    moving.wrote |= uint8_t(1 << p);
    moving.frame = at;
    moving.in_frame++;
    moving.run[p] = byte == uint8_t(moving.last[p] + 1) ? uint8_t(std::min(moving.run[p] + 1, 255)) : uint8_t(0);
    if (byte != moving.last[p])
        moving.news = news = true;
    moving.last[p] = byte;
    bool transfer = moving.in_frame > kTransfer || moving.going_on || counting();
    uint8_t other = any && !transfer ? plays[p][byte] : 0;
    answers[p] = other ? Answer{ true, byte, other } : Answer{};
    return other ? other : byte;
}

uint8_t SoundOrders::read(int port, uint8_t byte) const
{
    // The chip often says a number back to show that it heard, and the game waits for its own.
    auto &a = answers[size_t(port & 3)];
    return a.swapped && a.given == byte ? a.asked : byte;
}

// Three bytes each: the four answers, where a transfer is (first bytes 0x80 and up, which older ones don't have), the swaps.
std::vector<uint8_t> SoundOrders::pack(uint32_t at) const
{
    std::vector<uint8_t> out;
    if (!any && std::none_of(answers.begin(), answers.end(), [](auto &a) { return a.swapped; }))
        return out;
    for (auto &a : answers)
        out.insert(out.end(), { uint8_t(a.swapped), a.asked, a.given });
    out.insert(out.end(), { uint8_t(0x80 + std::min<uint32_t>(at - moving.frame, 2)), uint8_t(std::min(moving.in_frame, 255)), uint8_t(moving.going_on | moving.news << 1) });
    out.insert(out.end(), { 0x94, moving.wrote, moving.slow });
    for (size_t p = 0; p < 4; p++)
        out.insert(out.end(), { uint8_t(0x90 + p), moving.last[p], moving.run[p] });
    for (auto &s : swaps())
        out.insert(out.end(), { s.port, s.asked, s.plays });
    return out;
}

bool SoundOrders::unpack(const uint8_t *bytes, size_t size, uint32_t at)
{
    std::vector<SoundSwap> list;
    bool good = size == 0 || (size >= 12 && size % 3 == 0);
    moving = {};
    for (size_t i = 12; good && i < size; i += 3)
        if (uint8_t what = bytes[i]; what >= 0x90 && what < 0x94)
            moving.last[what & 3] = bytes[i + 1], moving.run[what & 3] = bytes[i + 2];
        else if (what == 0x94)
            moving.wrote = bytes[i + 1], moving.slow = bytes[i + 2];
        else if (what >= 0x80)
            moving.frame = at - (what & 3), moving.in_frame = bytes[i + 1], moving.going_on = bytes[i + 2] & 1, moving.news = bytes[i + 2] & 2;
        else
            list.push_back({ what, bytes[i + 1], bytes[i + 2] });
    set_swaps(list);
    answers = {};
    for (size_t i = 0; good && size && i < 4; i++)
        answers[i] = { bytes[3 * i] != 0, bytes[3 * i + 1], bytes[3 * i + 2] };
    return good;
}

} // namespace corrupt
