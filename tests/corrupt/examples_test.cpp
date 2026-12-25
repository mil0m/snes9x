#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/recipe_json.h"
#include "corrupt/share.h"

#include <filesystem>
#include <fstream>
#include <sstream>

// The starter recipes shipped in the app must always parse.
TEST_CASE("every bundled example recipe is valid")
{
    int count = 0;
    for (auto &file : std::filesystem::directory_iterator(CORRUPT_EXAMPLES_DIR))
    {
        if (file.path().extension() != ".json")
            continue;
        std::ifstream in(file.path());
        std::stringstream text;
        text << in.rdbuf();
        auto result = corrupt::parse_recipe(text.str(), {});
        CHECK_MESSAGE(result.recipe.has_value(), file.path().filename().string() << ": "
                                                     << (result.errors.empty() ? "" : result.errors[0]));
        count++;
    }
    CHECK(count >= 6);
}

// The app bundles the starters through a Qt resource file; one left out there never shows up.
TEST_CASE("every example recipe is bundled with the app, and so is the guide")
{
    std::ifstream in(std::string(CORRUPT_EXAMPLES_DIR) + "/../../../qt/src/resources/corruption_examples.qrc");
    std::stringstream qrc;
    qrc << in.rdbuf();
    REQUIRE(!qrc.str().empty());
    for (auto &file : std::filesystem::directory_iterator(CORRUPT_EXAMPLES_DIR))
        if (file.path().extension() == ".json")
            CHECK_MESSAGE(qrc.str().find("alias=\"" + file.path().filename().string() + "\"") != std::string::npos,
                          file.path().filename().string() << " is missing from corruption_examples.qrc");
    CHECK(qrc.str().find("GUIDE.md") != std::string::npos);
}

// Examples for one game, each in a folder with the game's triggers, and beside each the same as
// a shared recipe to Import, which brings the triggers along (UX-26). Not starters in the app:
// they mean something in that game only.
TEST_CASE("every game's example recipe is valid and finds its triggers beside it")
{
    auto read = [](const std::filesystem::path &path) {
        std::ifstream in(path);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    };
    int count = 0;
    for (auto &game : std::filesystem::directory_iterator(CORRUPT_EXAMPLES_DIR))
    {
        if (!game.is_directory())
            continue;
        auto triggers = corrupt::parse_triggers(read(game.path() / "triggers.json"), {});
        CHECK_MESSAGE(triggers.errors.empty(), (triggers.errors.empty() ? "" : triggers.errors[0]));
        for (auto &file : std::filesystem::directory_iterator(game.path()))
        {
            if (file.path().extension() != ".json" || file.path().filename() == "triggers.json")
                continue;
            auto result = corrupt::parse_recipe(read(file.path()), {});
            REQUIRE_MESSAGE(result.recipe.has_value(), file.path().filename().string()
                                                           << ": " << (result.errors.empty() ? "" : result.errors[0]));
            for (auto &rule : result.recipe->rules)
            {
                if (!rule.when.only_while.empty())
                    CHECK(triggers.triggers.count(rule.when.only_while));
                for (auto &entry : rule.strength_map)
                    if (!entry.input.trigger.empty())
                        CHECK(triggers.triggers.count(entry.input.trigger));
            }
            auto shared = file.path();
            shared.replace_extension(".s9xrecipe");
            CHECK_MESSAGE(read(shared) == corrupt::write_shared(*result.recipe, nullptr, triggers.triggers),
                          shared.filename().string() << " isn't what sharing the recipe writes");
            count++;
        }
    }
    CHECK(count >= 1);
}

// Erik's example (memory triggers, M5), with the values $7E0072 was seen to hold in the game.
TEST_CASE("Mario in the air: the picture falls apart in a jump and is whole again on the ground")
{
    using namespace corrupt;
    auto read = [](const char *name) {
        std::ifstream in(std::string(CORRUPT_EXAMPLES_DIR) + "/super-mario-world/" + name);
        std::stringstream text;
        text << in.rdbuf();
        return text.str();
    };
    auto recipe = parse_recipe(read("mario-in-the-air.json"), {}).recipe;
    REQUIRE(recipe.has_value());
    FakeMemory mem;
    for (uint32_t o = 0; o < mem.size(Target::VRAM); o++)
        mem.write(Target::VRAM, o, uint8_t(o * 31 + (o >> 8)));
    auto off = [&] {
        size_t n = 0;
        for (uint32_t o = 0; o < mem.size(Target::VRAM); o++)
            n += mem.read(Target::VRAM, o) != uint8_t(o * 31 + (o >> 8));
        return n;
    };
    Engine engine;
    engine.set_memory_triggers(parse_triggers(read("triggers.json"), {}).triggers);
    engine.set_recipe(*recipe);
    engine.set_active(true);
    auto frames = [&](uint8_t state, int n) {
        mem.write(Target::WRAM, 0x72, state);
        for (int i = 0; i < n; i++)
            engine.on_frame(mem);
    };

    frames(0x00, 120);
    CHECK(off() == 0); // nothing happens on the ground
    size_t before = 0;
    for (uint8_t state : { 0x0B, 0x0C, 0x24 }) // up, up at full speed, down: all of the jump
    {
        frames(state, 20);
        CHECK(off() > before);
        before = off();
    }
    frames(0x00, 15);
    CHECK(off() < before); // healing, not healed at once
    CHECK(off() > 0);
    frames(0x00, 20);
    CHECK(off() == 0); // 60 frames up, whole again within 35
}
