#include "what_if.h"

#include "function_change.h"
#include "line_tries.h"
#include "stand_in.h"

#include <algorithm>
#include <cstdlib>

namespace corrupt
{

PictureSign sign_of(const Picture &with, const Picture &without)
{
    PictureSign out;
    if (with.empty() || with.w != without.w || with.h != without.h)
        return out;
    int across = std::max(1, with.w / PictureSign::W), down = std::max(1, with.h > 256 ? 8 : 4);
    for (int cy = 0; cy < PictureSign::H; cy++)
        for (int cx = 0; cx < PictureSign::W; cx++)
        {
            int n = 0, other = 0, sum[3] = {};
            for (int y = cy * down; y < std::min<int>((cy + 1) * down, with.h); y++)
                for (int x = cx * across; x < std::min<int>((cx + 1) * across, with.w); x++)
                {
                    auto a = with.at(x, y), b = without.at(x, y);
                    other += std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) > 48;
                    for (int i = 0; i < 3; i++)
                        sum[i] += a[i];
                    n++;
                }
            if (!n || other * 4 < n)
                continue;
            uint16_t colour = 0;
            for (int i = 0; i < 3; i++)
                colour = uint16_t(colour << 3 | (sum[i] / n) >> 5);
            out.cells[size_t(cy) * PictureSign::W + size_t(cx)] = uint16_t(colour + 1);
            out.differs++;
            out.left = std::min(out.left, cx), out.right = std::max(out.right, cx);
            out.top = std::min(out.top, cy), out.bottom = std::max(out.bottom, cy);
        }
    return out;
}

bool same_spot(const PictureSign &a, const PictureSign &b)
{
    constexpr size_t kSmall = 40; // a character is about 32 blocks
    constexpr int kNear = 3;
    return a.differs <= kSmall && b.differs <= kSmall && a.left <= b.right + kNear && b.left <= a.right + kNear && a.top <= b.bottom + kNear &&
           b.top <= a.bottom + kNear;
}

double share_inside(const PictureSign &s, int left, int top, int right, int bottom)
{
    size_t in = 0;
    for (int y = 0; y < PictureSign::H; y++)
        for (int x = 0; x < PictureSign::W; x++)
            in += s.cells[size_t(y) * PictureSign::W + size_t(x)] && x * 4 + 2 >= left && x * 4 + 2 < right && y * 4 + 2 >= top && y * 4 + 2 < bottom;
    return s.differs ? double(in) / double(s.differs) : 0;
}

bool happens_at(const FunctionEffect &e, int left, int top, int right, int bottom)
{
    constexpr double kScene = 0.12; // of the picture: somebody is about 0.01, somebody big 0.05
    constexpr int kAround = 20;
    return e.kind == FunctionEffect::Shows && e.apart <= kScene &&
           share_inside(sign_of(e.with, e.without), left - kAround, top - kAround, right + kAround, bottom + kAround) >= 0.4;
}

double alike(const PictureSign &a, const PictureSign &b)
{
    size_t either = 0, same = 0;
    for (size_t i = 0; i < a.cells.size(); i++)
        if (a.cells[i] || b.cells[i])
            either++, same += a.cells[i] == b.cells[i];
    return either ? double(same) / double(either) : 1;
}

RunSign sign_of(const std::vector<Picture> &with, const std::vector<Picture> &without)
{
    RunSign out;
    for (size_t i = with.size() / 2; i < with.size() && i < without.size(); i++)
        out.push_back(sign_of(with[i], without[i]));
    return out;
}

bool looks_like(const RunSign &a, const RunSign &b, double too_alike)
{
    size_t n = std::min(a.size(), b.size()), same = 0;
    for (size_t i = 0; i < n; i++)
        same += same_spot(a[i], b[i]) || alike(a[i], b[i]) > too_alike;
    return n && same * 2 > n;
}

// The share of pixels very unlike the one before them: at most 0.24 in scenes of six games, 0.6 and more in static.
static double edges(const Picture &p)
{
    size_t n = 0, of = 0;
    for (int y = 0; y < p.h; y += 2)
        for (int x = 1; x < p.w; x++, of++)
        {
            auto a = p.at(x - 1, y), b = p.at(x, y);
            n += std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) > 120;
        }
    return of ? double(n) / double(of) : 0;
}

// The share that is as it is one, two or four tiles to the left, the best of the three: at least 0.5 when a scene is
// built of the wrong tiles, at most 0.13 in static (#142).
static double repeats(const Picture &p)
{
    double best = 0;
    for (int d : { 8, 16, 32 })
    {
        size_t n = 0, of = 0;
        for (int y = 0; y < p.h; y += 2)
            for (int x = d; x < p.w; x++, of++)
            {
                auto a = p.at(x - d, y), b = p.at(x, y);
                n += std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) <= 24;
            }
        best = std::max(best, of ? double(n) / double(of) : 0);
    }
    return best;
}

bool wrecked(const FunctionEffect &e)
{
    return e.apart >= 0.5 && wrecked(e.with, e.without);
}

bool wrecked(const Picture &with, const Picture &without)
{
    double now = edges(with), was = edges(without);
    return (now > std::max(0.35, was * 1.6) && repeats(with) < 0.45) || (now < 0.005 && was > 0.03);
}

bool ends_wrecked(const std::vector<Picture> &with, const std::vector<Picture> &without)
{
    size_t all = 0, gone = 0;
    for (size_t i = with.size() / 2; i < with.size() && i < without.size(); i++, all++)
        gone += wrecked(with[i], without[i]);
    return gone * 2 > all;
}

