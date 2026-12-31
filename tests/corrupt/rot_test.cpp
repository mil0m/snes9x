#include "doctest/doctest.h"

#include "corrupt/rot.h"

using namespace corrupt;

namespace
{
Change line(uint32_t at)
{
    Change c;
    c.at = at;
    c.was = { 1 };
    c.value = { 2 };
    return c;
}
int until_due(Rot &rot)
{
    int frames = 1;
    while (!rot.tick())
        REQUIRE(++frames < 10000);
    return frames;
}
} // namespace

TEST_SUITE("slow rot")
{
    TEST_CASE("the first line at once, then one every so often")
    {
        Rot rot;
        CHECK_FALSE(rot.tick());
        rot.start(100);
        CHECK(until_due(rot) == 1);
        CHECK(rot.tick()); // still looking
        CHECK_FALSE(rot.found(line(1)));
        CHECK(until_due(rot) == 100);
        rot.missed();
        CHECK(until_due(rot) == 100);
        rot.found(line(2));
        for (int i = 0; i < 40; i++)
            CHECK_FALSE(rot.tick());
        rot.start(20); // faster, from here
        CHECK(rot.left() == 20);
        CHECK(until_due(rot) == 20);
        rot.stop();
        CHECK_FALSE(rot.tick());
        CHECK(rot.lines.size() == 2); // they stay until they're mended
    }
    TEST_CASE("when there are enough the oldest is mended for the new one")
    {
        Rot rot;
        rot.most = 3;
        rot.start(5);
        for (uint32_t at = 1; at <= 3; at++)
            CHECK_FALSE(rot.found(line(at)));
        auto old = rot.found(line(4));
        REQUIRE(old);
        CHECK(old->at == 1);
        CHECK(rot.lines.size() == 3);
        CHECK(rot.last()->at == 4);
        CHECK(rot.left() == 5);
        CHECK(rot.last()->at == 3);
        CHECK(rot.last()->at == 2);
        CHECK_FALSE(rot.last());
    }
    TEST_CASE("the functions are tried again the first time, and now and then when nothing is found")
    {
        Rot rot;
        rot.start(5);
        CHECK(rot.search_again());
        for (bool again : { false, false, false, true, false })
        {
            rot.missed();
            CHECK(rot.search_again() == again);
        }
        rot.found(line(1));
        CHECK(rot.search_again());
    }
}
