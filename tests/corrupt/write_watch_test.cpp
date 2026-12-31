#include "doctest/doctest.h"

#include "corrupt/write_watch.h"

using namespace corrupt;

TEST_SUITE("who sets a value (#112)")
{
    TEST_CASE("each line that wrote it, what it made of it, and what ran before its last change")
    {
        WriteWatch w(0x20, 0x20);
        CHECK(w.writers().empty());
        for (uint32_t o : { 100u, 102u, 104u })
            w.ran(o);
        w.wrote(104, true, 4, 5);
        w.frame();
        for (uint32_t o : { 200u, 202u, 200u, 202u, 204u }) // a loop, told once
            w.ran(o);
        w.wrote(204, true, 5, 5); // the same again
        for (uint32_t o : { 300u, 104u })
            w.ran(o);
        w.wrote(104, true, 5, 5); // no change: the last change's story stays
        auto all = w.writers();
        REQUIRE(all.size() == 2);
        CHECK(all[0].at == 104);
        CHECK(all[0].times == 2);
        CHECK(all[0].changes == 1);
        CHECK(all[0].was == 4);
        CHECK(all[0].now == 5);
        CHECK(all[0].last == 1);
        CHECK(all[0].before == std::vector<uint32_t>{ 102, 100 });
        CHECK(all[1].changes == 0);
        CHECK(all[1].before == std::vector<uint32_t>{ 202, 200, 104, 102, 100 });
        CHECK(w.frames_watched() == 1);
    }
    TEST_CASE("one or two bytes, a bounded list, and a ring that wraps")
    {
        CHECK(WriteWatch(5, 9).last() == 6);
        CHECK(WriteWatch(5, 2).last() == 5);
        WriteWatch w(0, 1);
        for (uint32_t i = 0; i < 1000; i++)
        {
            w.ran(i);
            w.wrote(i, true, i, i + 1);
        }
        auto all = w.writers();
        CHECK(all.size() == WriteWatch::kMostWriters);
        w.wrote(3, false, 0, 1); // full: a new one is left out, a RAM address isn't ROM's 3
        CHECK(w.writers().size() == WriteWatch::kMostWriters);
        for (uint32_t i = 0; i < 200; i++)
            w.ran(5000 + i);
        w.wrote(1, true, 1, 2);
        for (auto &x : w.writers())
            if (x.at == 1)
            {
                CHECK(x.before.size() == WriteWatch::kBefore);
                CHECK(x.before[0] == 5199);
            }
    }
}
