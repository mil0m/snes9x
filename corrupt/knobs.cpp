#include "knobs.h"
#include "safe_json.h"

#include <algorithm>
#include <map>
#include <cmath>
#include <cstdlib>

namespace corrupt
{

namespace
{
constexpr size_t kMoves = size_t(kSprites) * 2 + 8; // in a frame: what Shift::by has of it
// From one scroll to the other, the short way round.
int scrolled(uint16_t a, uint16_t b)
{
    int d = (b - a) & 1023;
    return d >= 512 ? d - 1024 : d;
}
} // namespace

SpriteFrame sprite_frame(std::span<const uint8_t> oam, const std::array<uint16_t, 8> &scroll)
{
    SpriteFrame out;
    out.scroll = scroll;
    out.spots = read_sprites(oam);
    for (size_t i = 0; i < size_t(kSprites) && oam.size() >= 544; i++)
        out.looks[i] = uint16_t(oam[i * 4 + 2] | (oam[i * 4 + 3] & 1) << 8);
    return out;
}

bool differ(const SpriteFrame &a, const SpriteFrame &b)
{
    for (size_t i = 0; i < size_t(kSprites); i++)
    {
        auto &x = a.spots[i], &y = b.spots[i];
        if (x.shown() != y.shown() || (x.shown() && (x.x != y.x || x.y != y.y || a.looks[i] != b.looks[i])))
            return true;
    }
    return a.scroll != b.scroll;
}

size_t first_difference(const SpriteRun &a, const SpriteRun &b)
{
    size_t n = std::min(a.size(), b.size());
    for (size_t f = 0; f < n; f++)
        if (differ(a[f], b[f]))
            return f;
    return n;
}

size_t furthest_apart(const SpriteRun &a, const SpriteRun &b, size_t from)
{
    size_t best = from, to = std::min({ from + kKnobFrames, a.size(), b.size() });
    double most = -1;
    for (size_t f = from; f < to; f++)
    {
        double far = 0;
        for (size_t i = 0; i < size_t(kSprites); i++)
            if (auto &x = a[f].spots[i], &y = b[f].spots[i]; x.shown() && y.shown())
                far += std::min(64, std::abs(x.x - y.x) + std::abs(x.y - y.y));
        for (size_t i = 0; i < 8; i++)
            far += 4 * std::abs(scrolled(a[f].scroll[i], b[f].scroll[i]));
        if (far > most)
            most = far, best = f;
    }
    return best;
}

Shift shift_between(const SpriteRun &base, const SpriteRun &run, size_t from, size_t frames)
{
    Shift out;
    size_t to = std::min({ from + frames, base.size(), run.size() }), shown = 0, same = 0, moved = 0;
    for (size_t f = from; f < to; f++)
    {
        for (size_t i = 0; i < size_t(kSprites); i++)
        {
            float dx = 0, dy = 0;
            auto &a = base[f].spots[i], &b = run[f].spots[i];
            shown += a.shown() || b.shown();
            if (a.shown() && b.shown())
            {
                same += base[f].looks[i] == run[f].looks[i];
                // Also when it looks different: who walks faster is at another step. Further than that in so short a time it isn't the same one.
                if (std::abs(b.x - a.x) <= 64 && std::abs(b.y - a.y) <= 64)
                    dx = float(b.x - a.x), dy = float(b.y - a.y);
            }
            if (dx || dy)
                moved++, out.pixels += std::hypot(dx, dy);
            out.by.push_back(dx), out.by.push_back(dy);
        }
        for (size_t i = 0; i < 8; i++)
        {
            int d = scrolled(base[f].scroll[i], run[f].scroll[i]);
            if (d)
                moved++, out.pixels += std::abs(d);
            out.by.push_back(float(d) * 4); // a background is most of what you see: it counts as a handful of sprites
        }
    }
    out.intact = shown ? double(same) / double(shown) : 1;
    out.pixels = moved ? out.pixels / double(moved) : 0;
    return out;
}

namespace
{
double dot(const Shift &a, const Shift &b)
{
    double sum = 0;
    for (size_t i = 0; i < std::min(a.by.size(), b.by.size()); i++)
        sum += double(a.by[i]) * double(b.by[i]);
    return sum;
}
// How far things get, against how far they are as it begins: a place is there at once, a speed adds up.
double growth(const Shift &a)
{
    const size_t one = kMoves;
    double begins = 0, most = 0;
    int counted = 0;
    for (size_t f = 0; f * one < a.by.size(); f++)
    {
        double far = 0;
        for (size_t i = f * one; i < (f + 1) * one; i++)
            far = std::max(far, double(std::abs(a.by[i])));
        if (far > 0 && counted < 3)
            begins += far, counted++;
        most = std::max(most, far);
    }
    return counted ? most * counted / begins : 0;
}
double cosine(const Shift &a, const Shift &b)
{
    double n = std::sqrt(dot(a, a) * dot(b, b));
    return n > 0 ? dot(a, b) / n : 0;
}
} // namespace

KnobMeasure measure_knob(const SpriteRun &base, const SpriteRun &less, const SpriteRun &more, const SpriteRun &much_less,
                         const SpriteRun &much_more, size_t frames)
{
    KnobMeasure m;
    m.onset = std::min({ first_difference(base, less), first_difference(base, more), first_difference(base, much_less),
                         first_difference(base, much_more) });
    if (m.onset >= base.size())
        return m;
    auto at = [&](const SpriteRun &r) { return shift_between(base, r, m.onset, frames); };
    auto l = at(less), u = at(more), ll = at(much_less), uu = at(much_more);
    m.opposite = -cosine(l, u);
    m.onward = (cosine(l, ll) + cosine(u, uu)) / 2;
    m.up_onward = cosine(u, uu);
    m.up_further = dot(u, u) > 0 ? std::sqrt(dot(uu, uu) / dot(u, u)) : 0;
    double small = std::sqrt(dot(l, l)) + std::sqrt(dot(u, u)), large = std::sqrt(dot(ll, ll)) + std::sqrt(dot(uu, uu));
    m.further = small > 0 ? large / small : 0;
    m.intact = std::min({ l.intact, u.intact, ll.intact, uu.intact });
    m.grows = std::min({ growth(ll), growth(uu), 99.0 });
    m.pixels = (l.pixels + u.pixels) / 2;
    return m;
}

double KnobMeasure::score() const
{
    if (opposite <= 0 || onward <= 0 || further < 1.2)
        return 0;
    return std::cbrt(opposite * onward * intact);
}

int signed_value(uint32_t value, int width)
{
    if (width == 2)
        return int16_t(uint16_t(value));
    value &= 0xFF;
    return value >= 0xC0 ? int(value) - 256 : int(value); // $F8 is a small step back, $80 more often 128 than -128
}

uint32_t turned(uint32_t value, int width, int steps)
{
    int v = signed_value(value, width), step = std::max(1, std::abs(v) / 4);
    int most = width == 2 ? 0x7FFF : v > 0x7F ? 0xFF : 0x7F, least = width == 2 ? -0x8000 : -0x80;
    int far = std::abs(v) + steps * step;
    return uint32_t(std::clamp(v < 0 ? -far : far, least, most)) & (width == 2 ? 0xFFFF : 0xFF);
}

Change turned_change(const Knob &k, int steps, std::span<const uint8_t> was)
{
    Change c;
    uint32_t value = turned(k.value, k.width, steps);
    c.at = k.data ? k.at : k.at - 1; // a number in the code: from its instruction on, as Change It has it
    c.function = k.data ? k.at : k.function;
    c.kind = k.data ? ChangeKind::Data : ChangeKind::Number;
    c.was.assign(was.begin(), was.end());
    if (!k.data && !was.empty())
        c.value.push_back(was[0]);
    for (int i = 0; i < k.width; i++)
        c.value.push_back(uint8_t(value >> (8 * i)));
    return c;
}

void fill_in(std::vector<Knob> &together, const std::function<uint32_t(uint32_t at, int width)> &read)
{
    if (together.size() < 2 || std::abs(signed_value(together[0].value, together[0].width)) < 8) // small ones are everywhere
        return;
    auto by_place = [](const Knob &a, const Knob &b) { return a.at < b.at; };
    std::sort(together.begin(), together.end(), by_place);
    std::vector<Knob> more;
    for (size_t i = 0; i + 1 < together.size(); i++)
        for (uint32_t at = together[i].at + 2; at < together[i + 1].at; at += 2)
        {
            Knob k = together[i];
            k.at = at, k.value = read(at, k.width), k.picture.clear(), k.where.clear();
            if (std::abs(signed_value(k.value, k.width)) == std::abs(signed_value(together[i].value, k.width)))
                more.push_back(std::move(k));
        }
    together.insert(together.end(), more.begin(), more.end());
    std::sort(together.begin(), together.end(), by_place);
}

bool turn_together(const Knob &a, const Knob &b)
{
    return a.data && b.data && a.speed == b.speed && a.width == b.width && a.value &&
           std::abs(signed_value(a.value, a.width)) == std::abs(signed_value(b.value, b.width)) && (a.at > b.at ? a.at - b.at : b.at - a.at) <= 32;
}

std::vector<Turn> surprise_turns(const std::vector<bool> &speeds, size_t many, Rng &rng)
{
    std::vector<size_t> fast, rest;
    for (size_t i = 0; i < speeds.size(); i++)
        (speeds[i] ? fast : rest).push_back(i);
    auto draw = [&](std::vector<size_t> &from) {
        size_t n = size_t(rng.range(0, int64_t(from.size()) - 1));
        size_t i = from[n];
        from.erase(from.begin() + long(n));
        return i;
    };
    std::vector<Turn> turns;
    size_t most_fast = std::min(many, (fast.size() + 1) / 2);
    size_t of_fast = most_fast ? size_t(rng.range(1, int64_t(most_fast))) : 0;
    while (turns.size() < many && (of_fast || !rest.empty()))
    {
        bool speed = of_fast > 0;
        Turn t{ draw(speed ? fast : rest), 0 };
        while (!t.steps || (speed && std::abs(t.steps + 4) <= 1))
            t.steps = int(rng.range(kLeastTurn, kMostTurn));
        turns.push_back(t);
        of_fast -= speed;
    }
    return turns;
}

std::string encode_knob(const Knob &k)
{
    return nlohmann::ordered_json{ { "at", k.at }, { "width", k.width }, { "value", k.value }, { "data", k.data }, { "function", k.function },
                                   { "speed", k.speed }, { "score", k.score }, { "pixels", k.pixels }, { "where", k.where }, { "picture", k.picture }, { "name", k.name } }
        .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

namespace
{
std::optional<Knob> knob_of(const nlohmann::json &j)
{
    if (!j.is_object())
        return std::nullopt;
    Knob k;
    auto whole = [&](const char *key) { return uint32_t(std::clamp(json_number(j, key), 0.0, 4294967295.0)); };
    k.at = whole("at"), k.width = whole("width") == 2 ? 2 : 1, k.value = whole("value"), k.function = whole("function");
    k.data = json_bool(j, "data"), k.speed = json_bool(j, "speed");
    k.score = json_number(j, "score"), k.pixels = json_number(j, "pixels");
    k.where = json_text(j, "where"), k.picture = json_text(j, "picture"), k.name = json_text(j, "name").substr(0, 200);
    return k.data || k.at ? std::optional(k) : std::nullopt;
}
} // namespace

std::optional<Knob> decode_knob(const std::string &line)
{
    return knob_of(parse_json(line));
}

std::string encode_knobs(const std::vector<Knob> &knobs)
{
    std::string out = "{\"format\": \"snes9x-knobs\", \"version\": 1, \"knobs\": [";
    for (size_t i = 0; i < knobs.size(); i++)
        out += (i ? ",\n  " : "\n  ") + encode_knob(knobs[i]);
    return out + (knobs.empty() ? "]}\n" : "\n]}\n");
}

std::optional<std::vector<Knob>> decode_knobs(const std::string &file, std::string &error, size_t *unread)
{
    auto j = parse_json(file);
    if (!j.is_object() || json_text(j, "format") != "snes9x-knobs" || !j.contains("knobs") || !j["knobs"].is_array())
    {
        error = "not a knobs file";
        return std::nullopt;
    }
    if (json_number(j, "version") > 1)
    {
        error = "it's from a newer version of the app";
        return std::nullopt;
    }
    std::vector<Knob> out;
    for (auto &e : j["knobs"])
        if (auto k = out.size() < kMostKnobs ? knob_of(e) : std::nullopt)
            out.push_back(std::move(*k));
    if (unread)
        *unread = j["knobs"].size() - out.size();
    return out;
}

bool fits(const Knob &k, std::span<const uint8_t> clean)
{
    if (k.at >= clean.size() || size_t(k.width) > clean.size() - k.at || (!k.data && !k.at))
        return false;
    return k.value == uint32_t(clean[k.at] | (k.width == 2 ? clean[k.at + 1] << 8 : 0));
}

std::vector<KnownKnob> known_knobs(const GameKnobs &all)
{
    std::vector<KnownKnob> out;
    std::map<uint32_t, size_t> place;
    for (auto &k : all.mine)
        if (place.try_emplace(k.at, out.size()).second)
            out.push_back({ k, {}, true, false });
    for (auto &[who, knobs] : all.others)
        for (auto &k : knobs)
        {
            auto [at, fresh] = place.try_emplace(k.at, out.size());
            if (fresh)
            {
                out.push_back({ k, {}, false, true });
                out.back().knob.name.clear();
            }
            auto it = &out[at->second];
            it->theirs = true;
            if (!k.name.empty() && k.name != it->knob.name)
                it->others_name += (it->others_name.empty() ? "" : " · ") + k.name + " (" + who + ")";
        }
    return out;
}

KnobSteps knob_steps(uint32_t value, int width)
{
    const int64_t mask = width == 2 ? 0xFFFF : 0xFF;
    int64_t v = signed_value(value, width);
    int64_t step = std::max<int64_t>(1, std::abs(v) / 4);
    auto at = [&](int64_t x) { return uint32_t(x & mask); };
    return { at(v - step), at(v + step), at(v - 3 * step), at(v + 3 * step) };
}

} // namespace corrupt
