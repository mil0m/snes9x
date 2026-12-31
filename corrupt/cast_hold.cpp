#include "cast_hold.h"

#include <algorithm>
#include <cmath>

namespace corrupt
{

const Mover *best_place(const std::vector<Mover> &places)
{
    auto it = std::find_if(places.begin(), places.end(), [](const Mover &m) { return m.sure; });
    return it != places.end() ? &*it : places.empty() ? nullptr : &places.front();
}

namespace
{
std::optional<uint32_t> read_place(const Mover *m, std::span<const uint8_t> ram)
{
    if (!m || m->offset + size_t(m->width) > ram.size())
        return std::nullopt;
    return ram[m->offset] | (m->width == 2 ? uint32_t(ram[m->offset + 1]) << 8 : 0);
}
} // namespace

CastPosition position_of(const CastMember &who, std::span<const uint8_t> ram)
{
    return { read_place(best_place(who.x), ram), read_place(best_place(who.y), ram) };
}

std::vector<HeldPlace> take_hold(const CastMember &who, std::span<const uint8_t> ram)
{
    constexpr size_t kMost = 4; // of each direction: more are copies made for drawing
    std::vector<HeldPlace> out;
    for (auto *places : { &who.x, &who.y })
    {
        auto best = best_place(*places);
        size_t before = out.size();
        auto take = [&](const Mover &m) {
            bool over = std::any_of(out.begin(), out.end(), [&](const HeldPlace &h) { return m.offset < h.offset + uint32_t(h.width) && h.offset < m.offset + uint32_t(m.width); });
            if (auto v = read_place(&m, ram); v && !over && m.width == best->width && out.size() < before + kMost)
                out.push_back({ m.offset, m.width, places == &who.y, *v });
        };
        if (best)
            take(*best);
        for (auto &m : *places)
            take(m);
    }
    return out;
}

std::vector<std::pair<uint32_t, uint8_t>> moved_bytes(const std::vector<HeldPlace> &from, double dx, double dy)
{
    std::vector<std::pair<uint32_t, uint8_t>> out;
    for (auto &h : from)
    {
        bool fine = h.width == 2; // sixteenths of a pixel
        auto v = uint32_t(std::clamp<long>(long(h.value) + std::lround((h.down ? dy : dx) * (fine ? 16 : 1)), 0, fine ? 0xFFFF : 0xFF));
        out.push_back({ h.offset, uint8_t(v) });
        if (fine)
            out.push_back({ h.offset + 1, uint8_t(v >> 8) });
    }
    return out;
}

CastSpot spot_of(const CastMember &who, const CastPosition &looked, const CastPosition &now, const std::array<uint16_t, 8> &scroll_then,
                 const std::array<uint16_t, 8> &scroll_now, const SpriteSpots &sprites)
{
    auto went = [](const std::vector<Mover> &places, const std::optional<uint32_t> &a, const std::optional<uint32_t> &b) {
        auto m = best_place(places);
        return !m || !a || !b ? 0.0 : (double(*b) - double(*a)) / (m->width == 2 ? 16 : 1);
    };
    double dx = went(who.x, looked.x, now.x), dy = went(who.y, looked.y, now.y);
    CastSpot best;
    size_t most = 0;
    // No camera first; then each background's.
    for (int bg = -1; bg < 4; bg++)
    {
        double cx = 0, cy = 0;
        if (bg >= 0) // scrolls go round at 1024
        {
            auto turn = [&](int i) { return double(((int(scroll_now[size_t(i)]) - int(scroll_then[size_t(i)])) % 1024 + 1536) % 1024 - 512); };
            cx = turn(bg * 2), cy = turn(bg * 2 + 1);
        }
        CastSpot s{ who.left + dx - cx, who.top + dy - cy, who.right + dx - cx, who.bottom + dy - cy, false };
        size_t there = 0;
        for (auto &sp : sprites)
            there += sp.shown() && sp.x >= s.left - 3 && sp.y >= s.top - 3 && sp.x <= s.right + 3 && sp.y <= s.bottom + 3;
        if (bg < 0 || there > most)
            best = s, best.shown = there > 0, most = there;
    }
    return best;
}

bool Flight::over() const
{
    return std::hypot(vx, vy) < 0.3;
}

void Flight::next()
{
    vx *= 0.93, vy *= 0.93;
}

} // namespace corrupt
