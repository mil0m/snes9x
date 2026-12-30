#include "cast_probe.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace corrupt
{

SpriteSpots read_sprites(std::span<const uint8_t> oam)
{
    SpriteSpots out;
    if (oam.size() < 544)
        return out;
    for (int i = 0; i < kSprites; i++)
    {
        int high = oam[512 + size_t(i / 4)] >> (2 * (i % 4));
        out[size_t(i)] = { oam[size_t(i) * 4] - (high & 1 ? 256 : 0), oam[size_t(i) * 4 + 1], (high & 2) != 0 };
    }
    return out;
}

std::vector<CastMember> group_cast(const std::vector<Mover> &movers, const SpriteSpots &where)
{
    // The bytes that move the same sprites go together: exactly the same first, then a byte of the
    // other direction whose sprites are mostly theirs.
    std::map<std::vector<uint8_t>, CastMember> by_sprites;
    for (auto &m : movers)
    {
        auto &c = by_sprites[m.sprites];
        c.sprites = m.sprites;
        (m.down ? c.y : c.x).push_back(m);
    }
    std::vector<CastMember> out;
    for (auto &[sprites, c] : by_sprites)
    {
        for (auto *places : { &c.x, &c.y }) // what moved one way only, when nothing better did
            if (std::any_of(places->begin(), places->end(), [](const Mover &m) { return m.sure; }))
                std::erase_if(*places, [](const Mover &m) { return !m.sure; });
        out.push_back(c);
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const CastMember &a, const CastMember &b) { return a.sprites.size() > b.sprites.size(); });
    auto shared = [](const CastMember &a, const CastMember &b) {
        size_t n = 0;
        for (auto s : b.sprites)
            n += std::binary_search(a.sprites.begin(), a.sprites.end(), s);
        return n;
    };
    for (size_t i = 0; i < out.size(); i++)
        for (size_t j = i + 1; j < out.size() && (out[i].x.empty() || out[i].y.empty());)
            if (shared(out[i], out[j]) * 2 > out[i].sprites.size() &&
                ((out[i].x.empty() && !out[j].x.empty() && out[j].y.empty()) ||
                 (out[i].y.empty() && !out[j].y.empty() && out[j].x.empty())))
            {
                (out[i].x.empty() ? out[i].x : out[i].y) = out[i].x.empty() ? out[j].x : out[j].y;
                out.erase(out.begin() + long(j));
            }
            else
                j++;
    for (auto &c : out)
    {
        c.left = c.top = 1 << 20;
        c.right = c.bottom = -(1 << 20);
        for (auto s : c.sprites)
        {
            auto &p = where[s];
            c.left = std::min(c.left, p.x);
            c.top = std::min(c.top, p.y);
            c.right = std::max(c.right, p.x);
            c.bottom = std::max(c.bottom, p.y);
        }
    }
    return out;
}

bool CastProbe::start(CoreAccess &core, std::span<const uint32_t> candidates, size_t ram_size,
                      std::span<const uint8_t> rom)
{
    stop();
    if (!core.save_state_into(origin))
        return false;
    origin_rom.assign(rom.begin(), rom.end());
    std::vector<Nudge> all;
    for (int width : { 1, 2 })
        for (size_t i = 0; i < candidates.size(); i++)
        {
            uint32_t o = candidates[i];
            if (o + uint32_t(width) <= ram_size &&
                (width == 1 || (i + 1 < candidates.size() && candidates[i + 1] == o + 1))) // the game reads both
                all.push_back({ o, width, cfg.nudge, cfg.back });
        }
    // Dealt out like cards: a character's own places lie side by side, and changed together (one
    // of them may switch it off) none would show.
    piles = all.empty() ? 0 : (all.size() - 1) / std::max<size_t>(cfg.batch, 1) + 1;
    for (size_t p = 0; p < piles; p++)
    {
        size_t from = nudges.size();
        for (size_t i = p; i < all.size(); i += piles)
            nudges.push_back(all[i]);
        left.push_back({ from, nudges.size() - from });
    }
    started = true;
    return true;
}

void CastProbe::stop()
{
    movers.clear(), cast.clear(), nudges.clear(), left.clear(), origin.clear(), origin_rom.clear();
    started = have_still = second_round = false;
    played = 0;
    piles = 0;
}

double CastProbe::done() const
{
    if (!started || !piles)
        return 1;
    return std::clamp(1 - double(left.size()) / double(piles), 0.0, 1.0);
}

// The sprites that moved by exactly `by` along one direction, if nothing else did anything.
Mover CastProbe::judge(const Nudge &n, const SpriteSpots &now, int by) const
{
    Mover m{ n.offset, n.width, false, false, {} };
    size_t across = 0, down = 0, others = 0;
    for (size_t i = 0; i < kSprites; i++)
    {
        auto &a = still[i], &b = now[i];
        if (!a.shown() && !b.shown())
            continue;
        int dx = b.x - a.x, dy = b.y - a.y;
        if (!dx && !dy)
            continue;
        if (dx == by && !dy)
            across++;
        else if (!dx && dy == by)
            down++;
        else
            others++;
        m.sprites.push_back(uint8_t(i));
    }
    m.down = down > 0;
    if (others || (across && down))
        m.sprites.clear();
    return m;
}

