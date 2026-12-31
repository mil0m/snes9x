#include "corrupt/typed_place.h"
#include "doctest/doctest.h"

using namespace corrupt;

TEST_SUITE("typed places (UX-35)")
{
    std::optional<TypedPlace> wram(const char *text) { return typed_place(text, Target::WRAM, 0x20000); }
    TypedPlace one(uint32_t at) { return { Target::WRAM, at, at, false }; }
    TypedPlace many(uint32_t a, uint32_t b) { return { Target::WRAM, a, b, true }; }

    TEST_CASE("one address, as RAM maps write it or as an offset")
    {
        for (auto text : { "$7E160E", "7E160E", "7e:160e", "$7E:160E", "0x7E160E", " $7E160E ", "0x160E", "$160E", "00:160E", "5646" })
        {
            CAPTURE(text);
            CHECK(wram(text) == one(0x160E));
        }
        CHECK(wram("$7F0000") == one(0x10000)); // work RAM's second half
        CHECK(work_ram_address(0x160E) == "$7E160E");
        CHECK(work_ram_address(0x10000) == "$7F0000");
        CHECK(wram("0x30000") == one(0x30000)); // past the end is the caller's to say
    }

    TEST_CASE("a range")
    {
        for (auto text : { "$7E160E-$7E1619", "$7E160E - $7E1619", "7E160E..7E1619", "$7E160E to $7E1619", "$7E160E\xE2\x80\x93$7E1619",
                           "$7E160E-$1619", "$7E160E-1619", "7E:160E-7E:1619", "$7E160E+12", "$7E160E + $C", "$7E160E 12 bytes",
                           "$7E160E\t12 bytes", "$7E160E (12 bytes)", "$7E160E, 12 bytes", "0x160E-0x1619", "$7E1619-$7E160E" })
        {
            CAPTURE(text);
            CHECK(wram(text) == many(0x160E, 0x1619));
        }
        CHECK(wram("$7F1234-$1300") == many(0x11234, 0x11300)); // the end in the start's bank
        CHECK(wram("$7EFFF0-$7F000F") == many(0xFFF0, 0x1000F));
        CHECK(wram("16-32") == many(16, 32));
        CHECK(wram("$7E0072 1 byte") == many(0x72, 0x72));
    }

    TEST_CASE("an address in work RAM says so, whatever memory is shown")
    {
        CHECK(typed_place("$7E160E", Target::VRAM, 0x10000) == one(0x160E));
        CHECK(typed_place("7E:160E-7E:1619", Target::ROM, 0x80000) == many(0x160E, 0x1619));
        CHECK(typed_place("$160E", Target::VRAM, 0x10000) == TypedPlace{ Target::VRAM, 0x160E, 0x160E, false });
        // An 8 MB ROM does have an offset 0x7E160E.
        CHECK(typed_place("0x7E160E", Target::ROM, 0x800000) == TypedPlace{ Target::ROM, 0x7E160E, 0x7E160E, false });
        CHECK_FALSE(typed_place("$100-$7E1619", Target::VRAM, 0x10000)); // from one memory into another
    }

    TEST_CASE("what isn't one")
    {
        for (auto text : { "", " ", "hello", "$", "-5", "$7E160E-", "$7E160E+0", "12 bytes", "$7E160E $7E1619", "80:8000", "0x2g00", "$7E160E-$7E1619-3" })
        {
            CAPTURE(text);
            CHECK_FALSE(wram(text));
        }
        CHECK_FALSE(wram(std::string(5000, '1').c_str()));
    }
}
