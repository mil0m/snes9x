#include "doctest/doctest.h"
#include "corrupt/show.h"

using namespace corrupt;

namespace
{

Library::ExplorationEntry exploration(const char *dir, const char *moment, std::vector<std::pair<Family, double>> finds)
{
    Library::ExplorationEntry e;
    e.dir = dir;
    e.exploration.moment = moment;
    e.exploration.normal.runs = 36;
    uint32_t id = 10;
    for (auto [f, find] : finds)
    {
        Candidate c;
        c.id = id++;
        c.family = f;
        c.verdict.find = find;
        c.moment_file = std::to_string(c.id) + ".s9xmoment";
        e.exploration.candidates.push_back(c);
    }
    return e;
}

} // namespace

TEST_SUITE("the show (#135)")
{
    TEST_CASE("the best first, but not one kind or one moment after the other; each once, then again")
    {
        ShowOrder::List list = { exploration("a", "beach", { { Family::Code, 3.0 }, { Family::Code, 2.9 }, { Family::Kill, 2.5 } }),
                                 exploration("b", "cave", { { Family::Ram, 1.8 } }) };
        ShowOrder show;
        CHECK(show.left(list, "me") == 4);
        CHECK(*show.next(list, "me") == ShowPick{ "a", 10 });
        CHECK(*show.next(list, "me") == ShowPick{ "b", 10 }); // another moment and kind before the second of the beach's code
        CHECK(*show.next(list, "me") == ShowPick{ "a", 11 });
        CHECK(show.left(list, "me") == 1);
        CHECK(*show.next(list, "me") == ShowPick{ "a", 12 });
        CHECK(show.left(list, "me") == 0);
        auto again = show.next(list, "me");
        REQUIRE(again);
        CHECK_FALSE(*again == ShowPick{ "a", 12 }); // not the same twice in a row
        CHECK(show.shown().size() == 5);
        // A new one comes at once.
        list.push_back(exploration("c", "castle", { { Family::Swap, 9.0 } }));
        CHECK(*show.next(list, "me") == ShowPick{ "c", 10 });
    }

    TEST_CASE("what I called no find never comes; what I haven't rated comes before what I have; none, one")
    {
        ShowOrder::List list = { exploration("a", "beach", { { Family::Code, 3.0 }, { Family::Ram, 2.0 }, { Family::Kill, 1.0 } }) };
        set_rating(list[0].ratings["me"], list[0].exploration.candidates[0], false, "t");
        set_rating(list[0].ratings["me"], list[0].exploration.candidates[1], true, "t");
        ShowOrder show;
        CHECK(show.left(list, "me") == 2);
        CHECK(show.next(list, "me")->id == 12);
        CHECK(show.next(list, "me")->id == 11);
        CHECK(show.next(list, "me")->id == 12);
        ShowOrder theirs;
        CHECK(theirs.next(list, "you")->id == 11); // mine say which are good to somebody new too
        CHECK_FALSE(ShowOrder().next({}, "me"));
        ShowOrder::List one = { exploration("a", "beach", { { Family::Code, 3.0 } }) };
        ShowOrder lone;
        CHECK(lone.next(one, "me"));
        CHECK(lone.next(one, "me")); // the only one, again
        one[0].exploration.candidates[0].moment_file.clear();
        CHECK_FALSE(lone.next(one, "me")); // nothing to play
        CHECK(find_pick(list, { "a", 11 }).second == &list[0].exploration.candidates[1]);
        CHECK(find_pick(list, { "b", 11 }).second == nullptr);
    }

    TEST_CASE("the moment explored least is explored next")
    {
        std::vector<MomentInfo> moments(3);
        moments[0].name = "castle";
        moments[1].name = "cave";
        moments[2].name = "beach";
        ShowOrder::List list = { exploration("a", "castle", {}), exploration("b", "castle", {}) };
        CHECK(moment_to_explore(moments, list) == 1);
        CHECK(moment_to_explore({}, list) == -1);
    }
}
