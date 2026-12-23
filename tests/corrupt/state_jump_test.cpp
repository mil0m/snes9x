#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/crash_map.h"
#include "corrupt/engine.h"
#include "corrupt/library.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"
#include "corrupt/state_jump.h"

#include <filesystem>
#include <set>
#include <unistd.h>

using namespace corrupt;

namespace
{

// A game mode (one byte: 0, 2, 4; 2 and 4 run the same routine) and four objects (two bytes).
std::vector<StateVariable> game()
{
    StateVariable mode;
    mode.site = 0x1000;
    mode.runs = 500;
    mode.places = { { 0x100, false, 500, {} } };
    mode.values = { { 0, { 100, 0x808000 } }, { 2, { 200, 0x808100 } }, { 4, { 200, 0x808100 } } };
    StateVariable objects;
    objects.site = 0x2000;
    objects.runs = 300;
    for (uint32_t i = 0; i < 4; i++)
        objects.places.push_back({ 0x200 + i * 2, true, 75, {} });
    objects.values = { { 0x0001, { 100, 0x818000 } }, { 0x0105, { 100, 0x818100 } }, { 0x0203, { 100, 0x818200 } } };
    return { mode, objects };
}

Rule jump_rule()
{
    Rule r;
    r.range = { Target::WRAM, 0, 0x1FFFF };
    r.op.type = OpType::StateJump;
    r.when = { TriggerType::EveryFrames };
    r.when.every = 1;
    return r;
}

} // namespace

TEST_CASE("a state jump writes another value held, never one that runs the same routine (#33)")
{
    FakeMemory mem;
    auto targets = state_targets(game(), 0, 0x1FFFF, std::nullopt);
    REQUIRE(targets.size() == 5);
    CHECK_FALSE(targets[0].two);
    CHECK(targets[1].two);
    Rng rng(1);
    std::set<int> seen;
    for (int i = 0; i < 60; i++)
    {
        mem.of(Target::WRAM)[0x100] = 2;
        auto events = apply_state_jump(targets, { 0 }, mem, rng);
        REQUIRE(events.size() == 1);
        seen.insert(events[0].new_value);
    }
    CHECK(seen == std::set<int>{ 0 }); // 4 runs what 2 runs

    seen.clear();
    for (int i = 0; i < 60; i++)
    {
        mem.of(Target::WRAM)[0x200] = 0x05;
        mem.of(Target::WRAM)[0x201] = 0x01;
        apply_state_jump(targets, { 1 }, mem, rng);
        seen.insert(mem.of(Target::WRAM)[0x200] | mem.of(Target::WRAM)[0x201] << 8);
    }
    CHECK(seen == std::set<int>{ 0x0001, 0x0203 });
}

TEST_CASE("a two-byte state is written whole or not at all")
{
    FakeMemory mem;
    auto targets = state_targets(game(), 0x200, 0x201, std::nullopt);
    REQUIRE(targets.size() == 1);
    CHECK(state_targets(game(), 0x200, 0x200, std::nullopt).empty()); // half of it isn't in the range
    HotMask locked;
    locked.add(Target::WRAM, 0x201);
    Rng rng(1);
    CHECK(apply_state_jump(targets, { 0 }, mem, rng, &locked).empty());
}

TEST_CASE("state jumps pick variables evenly, and only slots in play when any are")
{
    auto targets = state_targets(game(), 0, 0x1FFFF, std::nullopt);
    Rng rng(4);
    int mode = 0;
    for (int i = 0; i < 400; i++)
        mode += targets[pick_states(targets, 1, rng)[0]].address == 0x100;
    CHECK(mode > 150); // one slot of five, one variable of two
    CHECK(mode < 250);
    auto third = [](uint32_t a) { return a == 0x204; };
    for (int i = 0; i < 20; i++)
        CHECK(targets[pick_states(targets, 1, rng, third)[0]].address == 0x204);
    CHECK(pick_states(targets, 9, rng, third).size() == 1);
    auto all = pick_states(targets, 9, rng, [](uint32_t) { return false; });
    CHECK(std::set<uint32_t>(all.begin(), all.end()).size() == 5);
    CHECK(state_targets(game(), 0, 0x1FFFF, 0x2000).size() == 4);
}

TEST_CASE("the engine jumps between the states it's given, the same way for the same seed")
{
    auto run = [&](std::vector<StateVariable> known) {
        FakeMemory mem;
        Engine engine;
        engine.set_state_variables([known] { return known; }, {});
        Recipe recipe;
        recipe.seed = 9;
        recipe.rules = { jump_rule() };
        engine.set_recipe(recipe);
        engine.set_active(true);
        std::vector<int> wrote;
        for (int i = 0; i < 30; i++)
            engine.on_frame(mem);
        for (auto &e : engine.event_log())
            wrote.push_back(int(e.write.offset) << 8 | e.write.new_value);
        return std::pair(wrote, engine.aimed_count(0));
    };
    auto [first, count] = run(game());
    CHECK(count == 5);
    CHECK(first.size() > 20);
    CHECK(first == run(game()).first);
    CHECK(run({}).first.empty());
}

