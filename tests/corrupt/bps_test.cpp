#include "doctest/doctest.h"
#include "corrupt/bps.h"
#include "corrupt/rng.h"

#include <cstring>

using namespace corrupt;

namespace
{

uint64_t number(const std::vector<uint8_t> &p, size_t &at)
{
    uint64_t n = 0, shift = 1;
    for (;;)
    {
        uint8_t x = p.at(at++);
        n += (x & 0x7F) * shift;
        if (x & 0x80)
            return n;
        shift <<= 7;
        n += shift;
    }
}

// What any patcher does with the two commands used here.
std::vector<uint8_t> patched(const std::vector<uint8_t> &from, const std::vector<uint8_t> &p)
{
    REQUIRE(p.size() >= 19);
    REQUIRE(std::memcmp(p.data(), "BPS1", 4) == 0);
    size_t at = 4;
    CHECK(number(p, at) == from.size());
    size_t size = size_t(number(p, at));
    CHECK(number(p, at) == 0);
    std::vector<uint8_t> to;
    while (at < p.size() - 12)
    {
        uint64_t command = number(p, at);
        size_t length = size_t(command >> 2) + 1;
        REQUIRE((command & 3) <= 1);
        while (length--)
            to.push_back(command & 1 ? p.at(at++) : from.at(to.size()));
    }
    CHECK(at == p.size() - 12);
    CHECK(to.size() == size);
    return to;
}

} // namespace

TEST_CASE("a BPS patch turns one ROM into the other and holds only what differs (#134)")
{
    std::vector<uint8_t> clean(0x40000);
    Rng rng(4);
    for (auto &b : clean)
        b = uint8_t(rng.range(0, 255));

    auto same = bps_patch(clean, clean);
    CHECK(same.size() < 32);
    CHECK((patched(clean, same) == clean));

    auto changed = clean;
    for (int i = 0; i < 500; i++)
        changed[size_t(rng.range(0, int64_t(changed.size()) - 1))] ^= uint8_t(rng.range(1, 255));
    changed.front() ^= 1; // the edges too
    changed.back() ^= 1;
    auto p = bps_patch(clean, changed);
    CHECK((patched(clean, p) == changed));
    CHECK(p.size() < 4000);

    auto longer = changed; // grown, shrunk, from nothing
    longer.resize(0x48000, 7);
    CHECK((patched(clean, bps_patch(clean, longer)) == longer));
    CHECK((patched(longer, bps_patch(longer, clean)) == clean));
    std::vector<uint8_t> none, three = { 1, 2, 3 };
    CHECK((patched(none, bps_patch(none, three)) == three));

    // The known checksum of nothing at all is 0, and of "123456789" 0xCBF43926.
    std::vector<uint8_t> digits = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    auto d = bps_patch(digits, digits);
    CHECK(d[d.size() - 12] == 0x26);
    CHECK(d[d.size() - 9] == 0xCB);
}