bool CastProbe::step(CoreAccess &core, std::span<uint8_t> ram, const Oam &oam, std::span<uint8_t> flags, uint32_t frames,
                     std::span<uint8_t> rom)
{
    if (!looking())
        return true;
    std::vector<uint8_t> now_state;
    if (!core.save_state_into(now_state))
        return true;
    std::vector<uint8_t> flags_before(flags.begin(), flags.end()), live_rom;
    if (!rom.empty() && rom.size() == origin_rom.size() && !std::equal(rom.begin(), rom.end(), origin_rom.begin()))
    {
        live_rom.assign(rom.begin(), rom.end());
        std::copy(origin_rom.begin(), origin_rom.end(), rom.begin());
    }
    Pads held = core.pads();
    core.begin_unseen();
    core.set_pads({});
    uint32_t until = played + frames;
    auto play = [&] {
        for (uint32_t f = 0; f < cfg.settle; f++, played++)
            core.run_unseen_frame(false);
        return read_sprites(oam());
    };
    auto try_out = [&](std::span<const Nudge> some, bool other_way) {
        core.load_state(origin);
        for (auto &n : some)
        {
            if (n.offset + uint32_t(n.width) > ram.size())
                continue;
            int by = other_way ? n.then : n.by;
            int v = ram[n.offset] + (n.width == 2 ? by * 16 : by);
            ram[n.offset] = uint8_t(v);
            if (n.width == 2)
                ram[n.offset + 1] = uint8_t(ram[n.offset + 1] + (v >> 8));
        }
        return play();
    };
    if (!have_still)
    {
        still = try_out({}, false);
        have_still = true;
    }
    // Halve what does something to the sprites until it is one place.
    while (played < until)
    {
        if (left.empty())
        {
            // Somebody against a wall can't be nudged into it: whoever has only one of their two
            // places gets another look around it, the other way first.
            if (std::exchange(second_round, true))
                break;
            std::set<std::pair<uint32_t, int>> again;
            for (auto &c : group_cast(movers, still))
                if (c.x.empty() || c.y.empty())
                    for (auto &m : c.x.empty() ? c.y : c.x)
                        for (size_t i = 0; i < nudges.size(); i++)
                            if (nudges[i].width == m.width && nudges[i].offset != m.offset &&
                                nudges[i].offset + cfg.near >= m.offset && nudges[i].offset <= m.offset + cfg.near)
                                again.insert({ nudges[i].offset, nudges[i].width });
            for (auto &m : movers)
                again.erase({ m.offset, m.width });
            for (auto [o, width] : again)
            {
                left.push_back({ nudges.size(), 1 });
                nudges.push_back({ o, width, cfg.back, cfg.nudge });
            }
            continue;
        }
        auto [from, many] = left.back();
        left.pop_back();
        std::span<const Nudge> some(nudges.data() + from, many);
        const SpriteSpots now = try_out(some, false);
        bool same = true;
        for (size_t i = 0; i < kSprites && same; i++)
            same = (!still[i].shown() && !now[i].shown()) || (still[i].x == now[i].x && still[i].y == now[i].y);
        if (same)
            continue;
        if (many > 1)
        {
            left.push_back({ from + many / 2, many - many / 2 });
            left.push_back({ from, many / 2 });
            continue;
        }
        Mover one = judge(some[0], now, some[0].by), two = judge(some[0], try_out(some, true), some[0].then);
        one.sure = !one.sprites.empty() && one.sprites == two.sprites && one.down == two.down;
        if (!one.sprites.empty() || !two.sprites.empty())
            movers.push_back(one.sprites.empty() ? std::move(two) : std::move(one));
    }
    core.load_state(now_state);
    core.end_unseen();
    core.set_pads(held);
    std::copy(flags_before.begin(), flags_before.end(), flags.begin());
    std::copy(live_rom.begin(), live_rom.end(), rom.begin());
    if (!left.empty() || !second_round)
        return false;
    std::sort(movers.begin(), movers.end(),
              [](const Mover &a, const Mover &b) { return a.width != b.width ? a.width < b.width : a.offset < b.offset; });
    cast = group_cast(movers, still);
    origin.clear(), origin_rom.clear();
    return true;
}

Picture cut_out(const Picture &screen, const SpriteSpots &where, const std::vector<uint8_t> &sprites, const std::array<int, 4> &sizes)
{
    Picture out;
    if (screen.empty() || sprites.empty())
        return out;
    int left = 1 << 20, top = 1 << 20, right = -(1 << 20), bottom = -(1 << 20);
    for (auto i : sprites)
    {
        auto &s = where[i];
        left = std::min(left, s.x), top = std::min(top, s.y);
        right = std::max(right, s.x + sizes[s.large ? 2 : 0]), bottom = std::max(bottom, s.y + sizes[s.large ? 3 : 1]);
    }
    // A hi-res or interlaced picture has each pixel twice.
    int wide = screen.w >= 512 ? 2 : 1, high = screen.h >= 400 ? 2 : 1;
    left = std::max(left, 0) * wide, top = std::max(top + 1, 0) * high; // drawn a line below where the table says
    right = std::min(right * wide, int(screen.w)), bottom = std::min((bottom + 1) * high, int(screen.h));
    if (left >= right || top >= bottom)
        return out;
    out.w = uint16_t(right - left), out.h = uint16_t(bottom - top);
    for (int y = top; y < bottom; y++)
        out.rgb.insert(out.rgb.end(), screen.at(left, y), screen.at(left, y) + size_t(out.w) * 3);
    return out;
}

} // namespace corrupt