TEST_CASE("the recipe keeps a state jump and its jump; work RAM only; words")
{
    Recipe recipe;
    recipe.name = "states";
    recipe.rules = { jump_rule() };
    recipe.rules[0].op.engine = 0x2000;
    auto text = write_recipe(recipe);
    CHECK(text.find("state_jump") != std::string::npos);
    auto back = parse_recipe(text, {});
    REQUIRE(back.recipe);
    CHECK(back.recipe->rules[0].op.type == OpType::StateJump);
    CHECK(back.recipe->rules[0].op.engine == 0x2000u);
    CHECK(describe_rule(recipe.rules[0]).find("another state") != std::string::npos);
    CHECK(describe_strength(recipe.rules[0], 1.0).find("1 state variable") != std::string::npos);

    FakeMemory mem;
    CHECK_FALSE(validate_rule(recipe.rules[0], mem));
    recipe.rules[0].range = { Target::VRAM, 0, 0xFF };
    CHECK(validate_rule(recipe.rules[0], mem));
}

TEST_CASE("the library keeps one state file per person, refuses another ROM's, and nothing in one can throw")
{
    StateLog log;
    for (int i = 0; i < 90; i++)
    {
        StateObservation o;
        uint16_t v = uint16_t(i % 3);
        o.index = 2u * v;
        o.target = 0x808000 + v;
        o.reads = 2;
        o.read[0] = { 0x0100, v, false, true };
        o.read[1] = { 0x0300, uint16_t((i * 37) % 251), false, true }; // unrelated: not written
        log.note(0x1000, o);
    }
    auto file = encode_state_log(log, 0x80000, 0x12345678);
    CHECK(file.find("0x00300") == std::string::npos);
    std::string error;
    auto back = decode_state_log(file, 0x80000, 0x12345678, error);
    REQUIRE(back);
    auto vars = find_state_variables(*back);
    REQUIRE(vars.size() == 1);
    CHECK(vars[0].values.size() == 3);
    CHECK(vars[0].runs == 90);
    CHECK(back->fingerprint() == log.fingerprint());
    CHECK(encode_state_log(*back, 0x80000, 0x12345678) == file);
    CHECK_FALSE(decode_state_log(file, 0x80000, 1, error));
    CHECK_FALSE(decode_state_log(file, 0x40000, 0x12345678, error));

    // Every way of breaking it is refused or read, never thrown.
    for (size_t cut = 0; cut < file.size(); cut += 7)
    {
        decode_state_log(file.substr(0, cut), 0x80000, 0x12345678, error);
        for (const char *in : { "null", "-1", "1e99", "\"x\"", "[]", "{}" })
        {
            auto bad = file;
            bad.replace(cut, 1, in);
            decode_state_log(bad, 0x80000, 0x12345678, error);
        }
    }

    auto root = std::filesystem::temp_directory_path() / ("state-library-test-" + std::to_string(::getpid()));
    std::filesystem::remove_all(root);
    Library lib(root);
    GameId id{ "GAME", "12345678" };
    CHECK(lib.save_state_log(id, "erik", log, 0x80000, 0x12345678).empty());
    auto loaded = lib.load_state_logs(id, "mikael", 0x80000, 0x12345678);
    CHECK(loaded.mine.empty());
    CHECK(find_state_variables(loaded.others).size() == 1);
    std::filesystem::remove_all(root);
}

TEST_CASE("the keeper looks at one jump a call, and only at those with news")
{
    auto teach = [](StateLog &log, uint32_t site, uint32_t place, int values, int times) {
        for (int i = 0; i < times; i++)
        {
            StateObservation o;
            uint16_t v = uint16_t(i % values);
            o.index = 2u * v;
            o.target = 0x808000 + v;
            o.reads = 1;
            o.read[0] = { place, v, false, true };
            log.note(site, o);
        }
    };
    StateLogs loaded;
    teach(loaded.others, 0x1000, 0x100, 3, 90); // someone else's
    StateLogKeeper keeper;
    keeper.reset(std::move(loaded));
    REQUIRE(keeper.variables().size() == 1); // at once, for what's loaded

    teach(keeper.mine(), 0x1000, 0x100, 5, 200); // the same jump, more states
    teach(keeper.mine(), 0x2000, 0x200, 3, 400);
    int changed = 0, calls = 0;
    for (; calls < int(StateLogKeeper::kLookEveryFrames) + 3; calls++)
        changed += keeper.look();
    CHECK(changed == 2); // two jumps, two frames
    REQUIRE(keeper.variables().size() == 2);
    CHECK(keeper.variables()[0].site == 0x2000); // busiest first
    CHECK(keeper.variables()[1].runs == 290);    // both logs
    CHECK(keeper.variables()[1].values.size() == 5);
    for (; calls < 3 * int(StateLogKeeper::kLookEveryFrames); calls++)
        CHECK_FALSE(keeper.look()); // nothing new

    auto marks = state_marks(keeper.variables(), 0x300);
    CHECK(marks[0x100] == 1);
    CHECK(marks[0x101] == 0);
    CHECK(states_at(keeper.variables(), 0x200).size() == 1);
    CHECK(states_at(keeper.variables(), 0x201).empty());
}