bool WhatIfs::take(const FunctionEffect &e)
{
    if (e.kind != FunctionEffect::Shows || e.lands || (!wrecks && wrecked(e)))
        return false;
    auto sign = sign_of(e.with, e.without);
    if (sign.differs < least || std::any_of(seen.begin(), seen.end(), [&](const PictureSign &s) { return (spots && same_spot(s, sign)) || alike(s, sign) > too_alike; }))
        return false;
    seen.push_back(sign);
    return true;
}

std::vector<uint32_t> data_bytes(std::span<const uint8_t> flags, const std::function<bool(uint32_t)> &used)
{
    std::vector<uint32_t> out;
    for (uint32_t at = 0; at < flags.size(); at++)
        if ((flags[at] & (codeflag::Data | codeflag::Code | codeflag::Dma)) == codeflag::Data && used(at))
            out.push_back(at);
    return out;
}

void WhatIfPicker::start(const Game &game)
{
    data_read.clear(), data_left.clear();
    running.clear();
    left.clear(); // what stands in best, and what is free, is another matter now
    for (auto &f : game.functions)
        if (auto body = game.bodies.find(f.entry); f.now && f.type != CallType::Mixed && body != game.bodies.end() && !body->second.code.empty())
            running.push_back(f.entry);
}

WhatIfPicker::Left &WhatIfPicker::choices(const Game &game, const Function &f)
{
    auto [it, fresh] = left.try_emplace(f.entry);
    auto &out = it->second;
    if (!fresh)
        return out;
    auto add = [&](WhatIf w) {
        auto &c = w.change;
        if (c.value != c.was && c.at + c.value.size() <= game.clean.size() && !tried.count({ c.at, c.value }) && (!game.free || game.free(c)))
            out.of[w.kind].push_back(std::move(w));
    };
    auto body = game.bodies.find(f.entry);
    if (body == game.bodies.end()) // found anew since start
        return out;
    auto options = change_options(body->second, game.clean, game.flags, game.where);
    for (auto &t : line_tries(options))
        add({ WhatIf::Line, make_change(f.entry, options[t.option], t.kind, std::move(t.bytes), game.clean) });
    std::string why;
    for (auto &s : stand_ins(f, game.functions, game.bodies, game.clean, game.flags, game.where, game.locked, rng.next_u64(), 40, why))
        add({ WhatIf::Other, std::move(s.change), s.other });
    for (auto &list : out.of)
        for (size_t i = list.size(); i > 1; i--)
            std::swap(list[i - 1], list[size_t(rng.range(0, int64_t(i) - 1))]);
    return out;
}

std::optional<WhatIf> WhatIfPicker::next(const Game &game)
{
    bool data = !data_left.empty() && double(rng.range(0, 999)) < data_share * 1000;
    auto out = data ? next_data(game) : next_code(game);
    return out ? out : data ? next_code(game) : next_data(game);
}

// What one of the bytes read close by holds, or anything.
std::optional<WhatIf> WhatIfPicker::next_data(const Game &game)
{
    while (!data_left.empty())
    {
        size_t i = size_t(rng.range(0, int64_t(data_left.size()) - 1));
        uint32_t at = data_left[i];
        data_left[i] = data_left.back();
        data_left.pop_back();
        if (at >= game.clean.size() || game.locked.is_hot(Target::ROM, at))
            continue;
        uint8_t was = game.clean[at], value = uint8_t(rng.range(0, 255));
        if (rng.range(0, 1))
        {
            auto here = std::lower_bound(data_read.begin(), data_read.end(), at) - data_read.begin();
            uint32_t near = data_read[size_t(std::clamp<int64_t>(here + rng.range(-16, 16), 0, int64_t(data_read.size()) - 1))];
            if (near < game.clean.size() && game.clean[near] != was)
                value = game.clean[near];
        }
        if (value == was)
            value ^= 1;
        WhatIf idea{ WhatIf::Data, {} };
        idea.change = { .function = at, .at = at, .kind = ChangeKind::Data, .value = { value }, .was = { was } };
        if ((game.free && !game.free(idea.change)) || !tried.insert({ at, { value } }).second)
            continue;
        return idea;
    }
    return std::nullopt;
}

std::optional<WhatIf> WhatIfPicker::next_code(const Game &game)
{
    std::vector<uint32_t> known; // the hot ones that run now
    for (uint32_t e : running)
        if (hot.count(e))
            known.push_back(e);
    while (!running.empty())
    {
        bool back = !known.empty() && double(rng.range(0, 999)) < again * 1000;
        auto &from = back ? known : running;
        size_t i = size_t(rng.range(0, int64_t(from.size()) - 1));
        uint32_t entry = from[i];
        auto f = std::find_if(game.functions.begin(), game.functions.end(), [&](const Function &g) { return g.entry == entry; });
        Left *l = f == game.functions.end() ? nullptr : &choices(game, *f);
        if (!l || l->empty())
        {
            std::erase(running, entry);
            std::erase(known, entry);
            continue;
        }
        size_t kind = size_t(rng.range(0, 1));
        if (l->of[kind].empty())
            kind = 1 - kind;
        auto idea = std::move(l->of[kind].back());
        l->of[kind].pop_back();
        if (!tried.insert({ idea.change.at, idea.change.value }).second)
            continue;
        return idea;
    }
    return std::nullopt;
}

} // namespace corrupt
