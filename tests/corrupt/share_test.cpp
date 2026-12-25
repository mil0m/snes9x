#include "doctest/doctest.h"
#include "corrupt/recipe_json.h"
#include "corrupt/share.h"

using namespace corrupt;

TEST_SUITE("sharing")
{
    Recipe sample()
    {
        Recipe r;
        r.name = "Purple Link";
        r.notes = "everything turns purple";
        r.seed = 77;
        r.game = { "ZELDA3", "abc123" };
        Rule rule;
        rule.name = "tint";
        rule.range = { Target::WRAM, 0x0100, 0x01FF };
        rule.region = "palette_shadow";
        rule.op = { .type = OpType::Add, .min = -1, .max = 1 };
        rule.when = { .type = TriggerType::EveryFrames, .every = 30 };
        r.rules = { rule };
        r.pins = { { 0x1234, 0xEA, 0x20, "quiet" } };
        r.anchor_state = "purple-link.anchor.frz";
        return r;
    }

    TEST_CASE("a shared recipe carries its moment and pins, and needs nothing from the sender's library")
    {
        std::vector<uint8_t> moment(70000);
        for (size_t i = 0; i < moment.size(); i++)
            moment[i] = uint8_t(i * 31 + 7);
        auto text = write_shared(sample(), &moment);
        CHECK(text.find("palette_shadow") == std::string::npos); // named areas become plain ranges

        std::string error;
        auto back = read_shared(text, error);
        REQUIRE_MESSAGE(back, error);
        CHECK(back->recipe.name == "Purple Link");
        CHECK(back->recipe.notes == "everything turns purple");
        CHECK(back->recipe.seed == 77);
        REQUIRE(back->recipe.rules.size() == 1);
        CHECK(back->recipe.rules[0].range.first == 0x0100);
        CHECK(back->recipe.rules[0].region.empty());
        CHECK(back->recipe.pins.size() == 1);
        CHECK(back->recipe.game.sha256 == "abc123");
        CHECK(back->recipe.anchor_state.empty()); // the receiver's own file name comes later
        REQUIRE(back->moment);
        CHECK(*back->moment == moment);
    }

    TEST_CASE("without a moment, and odd lengths of base64")
    {
        for (size_t n : { 0, 1, 2, 3, 4, 5 })
        {
            std::vector<uint8_t> bytes(n, 0xAB);
            std::string error;
            auto back = read_shared(write_shared(sample(), n ? &bytes : nullptr), error);
            REQUIRE_MESSAGE(back, error);
            CHECK(back->moment.has_value() == (n > 0));
            if (n)
                CHECK(*back->moment == bytes);
        }
    }

    TEST_CASE("anything else is refused with a reason")
    {
        std::string error;
        CHECK(!read_shared("", error));
        CHECK(!error.empty());
        CHECK(!read_shared(R"({"format":"something else"})", error));
        CHECK(!read_shared(R"({"format":"snes9x-shared-recipe","version":1,"recipe":{"format":1,"rules":[{}]}})", error));
        CHECK(!read_shared(R"({"format":"snes9x-shared-recipe","version":1,"recipe":{"format":1,"rules":[]},"moment":"!!"})", error));
    }

    MemoryTrigger airborne()
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, 0x72, 0x72 };
        t.region = "jump state"; // the sender's name for it
        t.test = TriggerTest::Above;
        t.value = 0;
        return t;
    }

    TEST_CASE("a shared recipe carries the triggers it names, and only those (UX-26)")
    {
        auto recipe = sample();
        recipe.rules[0].when.only_while = "Airborne";
        StrengthMapEntry entry;
        entry.input.trigger = "Swimming";
        recipe.rules[0].strength_map = { entry };
        auto swimming = airborne();
        swimming.region.clear();
        swimming.where = { Target::WRAM, 0x75, 0x76 };
        auto text = write_shared(recipe, nullptr, { { "Airborne", airborne() }, { "Swimming", swimming }, { "Unused", airborne() } });
        CHECK(text.find("jump state") == std::string::npos); // a named area becomes an address
        CHECK(text.find("Unused") == std::string::npos);

        std::string error;
        auto back = read_shared(text, error);
        REQUIRE_MESSAGE(back, error);
        REQUIRE(back->triggers.size() == 2);
        CHECK(back->triggers["Airborne"].region.empty());
        CHECK(same_condition(back->triggers["Airborne"], airborne()));
        CHECK(same_condition(back->triggers["Swimming"], swimming));
        CHECK(back->recipe.rules[0].when.only_while == "Airborne");
    }

    TEST_CASE("without triggers the file is as it was before them, and it reads")
    {
        auto text = write_shared(sample(), nullptr, { { "Airborne", airborne() } }); // the recipe names none
        CHECK(text.find("triggers") == std::string::npos);
        std::string error;
        auto back = read_shared(text, error);
        REQUIRE(back);
        CHECK(back->triggers.empty());
    }

    TEST_CASE("a damaged trigger is left out, the recipe and the others still come")
    {
        const std::string head = R"({"format":"snes9x-shared-recipe","version":1,"recipe":{"format":1,"name":"x","rules":[
            {"name":"a","target":"wram","range":[0,9],"op":{"type":"random"},"when":{"every_frames":1,"while":"Airborne"}},
            {"name":"b","target":"wram","range":[0,9],"op":{"type":"random"},"when":{"every_frames":1,"while":"Low"}}]},"triggers":)";
        std::string error;
        auto one = read_shared(head + R"({"Airborne":{"target":"wram","range":"Lives","above":0},"Low":{"target":"wram","range":[5,5],"below":2},
                                          "Not named":{"target":"wram","range":[6,6],"below":2}}})", error);
        REQUIRE_MESSAGE(one, error);
        CHECK(one->triggers.size() == 1); // not the damaged one, nor one the recipe doesn't name
        CHECK(one->triggers.count("Low"));
        for (auto *broken : { "7", "null", "[]", R"("x")", R"({"Airborne":7})", R"({"Airborne":{"target":"wram","range":[99999999,99999999],"is":1}})" })
        {
            auto back = read_shared(head + broken + "}", error);
            REQUIRE_MESSAGE(back, error);
            CHECK(back->triggers.empty());
        }
    }
}
