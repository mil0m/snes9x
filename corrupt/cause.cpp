#include "cause.h"
#include "safe_json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>

namespace corrupt
{

std::vector<CauseUnit> cause_units(const Moment &m)
{
    struct Seen
    {
        bool from_start = false;
        uint32_t frame = 0;
        size_t writes = 0;
    };
    std::map<std::pair<Target, uint32_t>, Seen> bytes;
    for (auto &[o, v] : m.rom)
        bytes[{ Target::ROM, o }].from_start = true;
    for (size_t f = 0; f < m.frames.size(); f++)
        for (auto *list : { &m.frames[f].before, &m.frames[f].during })
            for (auto &w : *list)
            {
                auto [it, fresh] = bytes.try_emplace({ w.target, w.offset });
                if (fresh)
                    it->second.frame = uint32_t(f);
                it->second.writes++;
            }
    std::vector<CauseUnit> units;
    for (auto &[at, s] : bytes)
    {
        auto [t, o] = at;
        if (!units.empty())
        {
            auto &u = units.back();
            if (u.target == t && u.offset + u.length == o && u.from_start == s.from_start && u.frame == s.frame)
            {
                u.length++;
                u.writes += s.writes;
                continue;
            }
        }
        units.push_back({ t, o, 1, s.from_start, s.frame, s.writes });
    }
    return units;
}

Moment only_units(const Moment &m, const std::vector<CauseUnit> &units)
{
    std::vector<CauseUnit> sorted = units;
    std::sort(sorted.begin(), sorted.end(), [](auto &a, auto &b) { return std::pair(a.target, a.offset) < std::pair(b.target, b.offset); });
    auto in = [&](Target t, uint32_t o) {
        auto it = std::upper_bound(sorted.begin(), sorted.end(), std::pair(t, o),
                                   [](const std::pair<Target, uint32_t> &p, const CauseUnit &u) { return p < std::pair(u.target, u.offset); });
        return it != sorted.begin() && (--it)->target == t && o - it->offset < it->length;
    };
    Moment out = m;
    std::erase_if(out.rom, [&](auto &b) { return !in(Target::ROM, b.first); });
    auto keep = [&](std::vector<MomentWrite> &ws) { std::erase_if(ws, [&](auto &w) { return !in(w.target, w.offset); }); };
    for (auto &f : out.frames)
    {
        keep(f.before);
        keep(f.during);
    }
    keep(out.after);
    return out;
}

Reduced reduce(size_t n, const std::function<bool(const std::vector<size_t> &)> &holds, int budget, const std::function<bool()> &stop)
{
    Reduced r;
    r.left.resize(n);
    std::iota(r.left.begin(), r.left.end(), size_t(0));
    size_t parts = 2;
    auto ask = [&](const std::vector<size_t> &set) {
        r.asked++;
        return holds(set);
    };
    while (r.left.size() > 1)
    {
        parts = std::min(parts, r.left.size());
        bool smaller = false;
        auto cut = [&](size_t p) { return r.left.size() * p / parts; };
        for (int without = 0; without < (parts > 2 ? 2 : 1) && !smaller; without++) // one part alone, then all but one
            for (size_t p = 0; p < parts && !smaller; p++)
            {
                if (r.asked >= budget || (stop && stop()))
                    return r;
                auto a = r.left.begin() + std::ptrdiff_t(cut(p)), b = r.left.begin() + std::ptrdiff_t(cut(p + 1));
                std::vector<size_t> set;
                if (without)
                {
                    set.assign(r.left.begin(), a);
                    set.insert(set.end(), b, r.left.end());
                }
                else
                    set.assign(a, b);
                if (ask(set))
                {
                    r.left = std::move(set);
                    parts = without ? std::max<size_t>(parts - 1, 2) : 2;
                    smaller = true;
                }
            }
        if (!smaller)
        {
            if (parts >= r.left.size())
                break;
            parts *= 2;
        }
    }
    r.finished = true;
    return r;
}

CauseReport find_cause(const Moment &m, MomentPlayer &player, CoreAccess &core, MemoryAccess &mem,
                       std::span<const uint8_t> clean, const CauseOptions &options)
{
    CauseReport out;
    const size_t n = m.frames.size();
    const size_t from = n > options.end_frames ? n - options.end_frames : 0;
    auto play = [&](const Moment &part) {
        out.runs++;
        std::vector<Picture> end;
        core.begin_unseen();
        if (player.start(part, core, mem, clean))
            for (size_t f = 0; player.before_frame(core, mem); f++)
            {
                core.run_unseen_frame(f >= from);
                if (f >= from && (n - 1 - f) % 12 == 0)
                {
                    Picture p;
                    core.picture(p, false);
                    end.push_back(std::move(p));
                }
            }
        player.stop();
        core.end_unseen();
        return end;
    };
    auto apart = [](const std::vector<Picture> &a, const std::vector<Picture> &b) {
        if (a.empty() || a.size() != b.size())
            return 1.0;
        double sum = 0;
        for (size_t i = 0; i < a.size(); i++)
            sum += differing_share(a[i], b[i]);
        return sum / double(a.size());
    };

    auto units = cause_units(m);
    out.units = units.size();
    for (auto &f : options.flags)
        f &= uint8_t(~codeflag::Touched);
    auto all = play(m);
    out.played = !all.empty();
    if (!out.played)
        return out;
    std::vector<CauseUnit> used;
    for (auto &u : units)
    {
        bool touched = u.target != Target::ROM || options.flags.empty();
        for (uint32_t i = 0; i < u.length && !touched; i++)
            touched = u.offset + i < options.flags.size() && (options.flags[u.offset + i] & codeflag::Touched);
        if (touched)
            used.push_back(u);
    }
    out.effect = apart(play(only_units(m, {})), all);
    if (out.effect < options.nothing)
    {
        out.used = used.size();
        out.finished = true;
        return out;
    }
    double far = 1; // the last answer's distance; the cause's once it's found
    auto holds = [&](const std::vector<CauseUnit> &some) {
        double d = apart(play(only_units(m, some)), all);
        if (d > options.same * out.effect)
            return false;
        far = d;
        return true;
    };
    // What the game never ran or read can't have done it. Checked, not assumed: the tracer doesn't
    // see everything (a copy by DMA, a landing).
    if (used.size() < units.size() && !holds(used))
        used = units;
    out.used = used.size();
    if (used.size() == units.size())
        far = 0;
    auto pick = [&](const std::vector<size_t> &some) {
        std::vector<CauseUnit> set;
        for (size_t i : some)
            set.push_back(used[i]);
        return set;
    };
    size_t left = used.size();
    auto r = reduce(
        used.size(),
        [&](const std::vector<size_t> &some) {
            bool ok = holds(pick(some));
            if (ok)
                left = some.size();
            if (options.progress)
                options.progress(out.runs, left);
            return ok;
        },
        options.budget, options.stop);
    out.cause = pick(r.left);
    out.finished = r.finished;
    out.off = far;
    return out;
}

namespace
{
// Every byte of a unit as the moment leaves it.
std::vector<uint8_t> last_values(const CauseUnit &u, const Moment &m)
{
    std::vector<uint8_t> v(u.length, 0);
    auto put = [&](Target t, uint32_t o, uint8_t value) {
        if (t == u.target && o >= u.offset && o - u.offset < u.length)
            v[o - u.offset] = value;
    };
    for (auto &[o, value] : m.rom)
        put(Target::ROM, o, value);
    for (auto &f : m.frames)
        for (auto *list : { &f.before, &f.during })
            for (auto &w : *list)
                put(w.target, w.offset, w.value);
    for (auto &w : m.after)
        put(w.target, w.offset, w.value);
    return v;
}

std::string address_text(uint32_t cpu)
{
    char b[16];
    snprintf(b, sizeof b, "$%02X:%04X", unsigned(cpu >> 16) & 0xFF, unsigned(cpu & 0xFFFF));
    return b;
}

std::string bytes_text(std::span<const uint8_t> v)
{
    std::string s;
    char b[8];
    for (size_t i = 0; i < v.size() && i < 8; i++)
    {
        snprintf(b, sizeof b, i ? " $%02X" : "$%02X", v[i]);
        s += b;
    }
    return v.size() > 8 ? s + "\u2026" : s;
}
} // namespace

std::vector<CauseLine> cause_lines(const std::vector<CauseUnit> &units, const Moment &m, std::span<const uint8_t> clean,
                                   std::span<const uint8_t> flags, const RomAddresses &where, const FunctionBodies &bodies)
{
    // The ROM as the cause leaves it, to read a changed instruction back.
    std::vector<uint8_t> changed(clean.begin(), clean.end());
    for (auto &u : units)
        if (u.target == Target::ROM && size_t(u.offset) + u.length <= changed.size())
            std::ranges::copy(last_values(u, m), changed.begin() + std::ptrdiff_t(u.offset));
    std::vector<CauseLine> out;
    for (auto &u : units)
    {
        CauseLine l;
        auto now = last_values(u, m);
        if (u.target == Target::ROM && size_t(u.offset) + u.length <= clean.size())
        {
            uint32_t at = u.offset;
            auto was = instruction_at(clean, flags, u.offset, where);
            if (was)
            {
                at = was->start;
                auto is = instruction_at(changed, flags, was->start, where);
                l.change = was->text + " became " + (is ? is->text : bytes_text(now));
            }
            else
                l.change = "data: " + bytes_text(clean.subspan(u.offset, u.length)) + " became " + bytes_text(now);
            auto cpu = where.cpu_address(at);
            l.where = cpu ? address_text(*cpu) : hex_address(at, Target::ROM);
            for (auto &[entry, body] : bodies)
                if (std::any_of(body.code.begin(), body.code.end(), [&](auto &c) { return c.at == at; }))
                {
                    if (auto f = where.cpu_address(entry); f && entry != at)
                        l.where += ", in the function at " + address_text(*f);
                    break;
                }
        }
        else
        {
            l.where = std::string(target_name(u.target)) + " " + hex_address(u.offset, u.target);
            l.change = (u.length > 1 ? std::to_string(u.length) + " bytes, " : "") + "last set to " + bytes_text(now) +
                       (u.writes > u.length ? ", written " + std::to_string(u.writes / u.length) + " times" : "");
        }
        char t[32];
        snprintf(t, sizeof t, "%.1f s in", u.frame / 60.0);
        l.when = u.from_start ? "from the start" : t;
        out.push_back(std::move(l));
    }
    return out;
}

std::optional<Recipe> cause_recipe(const std::vector<CauseUnit> &units, const Moment &m)
{
    if (units.empty() || std::any_of(units.begin(), units.end(), [](auto &u) { return u.target != Target::ROM; }))
        return std::nullopt;
    Recipe r;
    r.game = m.game;
    r.name = m.name + ": what did it";
    r.reset_at_start = false; // it starts from the moment, or from where the player is
    for (auto &u : units)
    {
        auto v = last_values(u, m);
        std::vector<std::pair<uint32_t, uint8_t>> bytes;
        for (uint32_t i = 0; i < u.length; i++)
            bytes.emplace_back(u.offset + i, v[i]);
        add_patch_bytes(r.patches, Target::ROM, bytes);
    }
    return r;
}

std::string CauseAnswer::text() const
{
    char b[160];
    if (!report.played)
        return "The moment couldn't be played.";
    if (lines.empty())
        return "Nothing to explain: the moment ends looking the same without what was changed while it ran.";
    if (lines.size() > 20)
        return "No single change did it: many small ones add up. The look is still there with " + std::to_string(lines.size()) +
               " of the " + std::to_string(report.units) + ".";
    std::string s = lines.size() == 1 ? "One change did it" : std::to_string(lines.size()) + " changes did it together";
    s += ", of " + std::to_string(report.units) + ".";
    if (!report.finished)
        s += " There was no time to narrow it down further.";
    double like = report.effect > 0 ? std::clamp(1 - report.off / report.effect, 0.0, 1.0) : 1;
    if (like >= 0.995)
        s += " With only that, the moment ends exactly as it did.";
    else
    {
        snprintf(b, sizeof b, " With only that, the moment ends %d%% like it did.", int(std::lround(100 * like)));
        s += b;
    }
    return s;
}

std::string encode_cause(const CauseAnswer &a)
{
    nlohmann::ordered_json j;
    j["version"] = 1;
    j["played"] = a.report.played;
    j["effect"] = a.report.effect;
    j["off"] = a.report.off;
    j["changes"] = a.report.units;
    j["used"] = a.report.used;
    j["runs"] = a.report.runs;
    j["finished"] = a.report.finished;
    j["moment"] = a.moment_file;
    j["recipe"] = a.recipe_file;
    auto &list = j["cause"] = nlohmann::ordered_json::array();
    for (auto &l : a.lines)
        list.push_back({ { "where", l.where }, { "change", l.change }, { "when", l.when } });
    return j.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
}

std::optional<CauseAnswer> decode_cause(const std::string &json, std::string &error)
{
    auto j = parse_json(json);
    if (j.is_discarded() || !j.is_object() || json_number(j, "version") != 1 || !j.contains("cause") || !j["cause"].is_array())
    {
        error = "not an answer to what did that";
        return std::nullopt;
    }
    auto count = [&](const char *key) { return size_t(std::clamp(json_number(j, key), 0.0, 1e9)); };
    CauseAnswer a;
    a.report.played = json_bool(j, "played");
    a.report.effect = json_number(j, "effect");
    a.report.off = json_number(j, "off");
    a.report.units = count("changes");
    a.report.used = count("used");
    a.report.runs = int(count("runs"));
    a.report.finished = json_bool(j, "finished");
    a.moment_file = json_text(j, "moment");
    a.recipe_file = json_text(j, "recipe");
    for (auto &l : j["cause"])
        if (l.is_object())
            a.lines.push_back({ json_text(l, "where"), json_text(l, "change"), json_text(l, "when") });
    return a;
}

} // namespace corrupt
