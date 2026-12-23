#include "state_vars.h"
#include "safe_json.h"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <set>
#include <tuple>

namespace corrupt
{

using nlohmann::json;

namespace
{

struct Pair
{
    uint16_t value = 0;
    uint32_t index = 0;
    StateSeen seen;
};

using Place = std::pair<uint32_t, bool>; // address, wide
using Rule = std::pair<int, uint32_t>;   // stride, bias

// X wraps at 64 K; a ROM offset doesn't in practice.
uint32_t wrap(uint32_t v, bool through_pointer)
{
    return v & (through_pointer ? 0xFFFFFFu : 0xFFFFu);
}

std::string hex(uint32_t v, int digits)
{
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%0*X", digits, v);
    return buf;
}

std::optional<uint32_t> parse_hex(const json &j, uint32_t most)
{
    if (!j.is_string())
        return std::nullopt;
    auto s = j.get<std::string>();
    if (s.size() < 3 || s.size() > 10 || s.rfind("0x", 0) != 0 ||
        s.find_first_not_of("0123456789abcdefABCDEF", 2) != std::string::npos)
        return std::nullopt;
    auto v = std::stoull(s.substr(2), nullptr, 16);
    return v <= most ? std::optional<uint32_t>(uint32_t(v)) : std::nullopt;
}

std::optional<uint32_t> parse_count(const json &j, uint64_t most = 0xFFFFFFFF)
{
    if (!j.is_number_unsigned() || j.get<uint64_t>() > most)
        return std::nullopt;
    return uint32_t(j.get<uint64_t>());
}

std::map<Place, std::vector<Pair>> places_of(const StateSite &s)
{
    std::map<Place, std::vector<Pair>> places;
    for (auto &[k, seen] : s.seen)
    {
        auto r = StateLog::read_of(k);
        places[{ r.address, r.wide }].push_back({ r.value, StateLog::index_of(k), seen });
    }
    return places;
}

// Whether at least half of what a place was read with follows one rule, over two values.
bool worth_writing(const std::vector<Pair> &pairs, bool through_pointer)
{
    uint64_t all = 0;
    for (auto &p : pairs)
        all += p.seen.count;
    for (int stride = 1; stride <= kStateMaxStride; stride++)
    {
        std::map<uint32_t, std::pair<uint64_t, std::set<uint16_t>>> by_bias;
        for (auto &p : pairs)
        {
            auto &b = by_bias[wrap(p.index - uint32_t(stride) * p.value, through_pointer)];
            b.first += p.seen.count;
            b.second.insert(p.value);
        }
        for (auto &[bias, b] : by_bias)
            if (b.second.size() >= 2 && b.first * 2 >= all)
                return true;
    }
    return false;
}

} // namespace

void StateLog::note(uint32_t site, const StateObservation &o)
{
    auto &s = sites[site];
    s.through_pointer = o.through_pointer;
    auto &i = s.indexes[o.index];
    i.count++;
    i.target = o.target;
    bool fresh = std::has_single_bit(i.count);
    news += fresh;
    s.news += fresh;
    for (int n = 0; n < o.reads; n++)
    {
        const auto &r = o.read[n];
        // Only the newest read of a place counts: what it held before isn't what picked this.
        bool again = false;
        for (int k = 0; k < n && !again; k++)
            again = o.read[k].address == r.address && o.read[k].wide == r.wide;
        if (again)
            continue;
        auto &seen = s.seen[key(r, o.index)];
        seen.count++;
        seen.steady += r.steady;
    }
    if (s.seen.size() > kPrune)
        make_room(s);
}

void StateLog::make_room(StateSite &s)
{
    for (uint32_t least = 1; s.seen.size() > kPrune / 2; least *= 2)
        std::erase_if(s.seen, [&](const auto &e) { return e.second.count <= least; });
}

void StateLog::merge(const StateLog &other)
{
    for (auto &[site, from] : other.sites)
    {
        auto &to = sites[site];
        to.through_pointer = from.through_pointer;
        for (auto &[index, seen] : from.indexes)
        {
            auto &i = to.indexes[index];
            auto more = uint64_t(std::bit_width(i.count + seen.count) - std::bit_width(i.count)); // as note() counts
            news += more;
            to.news += more;
            i.count += seen.count;
            i.target = seen.target;
        }
        for (auto &[k, seen] : from.seen)
        {
            auto &p = to.seen[k];
            p.count += seen.count;
            p.steady += seen.steady;
        }
        if (to.seen.size() > kPrune)
            make_room(to);
    }
}

std::vector<StateVariable> find_site_variables(uint32_t site, const StateSite *a, const StateSite *b, const StateRules &rules)
{
    // Flat and sorted, as a busy jump has 16,000 pairs and this runs between two frames.
    struct Row
    {
        uint32_t place = 0; // address, and wide as bit 17
        uint16_t value = 0;
        uint32_t index = 0;
        StateSeen seen;
    };
    std::vector<Row> rows;
    bool through_pointer = (a ? a : b)->through_pointer;
    for (auto *s : { a, b })
        if (s)
            for (auto &[k, seen] : s->seen)
                rows.push_back({ uint32_t(k & 0x3FFFF), uint16_t(k >> 18), StateLog::index_of(k), seen });
    std::sort(rows.begin(), rows.end(), [](auto &x, auto &y) {
        return std::tie(x.place, x.value, x.index) < std::tie(y.place, y.value, y.index);
    });
    size_t kept = 0; // the same pair in both logs is one
    for (auto &row : rows)
        if (kept && rows[kept - 1].place == row.place && rows[kept - 1].value == row.value && rows[kept - 1].index == row.index)
        {
            rows[kept - 1].seen.count += row.seen.count;
            rows[kept - 1].seen.steady += row.seen.steady;
        }
        else
            rows[kept++] = row;
    rows.resize(kept);
    auto target_of = [&](uint32_t index) -> std::optional<uint32_t> {
        for (auto *s : { a, b })
            if (s)
                if (auto at = s->indexes.find(index); at != s->indexes.end())
                    return at->second.target;
        return std::nullopt;
    };

    // Which rules each place votes for: those at least two of its values fit. A place the game
    // writes before nearly every jump can't be a slot, so it has no vote.
    struct Vote
    {
        int stride;
        uint32_t bias;
        size_t from, to; // the place's rows
        uint32_t runs, steady; // of the rows that fit, and their highest value
        uint16_t top;
        bool operator<(const Vote &o) const { return std::tie(stride, bias, from) < std::tie(o.stride, o.bias, o.from); }
    };
    std::vector<Vote> votes;
    struct Fit
    {
        uint32_t bias;
        uint16_t value;
        StateSeen seen;
    };
    std::vector<Fit> by_bias;
    for (size_t from = 0, to; from < rows.size(); from = to)
    {
        uint64_t runs = 0, steady = 0;
        for (to = from; to < rows.size() && rows[to].place == rows[from].place; to++)
        {
            runs += rows[to].seen.count;
            steady += rows[to].seen.steady;
        }
        if (runs < rules.min_slot_runs || steady < rules.steady * rules.min_slot_runs || rows[from].value == rows[to - 1].value)
            continue;
        for (int stride = 1; stride <= kStateMaxStride; stride++)
        {
            by_bias.clear();
            for (size_t n = from; n < to; n++)
                by_bias.push_back({ wrap(rows[n].index - uint32_t(stride) * rows[n].value, through_pointer), rows[n].value, rows[n].seen });
            // A bias and a value give one index, so no pair is here twice.
            std::sort(by_bias.begin(), by_bias.end(),
                      [](auto &x, auto &y) { return std::tie(x.bias, x.value) < std::tie(y.bias, y.value); });
            for (size_t n = 0, end; n < by_bias.size(); n = end)
            {
                uint32_t fit = 0, held = 0;
                for (end = n; end < by_bias.size() && by_bias[end].bias == by_bias[n].bias; end++)
                {
                    fit += by_bias[end].seen.count;
                    held += by_bias[end].seen.steady;
                }
                if (end - n >= rules.min_slot_values)
                    votes.push_back({ stride, by_bias[n].bias, from, to, fit, held, by_bias[end - 1].value });
            }
        }
    }
    std::sort(votes.begin(), votes.end());

    std::vector<StateVariable> out;
    for (size_t first = 0, last; first < votes.size(); first = last)
    {
        int stride = votes[first].stride;
        uint32_t bias = votes[first].bias;
        for (last = first; last < votes.size() && votes[last].stride == stride && votes[last].bias == bias; last++)
            ;
        auto fits = [&](const Row &p) { return wrap(bias + uint32_t(stride) * p.value, through_pointer) == p.index; };
        // The table the rule's values reach: a jump elsewhere through a shared trampoline
        // says nothing about them.
        uint32_t reach = 0;
        for (size_t v = first; v < last; v++)
            reach = std::max(reach, uint32_t(stride) * votes[v].top);
        StateVariable v;
        v.site = site;
        v.through_pointer = through_pointer;
        v.stride = stride;
        v.bias = bias;
        for (size_t voter = first; voter < last; voter++)
        {
            if (votes[voter].runs < rules.min_slot_runs || votes[voter].steady < rules.steady * votes[voter].runs)
                continue;
            StateSlot slot;
            slot.runs = votes[voter].runs;
            slot.address = rows[votes[voter].from].place & 0x1FFFF;
            slot.wide = (rows[votes[voter].from].place >> 17) & 1;
            uint32_t within = 0;
            for (size_t n = votes[voter].from; n < votes[voter].to; n++)
            {
                auto &p = rows[n];
                if (wrap(p.index - bias, through_pointer) <= reach)
                    within += p.seen.count;
                if (fits(p))
                    slot.held[p.value] += p.seen.count;
            }
            if (slot.runs < rules.fit * within)
                continue;
            v.runs += slot.runs;
            for (auto &[value, runs] : slot.held)
            {
                auto &held = v.values[value];
                held.runs += runs;
                if (auto target = target_of(wrap(bias + uint32_t(stride) * value, through_pointer)))
                    held.target = *target;
            }
            v.places.push_back(std::move(slot));
        }
        if (v.runs >= rules.min_runs && v.values.size() >= rules.min_values)
            out.push_back(std::move(v));
    }
    return out;
}

namespace
{
void busiest_first(std::vector<StateVariable> &vars)
{
    std::stable_sort(vars.begin(), vars.end(), [](const auto &a, const auto &b) { return a.runs > b.runs; });
}
} // namespace

std::vector<StateVariable> find_state_variables(const StateLog &log, const StateRules &rules)
{
    std::vector<StateVariable> out;
    for (auto &[site, s] : log.all())
        for (auto &v : find_site_variables(site, &s, nullptr, rules))
            out.push_back(std::move(v));
    busiest_first(out);
    return out;
}

std::vector<uint8_t> state_marks(const std::vector<StateVariable> &variables, size_t ram_size)
{
    std::vector<uint8_t> marks(ram_size, 0);
    for (auto &v : variables)
        for (auto &s : v.places)
            for (uint32_t i = 0; i <= uint32_t(s.wide); i++)
                if (s.address + i < ram_size)
                    marks[s.address + i] = 1;
    return marks;
}

std::vector<StateAt> states_at(const std::vector<StateVariable> &variables, uint32_t address)
{
    std::vector<StateAt> out;
    for (auto &v : variables)
        for (auto &s : v.places)
            if (address >= s.address && address <= s.address + uint32_t(s.wide))
                out.push_back({ &v, &s });
    return out;
}

void StateLogKeeper::reset(StateLogs loaded)
{
    *this = {};
    own = std::move(loaded.mine);
    others = std::move(loaded.others);
    saved_print = own.fingerprint();
    for (auto *log : { &own, &others })
        for (auto &[site, s] : log->all())
            if (!looked.count(site))
                look_at(site);
    gather();
}

void StateLogKeeper::look_at(uint32_t site)
{
    auto in = [&](const StateLog &log) -> const StateSite * {
        auto at = log.all().find(site);
        return at == log.all().end() ? nullptr : &at->second;
    };
    auto *a = in(own), *b = in(others);
    if (!a && !b)
        return;
    looked[site] = a ? a->news : 0;
    by_site[site] = find_site_variables(site, a, b);
}

void StateLogKeeper::gather()
{
    found.clear();
    for (auto &[site, vars] : by_site)
        found.insert(found.end(), vars.begin(), vars.end());
    busiest_first(found);
}

bool StateLogKeeper::look()
{
    since_look++;
    if (to_look.empty())
    {
        if (since_look < kLookEveryFrames)
            return false;
        since_look = 0;
        for (auto &[site, s] : own.all())
            if (auto at = looked.find(site); at == looked.end() || at->second != s.news)
                to_look.push_back(site);
        return false;
    }
    auto site = to_look.back();
    to_look.pop_back();
    bool had = !by_site[site].empty();
    look_at(site);
    if (!had && by_site[site].empty())
        return false;
    gather();
    return true;
}

bool StateLogKeeper::save_due()
{
    if (frames < kSaveEveryFrames)
        return false;
    frames = 0;
    return unsaved();
}

std::string encode_state_log(const StateLog &log, size_t rom_size, uint32_t rom_crc)
{
    std::string out = "{\"format\": \"snes9x-states\", \"version\": 1, \"rom_size\": " + std::to_string(rom_size) +
                      ", \"rom_crc\": \"" + hex(rom_crc, 8) + "\", \"sites\": [";
    bool first = true;
    for (auto &[site, s] : log.all())
    {
        json places = json::array();
        for (auto &[place, pairs] : places_of(s))
        {
            if (!worth_writing(pairs, s.through_pointer))
                continue;
            auto sorted = pairs;
            std::sort(sorted.begin(), sorted.end(),
                      [](auto &a, auto &b) { return std::pair(a.value, a.index) < std::pair(b.value, b.index); });
            json js = json::array();
            for (auto &p : sorted)
                js.push_back({ p.value, hex(p.index, 4), p.seen.count, p.seen.steady });
            places.push_back({ hex(place.first, 5), place.second, js });
        }
        if (places.empty())
            continue;
        json indexes = json::array();
        for (auto &[index, seen] : s.indexes)
            indexes.push_back({ hex(index, 4), hex(seen.target, 6), seen.count });
        json j = { { "site", hex(site, 6) }, { "through_pointer", s.through_pointer }, { "indexes", indexes }, { "places", places } };
        out += (first ? "\n  " : ",\n  ") + j.dump();
        first = false;
    }
    return out + (first ? "]}\n" : "\n]}\n");
}

std::optional<StateLog> decode_state_log(std::string_view file, size_t rom_size, uint32_t rom_crc, std::string &error)
{
    auto fail = [&](const char *why) -> std::optional<StateLog> {
        error = why;
        return std::nullopt;
    };
    json j = parse_json(file);
    if (j.is_discarded() || !j.is_object() || json_text(j, "format") != "snes9x-states")
        return fail("not a state variable file");
    if (!j.contains("rom_size") || parse_count(j["rom_size"]) != uint32_t(rom_size))
        return fail("recorded for another ROM size");
    if (!j.contains("rom_crc") || parse_hex(j["rom_crc"], 0xFFFFFFFF) != rom_crc)
        return fail("recorded for another version of the game");
    if (!j.contains("sites") || !j["sites"].is_array())
        return fail("no sites in the file");
    StateLog raw;
    for (auto &js : j["sites"])
    {
        if (!js.is_object() || !js.contains("site") || !js.contains("indexes") || !js["indexes"].is_array() ||
            !js.contains("places") || !js["places"].is_array())
            return fail("a site with a missing part");
        auto site = parse_hex(js["site"], 0xFFFFFF);
        if (!site || *site >= rom_size)
            return fail("a site outside the ROM");
        StateSite s;
        s.through_pointer = json_bool(js, "through_pointer");
        for (auto &ji : js["indexes"])
        {
            if (!ji.is_array() || ji.size() != 3)
                return fail("a site with a bad index");
            auto index = parse_hex(ji[0], 0xFFFFFF), target = parse_hex(ji[1], 0xFFFFFF);
            auto count = parse_count(ji[2]);
            if (!index || !target || !count)
                return fail("a site with a bad index");
            s.indexes[*index] = { *count, *target };
        }
        for (auto &jp : js["places"])
        {
            if (!jp.is_array() || jp.size() != 3 || !jp[1].is_boolean() || !jp[2].is_array())
                return fail("a site with a bad place");
            auto address = parse_hex(jp[0], 0x1FFFF);
            if (!address)
                return fail("a place outside work RAM");
            for (auto &jv : jp[2])
            {
                if (!jv.is_array() || jv.size() != 4)
                    return fail("a place with a bad value");
                auto value = parse_count(jv[0], 0xFFFF);
                auto index = parse_hex(jv[1], 0xFFFFFF);
                auto count = parse_count(jv[2]), steady = parse_count(jv[3]);
                if (!value || !index || !count || !steady || *steady > *count)
                    return fail("a place with a bad value");
                StateRead r{ *address, uint16_t(*value), jp[1].get<bool>(), false };
                s.seen[StateLog::key(r, *index)] = { *count, *steady };
            }
        }
        raw.put(*site, std::move(s));
    }
    StateLog log;
    log.merge(raw); // for the fingerprint, and the bound on a site
    error.clear();
    return log;
}

} // namespace corrupt
