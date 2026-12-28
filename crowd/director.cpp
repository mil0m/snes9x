#include "director.h"

#include <algorithm>
#include <cmath>

namespace crowd
{

void Director::set(const Settings &s)
{
    bool mode_changed = s.vote != settings.vote;
    settings = within_limits(s);
    if (mode_changed)
        empty("The way of deciding changed.");
}

void Director::pause(bool on)
{
    paused_ = on;
    if (on)
        empty("The streamer paused this.");
}

void Director::empty(const std::string &why)
{
    auto gone = std::move(line);
    line.clear();
    options.clear();
    voted.clear();
    for (auto &w : gone)
        if (w.told)
            w.told({ Result::Failed, why, 0 });
}

void Director::hear(const Message &m, double now, Told told)
{
    auto parsed = parse_command(m.text, settings.vote);
    if (parsed.talk())
        return;
    auto answer = [&](Result r, std::string why = {}, int again_in = 0) {
        if (told)
            told({ r, std::move(why), again_in });
    };
    if (!m.id.empty())
    {
        if (!seen.insert(m.id).second)
            return;
        seen_order.push_back(m.id);
        if (seen_order.size() > kRemembered)
        {
            seen.erase(seen_order.front());
            seen_order.pop_front();
        }
    }
    if (paused_)
        return answer(Result::Refused, "The streamer paused this.");
    if (!parsed.action)
        return answer(Result::Refused, parsed.problem);

    Action a = *parsed.action;
    Role needed = settings.who[size_t(a.verb)];
    if (needed == Role::Nobody || (!m.direct && m.viewer.role < needed))
        return answer(Result::Refused, "Viewers can't do that here.");
    if (a.verb == Verb::Chaos || a.verb == Verb::Strength)
        a.value = std::min(a.value, settings.chaos_max);
    if (auto why = problem_with(a, game.look()); !why.empty())
        return answer(Result::Refused, why);

    // What takes a moderator can't wait for a line or a vote.
    if (needed >= Role::Moderator && !m.direct)
        return perform(a, m.viewer.name, told);
    // Neither moves while corruption is off, and what can be asked for then is to turn it on.
    if (!game.look().running)
    {
        if (last_run && now - *last_run < settings.gap_s)
            return answer(Result::Later, "Wait a moment.", int(std::ceil(settings.gap_s - (now - *last_run))));
        last_run = now;
        return perform(a, m.viewer.name, told);
    }

    if (settings.vote && !m.direct)
    {
        if (voted.size() >= kVoters && !voted.count(m.viewer.id))
            return answer(Result::Refused, "This round is full.");
        vote(a, m, now);
        return answer(Result::Voted);
    }

    bool waits = !m.direct && m.viewer.role < Role::Moderator && settings.viewer_wait_s > 0;
    if (waits)
        if (auto it = wait_until.find(m.viewer.id); it != wait_until.end() && now < it->second)
            return answer(Result::Later, "Your turn comes again soon.", int(std::ceil(it->second - now)));
    if (!m.direct && std::any_of(line.begin(), line.end(), [&](auto &w) { return w.action == a; }))
        return answer(Result::Later, "That is already waiting its turn.", std::max(1, settings.gap_s));
    if (line.size() >= kLine)
        return answer(Result::Later, "Too many are waiting.", std::max(1, settings.gap_s));

    if (waits)
    {
        if (wait_until.size() > 5000)
            std::erase_if(wait_until, [&](auto &w) { return w.second <= now; });
        wait_until[m.viewer.id] = now + settings.viewer_wait_s;
    }
    line.push_back({ a, m.viewer.name, told });
    answer(Result::Waiting);
    tick(now);
}

void Director::vote(const Action &a, const Message &m, double now)
{
    if (options.empty())
        round_ends = now + settings.round_s;
    size_t i = size_t(std::find_if(options.begin(), options.end(), [&](auto &o) { return o.action == a; }) - options.begin());
    auto had = voted.find(m.viewer.id);
    if (had != voted.end() && had->second == i)
        return;
    if (had != voted.end())
        options[had->second].votes--;
    if (i == options.size())
        options.push_back({ a, 0 });
    options[i].votes++;
    voted[m.viewer.id] = i;
}

void Director::close_round()
{
    // The first named wins a tie.
    auto best = std::max_element(options.begin(), options.end(), [](auto &a, auto &b) { return a.votes < b.votes; });
    Option won = *best;
    int all = 0;
    for (auto &o : options)
        all += o.votes;
    options.clear();
    voted.clear();
    perform(won.action, "Chat (" + std::to_string(won.votes) + " of " + std::to_string(all) + ")", {});
}

void Director::perform(const Action &a, const std::string &who, const Told &told)
{
    auto look = game.look();
    auto why = problem_with(a, look);
    if (why.empty())
        why = game.perform(a);
    if (why.empty())
    {
        last = who + " " + describe_done(a, look);
        if (on_done)
            on_done(last);
    }
    if (told)
        told(why.empty() ? Answer{ Result::Done, {}, 0 } : Answer{ Result::Failed, why, 0 });
}

void Director::tick(double now)
{
    if (line.empty() && options.empty())
        return;
    if (!game.look().running)
        return empty("Corruption stopped.");
    if (!options.empty() && now >= round_ends)
        close_round();
    if (!line.empty() && (!last_run || now - *last_run >= settings.gap_s))
    {
        auto w = std::move(line.front());
        line.pop_front();
        last_run = now;
        perform(w.action, w.who, w.told);
    }
}

News Director::news(double now) const
{
    News n;
    n.game = game.look();
    n.voting = settings.vote;
    for (size_t i = 0; i < kVerbs; i++)
        if (settings.who[i] != Role::Nobody)
            n.commands.push_back({ verb_usage(Verb(i)), settings.who[i] });
    for (auto &o : options)
        if (o.votes > 0)
            n.options.push_back({ say(o.action), describe(o.action, n.game), o.votes });
    std::stable_sort(n.options.begin(), n.options.end(), [](auto &a, auto &b) { return a.votes > b.votes; });
    if (!options.empty())
        n.ends_in = std::max(0, int(std::ceil(round_ends - now)));
    n.waiting = int(line.size());
    n.last = last;
    return n;
}

} // namespace crowd
