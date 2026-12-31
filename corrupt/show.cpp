#include "show.h"

#include <algorithm>

namespace corrupt
{
namespace
{

const Rating *said(const Library::ExplorationEntry &e, const std::string &who, uint32_t id)
{
    auto it = e.ratings.find(who);
    return it == e.ratings.end() ? nullptr : rating_of(it->second, id);
}

bool may_be_on(const Library::ExplorationEntry &e, const Candidate &c, const std::string &me)
{
    auto mine = said(e, me, c.id);
    return !c.moment_file.empty() && !(mine && !mine->good);
}

} // namespace

size_t ShowOrder::left(const List &list, const std::string &me) const
{
    size_t n = 0;
    for (auto &e : list)
        for (auto &c : e.exploration.candidates)
            n += may_be_on(e, c, me) && !on.count({ e.dir.string(), c.id });
    return n;
}

std::optional<ShowPick> ShowOrder::next(const List &list, const std::string &me)
{
    if (!left(list, me))
    {
        on.clear();
        if (!been_on.empty()) // not the same one twice in a row, unless it's the only one
            on.insert({ been_on.back().dir.string(), been_on.back().id });
        if (!left(list, me))
            on.clear();
    }
    const Library::ExplorationEntry *in = nullptr;
    const Candidate *best = nullptr;
    double most = 0;
    for (auto &e : list)
        for (auto &c : e.exploration.candidates)
        {
            if (!may_be_on(e, c, me) || on.count({ e.dir.string(), c.id }))
                continue;
            double worth = e.exploration.normal.runs ? c.verdict.find : c.score.score;
            auto mine = said(e, me, c.id);
            if (!mine)
                worth += 100; // what they haven't seen before what they have
            for (auto &[who, theirs] : e.ratings)
                if (auto r = rating_of(theirs, c.id))
                    worth += r->good ? 1 : who == me ? 0 : -1;
            if (last && last->family == c.family)
                worth -= 1;
            if (last && last->moment == e.exploration.moment)
                worth -= 1;
            if (!best || worth > most)
                in = &e, best = &c, most = worth;
        }
    if (!best)
        return std::nullopt;
    ShowPick pick{ in->dir, best->id };
    on.insert({ in->dir.string(), best->id });
    been_on.push_back(pick);
    last = Last{ best->family, in->exploration.moment };
    return pick;
}

std::pair<const Library::ExplorationEntry *, const Candidate *> find_pick(const ShowOrder::List &list, const ShowPick &pick)
{
    for (auto &e : list)
        if (e.dir == pick.dir)
            for (auto &c : e.exploration.candidates)
                if (c.id == pick.id)
                    return { &e, &c };
    return { nullptr, nullptr };
}

int moment_to_explore(const std::vector<MomentInfo> &moments, const ShowOrder::List &list)
{
    int best = -1;
    size_t fewest = 0;
    for (size_t i = 0; i < moments.size(); i++) // newest first
    {
        size_t n = 0;
        for (auto &e : list)
            n += e.exploration.moment == moments[i].name;
        if (best < 0 || n < fewest)
            best = int(i), fewest = n;
    }
    return best;
}

} // namespace corrupt
