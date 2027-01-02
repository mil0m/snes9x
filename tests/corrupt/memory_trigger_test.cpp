#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/library.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule_text.h"

#include <chrono>
#include <fstream>

using namespace corrupt;
namespace fs = std::filesystem;

namespace
{
MemoryTrigger airborne()
{
    MemoryTrigger t;
    t.where = { Target::WRAM, 0x72, 0x72 };
    t.bit = 3;
    t.test = TriggerTest::Is;
    t.value = 1;
    return t;
}

// Adds 1 to wram 0x10 every frame it fires.
Rule counter(const std::string &gate, bool not_gate = false)
{
    Rule r;
    r.name = "count";
    r.range = { Target::WRAM, 0x10, 0x10 };
    r.op = { .type = OpType::Add, .min = 1, .max = 1 };
    r.when = { .type = TriggerType::EveryFrames, .every = 1 };
    r.when.only_while = gate;
    r.when.only_while_not = not_gate;
    return r;
}

Recipe recipe_of(std::vector<Rule> rules)
{
    Recipe r;
    r.name = "gated";
    r.seed = 9;
    r.rules = std::move(rules);
    return r;
}

struct TempDir
{
    fs::path path;
    TempDir()
    {
        auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = fs::temp_directory_path() / ("corrupt-trigger-test-" + std::to_string(stamp));
        fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
};
const GameId kGame{ "SUPER MARIOWORLD", "a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90", "b19ed489" };
} // namespace

TEST_SUITE("memory triggers (#90)")
{
    TEST_CASE("a bit: true while that bit is as asked, whatever the other bits hold")
    {
        FakeMemory mem;
        auto t = airborne();
        CHECK(!trigger_true(t, mem));
        mem.of(Target::WRAM)[0x72] = 0x08;
        CHECK(trigger_true(t, mem));
        CHECK(trigger_reads(t, mem) == 1u);
        mem.of(Target::WRAM)[0x72] = 0xF7; // every bit but it
        CHECK(!trigger_true(t, mem));
        t.value = 0; // "is off"
        CHECK(trigger_true(t, mem));
    }

    TEST_CASE("a byte and two bytes: is, above, below")
    {
        FakeMemory mem;
        MemoryTrigger lives;
        lives.where = { Target::WRAM, 0x100, 0x100 };
        lives.test = TriggerTest::Below;
        lives.value = 2;
        mem.of(Target::WRAM)[0x100] = 3;
        CHECK(!trigger_true(lives, mem));
        mem.of(Target::WRAM)[0x100] = 1;
        CHECK(trigger_true(lives, mem));

        MemoryTrigger money;
        money.where = { Target::WRAM, 0x200, 0x201 };
        money.test = TriggerTest::Above;
        money.value = 999;
        mem.of(Target::WRAM)[0x200] = 0xE8; // 1000, low byte first
        mem.of(Target::WRAM)[0x201] = 0x03;
        CHECK(trigger_reads(money, mem) == 1000u);
        CHECK(trigger_true(money, mem));
        money.test = TriggerTest::Is;
        CHECK(!trigger_true(money, mem));
        money.value = 1000;
        CHECK(trigger_true(money, mem));
    }

    TEST_CASE("a place outside the memory is never true, and validation says what is wrong")
    {
        FakeMemory mem;
        MemoryTrigger t;
        t.where = { Target::OAM, 0x400, 0x400 };
        t.test = TriggerTest::Is;
        t.value = 0;
        CHECK(!trigger_true(t, mem));
        CHECK(!trigger_reads(t, mem));
        CHECK(validate_memory_trigger(t, mem));

        auto ok = airborne();
        CHECK(!validate_memory_trigger(ok, mem));
        ok.value = 2; // a bit holds 0 or 1
        CHECK(validate_memory_trigger(ok, mem));
        ok = airborne();
        ok.bit = 8;
        CHECK(validate_memory_trigger(ok, mem));
        ok = airborne();
        ok.where.last = 0x74; // three bytes
        CHECK(validate_memory_trigger(ok, mem));
        MemoryTrigger byte;
        byte.where = { Target::WRAM, 5, 5 };
        byte.value = 256;
        CHECK(validate_memory_trigger(byte, mem));
    }

    TEST_CASE("in words")
    {
        CHECK(describe_memory_trigger(airborne()) == "wram 0x00072 bit 3 is 1");
        MemoryTrigger lives;
        lives.where = { Target::WRAM, 0x100, 0x100 };
        lives.region = "Lives";
        lives.test = TriggerTest::Below;
        lives.value = 2;
        CHECK(describe_memory_trigger(lives) == "wram Lives is below 2");
        CHECK(single_bit(0x08) == 3);
        CHECK(single_bit(0x0C) == -1);
        CHECK(single_bit(0xFF) == -1);
    }

    TEST_CASE("triggers.json: written and read back the same, a named area as the place")
    {
        Regions regions;
        regions["Lives"] = Region(Target::WRAM, 0x100, 0x100);
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 0x08;
        regions["Air flag"] = flag;

        MemoryTriggers all;
        all["Airborne"] = airborne();
        MemoryTrigger low;
        low.where = regions["Lives"];
        low.region = "Lives";
        low.test = TriggerTest::Below;
        low.value = 2;
        all["Nearly dead"] = low;
        std::string text = write_triggers(all, { { "Airborne", "from SMW Central's map" } });
        CHECK(text.find("\"bit\": 3") != std::string::npos);
        CHECK(text.find("\"range\": \"Lives\"") != std::string::npos);

        auto back = parse_triggers(text, regions);
        CHECK(back.errors.empty());
        REQUIRE(back.triggers.size() == 2);
        CHECK(back.triggers["Airborne"].bit == 3);
        CHECK(back.triggers["Airborne"].where.first == 0x72u);
        CHECK(back.triggers["Nearly dead"].region == "Lives");
        CHECK(back.triggers["Nearly dead"].test == TriggerTest::Below);
        CHECK(back.notes["Airborne"] == "from SMW Central's map");
        CHECK(write_triggers(back.triggers, back.notes) == text);

        // A trigger on a named bit reads that bit.
        auto named = parse_triggers(R"({"format":1,"triggers":{"Up":{"range":"Air flag","is":1}}})", regions);
        CHECK(named.errors.empty());
        REQUIRE(named.triggers.count("Up"));
        CHECK(named.triggers["Up"].bit == 3);
    }

    TEST_CASE("triggers.json: what is wrong is said, and the good entries still load")
    {
        auto r = parse_triggers(R"({"format":1,"triggers":{
            "Good":{"target":"wram","range":["0x10","0x10"],"is":5},
            "Two tests":{"target":"wram","range":["0x10","0x10"],"is":5,"above":1},
            "No test":{"target":"wram","range":["0x10","0x10"]},
            "Wide":{"target":"wram","range":["0x10","0x13"],"is":5},
            "Bad bit":{"target":"wram","range":["0x10","0x10"],"bit":9,"is":1},
            "Big":{"target":"wram","range":["0x10","0x10"],"is":300},
            "Gone":{"range":"Nowhere","is":1}}})",
                                {});
        CHECK(r.triggers.size() == 1);
        CHECK(r.triggers.count("Good"));
        CHECK(r.errors.size() == 6);
        CHECK(!parse_triggers("nonsense", {}).errors.empty());
        CHECK(!parse_triggers("{}", {}).errors.empty());
    }

    TEST_CASE("one of several values: a list with ranges, true for any of them (UX-39)")
    {
        FakeMemory mem;
        MemoryTrigger t;
        t.where = { Target::WRAM, 0x72, 0x72 };
        t.test = TriggerTest::AnyOf;
        CHECK(validate_memory_trigger(t, mem)); // nothing listed
        t.values = { { 0x0B, 0x0B }, { 0x0F, 0x13 } };
        CHECK(!validate_memory_trigger(t, mem));
        for (int v = 0; v < 256; v++)
        {
            mem.of(Target::WRAM)[0x72] = uint8_t(v);
            CHECK(trigger_true(t, mem) == (v == 0x0B || (v >= 0x0F && v <= 0x13)));
        }
        CHECK(describe_memory_trigger(t) == "wram 0x00072 is one of $0B, $0F-$13");
        auto other = t;
        other.values = { { 0x13, 0x0F }, { 0x0B, 0x0B } };
        CHECK(same_condition(t, other)); // in another order
        other.values.pop_back();
        CHECK(!same_condition(t, other));
        t.values.push_back({ 0x100, 0x100 }); // past a byte
        CHECK(validate_memory_trigger(t, mem));
        t.values = { { 1, 1 } };
        t.bit = 3;
        CHECK(validate_memory_trigger(t, mem));
    }

    TEST_CASE("a list of values as people type it (UX-39)")
    {
        auto as = [](const char *text) {
            auto v = typed_values(text);
            return v ? values_text(*v) : std::string("no");
        };
        CHECK(as("$0B, $0C") == "$0B, $0C");
        CHECK(as("#$0B #$0F-#$13") == "$0B, $0F-$13"); // a RAM map's way
        CHECK(as(" 11,12 , 15 - 19 ") == "$0B, $0C, $0F-$13");
        CHECK(as("0x13-0x0F,11,11") == "$0B, $0F-$13");
        CHECK(as("$1234") == "$1234");
        CHECK(as("0B") == "no"); // hex without saying so
        CHECK(as("") == "no");
        CHECK(as("  ,") == "no");
        CHECK(as("5-") == "no");
        CHECK(as("$") == "no");
        CHECK(as("70000") == "no");
        CHECK(as("5;6") == "no");
    }

    TEST_CASE("triggers.json: a list of values, and what is wrong with one (UX-39)")
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, 0x100, 0x100 };
        t.test = TriggerTest::AnyOf;
        t.values = { { 11, 11 }, { 15, 19 } };
        auto text = write_triggers({ { "Loading", t } });
        auto back = parse_triggers(text, {});
        CHECK(back.errors.empty());
        REQUIRE(back.triggers.count("Loading"));
        CHECK(same_condition(back.triggers["Loading"], t));
        CHECK(write_triggers(back.triggers) == text);
        auto bad = [](const std::string &list) {
            auto r = parse_triggers(R"({"triggers":{"A":{"target":"wram","range":["0x10","0x10"],)" + list + "}}}", {});
            return r.triggers.empty() && !r.errors.empty();
        };
        CHECK(!bad("\"any_of\": [1, 2]"));
        CHECK(bad("\"any_of\": []"));
        CHECK(bad("\"any_of\": 3"));
        CHECK(bad("\"any_of\": [\"x\"]"));
        CHECK(bad("\"any_of\": [[1, 2, 3]]"));
        CHECK(bad("\"any_of\": [300]"));
        CHECK(bad("\"any_of\": [1], \"is\": 1"));
    }

    TEST_CASE("the library keeps a game's triggers beside its areas")
    {
        TempDir tmp;
        Library lib(tmp.path);
        std::vector<std::string> errors;
        CHECK(lib.load_triggers(kGame, errors).empty());
        CHECK(lib.set_trigger(kGame, "Airborne", airborne()).empty());
        CHECK(fs::exists(lib.game_dir(kGame) / "triggers.json"));
        REQUIRE(lib.set_region(kGame, "Lives", Region(Target::WRAM, 0x100, 0x100)).empty());
        MemoryTrigger low;
        low.where = { Target::WRAM, 0x100, 0x100 };
        low.region = "Lives";
        low.test = TriggerTest::Below;
        low.value = 2;
        CHECK(lib.set_trigger(kGame, "Nearly dead", low).empty());
        auto all = lib.load_triggers(kGame, errors);
        CHECK(errors.empty());
        CHECK(all.size() == 2);
        // The area moves: the trigger reads where it is now.
        REQUIRE(lib.set_region(kGame, "Lives", Region(Target::WRAM, 0x180, 0x180)).empty());
        CHECK(lib.load_triggers(kGame, errors)["Nearly dead"].where.first == 0x180u);

        CHECK_FALSE(lib.set_trigger(kGame, "bad!", airborne()).empty());
        auto wide = airborne();
        wide.where.last = 0x80;
        CHECK_FALSE(lib.set_trigger(kGame, "Wide", wide).empty());
        CHECK(lib.delete_trigger(kGame, "Airborne").empty());
        CHECK_FALSE(lib.delete_trigger(kGame, "Airborne").empty());
        CHECK(lib.load_triggers(kGame, errors).size() == 1);
    }

    TEST_CASE("a renamed trigger takes the recipes that name it along; a deleted one leaves them (UX-25)")
    {
        TempDir tmp;
        Library lib(tmp.path);
        std::vector<std::string> errors;
        REQUIRE(lib.set_trigger(kGame, "Airborne", airborne()).empty());
        REQUIRE(lib.set_trigger(kGame, "Nearly dead", airborne()).empty());
        auto save = [&](const std::string &name, Rule rule) {
            Recipe r = recipe_of({ rule });
            r.name = name;
            r.game = kGame;
            auto saved = lib.save_recipe(kGame, r);
            REQUIRE(saved.error.empty());
            return saved.path;
        };
        Rule mapped = counter("");
        StrengthMapEntry up;
        up.input.trigger = "Airborne";
        mapped.strength_map = { up };
        auto gate = save("gate", counter("Airborne", true));
        auto map = save("map", mapped);
        auto other = save("other", counter("Nearly dead"));
        CHECK(lib.recipes_using_trigger(kGame, "Airborne") == std::vector<std::string>{ "gate", "map" });
        auto text_of = [](const fs::path &p) {
            std::ifstream in(p, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(in), {});
        };
        auto other_was = text_of(other);

        CHECK_FALSE(lib.rename_trigger(kGame, "Swimming", "Wet").error.empty()); // no such trigger
        CHECK_FALSE(lib.rename_trigger(kGame, "Airborne", "Nearly dead").error.empty()); // taken
        CHECK_FALSE(lib.rename_trigger(kGame, "Airborne", "bad!").error.empty());
        CHECK(lib.recipes_using_trigger(kGame, "Airborne").size() == 2); // nothing half done

        auto change = lib.rename_trigger(kGame, "Airborne", "In the air");
        CHECK(change.error.empty());
        CHECK(change.recipes.size() == 2);
        auto all = lib.load_triggers(kGame, errors);
        CHECK(all.count("In the air"));
        CHECK_FALSE(all.count("Airborne"));
        CHECK(all["In the air"].bit == 3);
        CHECK(lib.recipes_using_trigger(kGame, "Airborne").empty());
        CHECK(lib.recipes_using_trigger(kGame, "In the air") == std::vector<std::string>{ "gate", "map" });
        CHECK(text_of(gate).find("\"while_not\": \"In the air\"") != std::string::npos);
        CHECK(text_of(other) == other_was);

        auto map_was = text_of(map);
        CHECK(lib.delete_trigger(kGame, "In the air").empty());
        CHECK(text_of(map) == map_was);
        CHECK(lib.recipes_using_trigger(kGame, "In the air").size() == 2); // they still name it
    }

    TEST_CASE("a rename keeps the trigger's note")
    {
        TempDir tmp;
        Library lib(tmp.path);
        REQUIRE(lib.set_trigger(kGame, "Airborne", airborne()).empty());
        std::ofstream(lib.game_dir(kGame) / "triggers.json")
            << write_triggers({ { "Airborne", airborne() } }, { { "Airborne", "from SMW Central's map" } });
        CHECK(lib.rename_trigger(kGame, "Airborne", "In the air").error.empty());
        std::ifstream in(lib.game_dir(kGame) / "triggers.json", std::ios::binary);
        auto back = parse_triggers(std::string(std::istreambuf_iterator<char>(in), {}), {});
        CHECK(back.notes["In the air"] == "from SMW Central's map");
    }

    TEST_CASE("the running recipe follows a rename: gates and strength maps")
    {
        FakeMemory mem;
        Engine e;
        Rule mapped = counter("");
        StrengthMapEntry up;
        up.input.trigger = "Airborne";
        mapped.strength_map = { up };
        e.set_recipe(recipe_of({ counter("Airborne"), mapped, counter("Other") }));
        e.set_memory_triggers({ { "In the air", airborne() }, { "Other", airborne() } });
        CHECK(e.missing_triggers() == std::vector<std::string>{ "Airborne" });
        e.rename_trigger("Airborne", "In the air");
        CHECK(e.missing_triggers().empty());
        CHECK(e.recipe().rules[0].when.only_while == "In the air");
        CHECK(e.recipe().rules[1].strength_map[0].input.trigger == "In the air");
        CHECK(e.recipe().rules[2].when.only_while == "Other");
        CHECK(uses_trigger(e.recipe(), "In the air"));
        CHECK_FALSE(uses_trigger(e.recipe(), "Airborne"));
    }

    TEST_CASE("an address as RAM maps give it, or as the app shows it")
    {
        for (auto text : { "$7E0072", "7E0072", "7e:0072", "$7E:0072", "0x00072", "$72", "114", " 0x7E0072 " })
        {
            CAPTURE(text);
            CHECK(typed_address(text, Target::WRAM) == 0x72u);
        }
        CHECK(typed_address("$7F1234", Target::WRAM) == 0x11234u);
        CHECK(typed_address("7F:1234", Target::WRAM) == 0x11234u);
        CHECK(typed_address("00:0072", Target::WRAM) == 0x72u); // the same bytes, seen from bank 0
        for (auto text : { "", "$", "0x", "xyz", "7E:", ":0072", "7E:00721", "7D:0072", "00:2100", "-5", "$800000" })
        {
            CAPTURE(text);
            CHECK_FALSE(typed_address(text, Target::WRAM));
        }
        CHECK(typed_address("$0123", Target::VRAM) == 0x123u);
        CHECK_FALSE(typed_address("$7E0072", Target::VRAM)); // past its end
        CHECK_FALSE(typed_address("7E:0072", Target::VRAM));
    }

    TEST_CASE("a rule gated on a trigger fires only in frames where it is true")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ counter("Airborne") }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        for (int i = 0; i < 10; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 0); // on the ground
        mem.of(Target::WRAM)[0x72] = 0x08;
        for (int i = 0; i < 7; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 7);
        mem.of(Target::WRAM)[0x72] = 0x00;
        for (int i = 0; i < 10; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 7);
        CHECK(e.missing_triggers().empty());
    }

    TEST_CASE("while not: the other frames")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ counter("Airborne", true) }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        for (int i = 0; i < 4; i++)
            e.on_frame(mem);
        mem.of(Target::WRAM)[0x72] = 0x08;
        for (int i = 0; i < 4; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 4);
    }

    TEST_CASE("a trigger the game doesn't have: the rule never fires, either way, and the engine says which")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ counter("Swimming"), counter("Swimming", true), counter("") }));
        e.set_active(true);
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 5); // only the rule without a gate
        CHECK(e.missing_triggers() == std::vector<std::string>{ "Swimming" });
    }

    TEST_CASE("the gate keeps the rule's own timing: a button only answers while the trigger is true")
    {
        FakeMemory mem;
        Engine e;
        Rule key = counter("Airborne");
        key.when.type = TriggerType::Hotkey;
        key.when.hotkey = 2;
        e.set_recipe(recipe_of({ key }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        e.press_hotkey(2);
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 0);
        mem.of(Target::WRAM)[0x72] = 0x08;
        e.on_frame(mem); // true, but no press
        CHECK(mem.of(Target::WRAM)[0x10] == 0);
        e.press_hotkey(2);
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 1);
    }

    TEST_CASE("every rule sees the trigger as the frame started, whatever an earlier rule writes")
    {
        FakeMemory mem;
        Engine e;
        // The first rule clears the flag's byte every frame; the second is gated on the flag.
        Rule clear;
        clear.name = "clear";
        clear.range = { Target::WRAM, 0x72, 0x72 };
        clear.op = { .type = OpType::Fill, .value = 0 };
        clear.when = { .type = TriggerType::EveryFrames, .every = 1 };
        e.set_recipe(recipe_of({ clear, counter("Airborne") }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        mem.of(Target::WRAM)[0x72] = 0x08; // the game set it during the frame before
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x72] == 0);
        CHECK(mem.of(Target::WRAM)[0x10] == 1);
        e.on_frame(mem); // now it reads as cleared
        CHECK(mem.of(Target::WRAM)[0x10] == 1);
    }

    TEST_CASE("a gated random rule replays the same when the trigger is true at the same frames")
    {
        auto run = [](bool gated_frames_differ) {
            FakeMemory mem;
            Engine e;
            Rule noise;
            noise.name = "noise";
            noise.range = { Target::WRAM, 0x1000, 0x1FFF };
            noise.op = { .type = OpType::Random, .min = 0, .max = 255 };
            noise.when = { .type = TriggerType::ChancePerFrame, .chance = 0.5 };
            noise.when.only_while = "Airborne";
            noise.count = 4;
            e.set_recipe(recipe_of({ noise }));
            e.set_memory_triggers({ { "Airborne", airborne() } });
            e.set_active(true);
            for (int i = 0; i < 300; i++)
            {
                mem.of(Target::WRAM)[0x72] = (i / 20) % 2 ? 0x08 : 0x00;
                if (gated_frames_differ && i == 150)
                    mem.of(Target::WRAM)[0x72] ^= 0x08;
                e.on_frame(mem);
            }
            mem.of(Target::WRAM)[0x72] = 0;
            return mem.bytes;
        };
        CHECK(run(false) == run(false));
        CHECK(run(false) != run(true));
    }

    TEST_CASE("a rollback restores a gated rule like any other: the same frames again give the same bytes")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ counter("Airborne") }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        mem.of(Target::WRAM)[0x72] = 0x08;
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        auto snap = e.snapshot();
        auto bytes = mem.bytes;
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        auto after = mem.bytes;
        e.restore(snap);
        mem.bytes = bytes;
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        CHECK(mem.bytes == after);
    }

    TEST_CASE("when it turns true: once each time, not every frame it is true (UX-38)")
    {
        FakeMemory mem;
        Engine engine;
        engine.set_memory_triggers({ { "Airborne", airborne() } });
        auto up = counter(""), down = counter("");
        up.when = { .type = TriggerType::TurnsTrue, .turns = "Airborne" };
        down.when = { .type = TriggerType::TurnsFalse, .turns = "Airborne" };
        down.range = { Target::WRAM, 0x11, 0x11 };
        engine.set_recipe(recipe_of({ up, down }));
        engine.set_active(true);
        auto &ram = mem.of(Target::WRAM);
        auto play = [&](bool air, int frames) {
            ram[0x72] = air ? 0x08 : 0;
            for (int i = 0; i < frames; i++)
                engine.on_frame(mem);
        };
        play(false, 5);
        CHECK(ram[0x10] == 0);
        CHECK(ram[0x11] == 0);
        play(true, 1);
        CHECK(ram[0x10] == 1); // the very frame
        play(true, 20);
        CHECK(ram[0x10] == 1);
        CHECK(ram[0x11] == 0);
        play(false, 20);
        CHECK(ram[0x11] == 1);
        play(true, 3);
        CHECK(ram[0x10] == 2);
    }

    TEST_CASE("a trigger already true as the run starts, or as the rule is added, hasn't turned (UX-38)")
    {
        FakeMemory mem;
        Engine engine;
        engine.set_memory_triggers({ { "Airborne", airborne() } });
        auto rule = counter("");
        rule.when = { .type = TriggerType::TurnsTrue, .turns = "Airborne" };
        mem.of(Target::WRAM)[0x72] = 0x08;
        engine.set_recipe(recipe_of({}));
        engine.set_active(true);
        engine.on_frame(mem);
        engine.add_rule(rule);
        for (int i = 0; i < 5; i++)
            engine.on_frame(mem);
        engine.set_active(false);
        engine.set_active(true); // the run again, with it in from the start
        for (int i = 0; i < 5; i++)
            engine.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 0);
        // One the game doesn't have never turns, and is named as missing.
        engine.set_memory_triggers({});
        mem.of(Target::WRAM)[0x72] = 0;
        engine.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x10] == 0);
        CHECK(engine.missing_triggers() == std::vector<std::string>{ "Airborne" });
    }

    TEST_CASE("a rollback to the frame before it turned fires it again; a look ahead leaves it be (UX-38)")
    {
        FakeMemory mem;
        Engine engine;
        engine.set_memory_triggers({ { "Airborne", airborne() } });
        auto rule = counter("");
        rule.when = { .type = TriggerType::TurnsTrue, .turns = "Airborne" };
        engine.set_recipe(recipe_of({ rule }));
        engine.set_active(true);
        auto &ram = mem.of(Target::WRAM);
        engine.on_frame(mem);
        auto snap = engine.snapshot();
        ram[0x72] = 0x08;
        CHECK(engine.preview_next(mem).size() == 1);
        CHECK(engine.preview_next(mem).size() == 1);
        auto ahead = engine.fork();
        engine.swap_timeline(ahead);
        auto kept = ram;
        engine.on_frame(mem);
        CHECK(ram[0x10] == 1);
        ram = kept; // as a test ahead puts it back
        engine.swap_timeline(ahead);
        engine.on_frame(mem);
        CHECK(ram[0x10] == 1);
        engine.on_frame(mem);
        CHECK(ram[0x10] == 1);
        engine.restore(snap);
        engine.on_frame(mem);
        CHECK(ram[0x10] == 2);
    }

    TEST_CASE("the recipe file and the words for when it turns (UX-38)")
    {
        auto rule = counter("");
        rule.when = { .type = TriggerType::TurnsFalse, .turns = "Airborne" };
        rule.when.window = FrameWindow{ 10, 20 };
        auto text = write_recipe(recipe_of({ rule }));
        CHECK(text.find("\"turns_false\": \"Airborne\"") != std::string::npos);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].when.type == TriggerType::TurnsFalse);
        CHECK(back.recipe->rules[0].when.turns == "Airborne");
        CHECK(back.recipe->rules[0].when.window);
        CHECK(describe_trigger(rule.when) == "when Airborne turns false, frames 10-20");
        CHECK(uses_trigger(*back.recipe, "Airborne"));
        CHECK(!uses_trigger(*back.recipe, ""));
        rename_trigger_in(*back.recipe, "Airborne", "In the air");
        CHECK(back.recipe->rules[0].when.turns == "In the air");

        auto bad = [&](const std::string &when) {
            auto t = text;
            t.replace(t.find("\"turns_false\": \"Airborne\""), 25, when);
            return !parse_recipe(t, {}).recipe;
        };
        CHECK(bad("\"turns_true\": 3"));
        CHECK(bad("\"turns_true\": \"\""));
        CHECK(bad("\"turns_true\": \"A\", \"while\": \"B\"")); // two triggers in one condition
        CHECK(bad("\"turns_true\": \"A\", \"every_frames\": 3"));
    }

    TEST_CASE("the recipe file: while and while_not in a rule's when")
    {
        Recipe r = recipe_of({ counter("Airborne"), counter("Airborne", true), counter("") });
        std::string text = write_recipe(r);
        CHECK(text.find("\"while\": \"Airborne\"") != std::string::npos);
        CHECK(text.find("\"while_not\": \"Airborne\"") != std::string::npos);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].when.only_while == "Airborne");
        CHECK(!back.recipe->rules[0].when.only_while_not);
        CHECK(back.recipe->rules[1].when.only_while_not);
        CHECK(back.recipe->rules[2].when.only_while.empty());
        CHECK(write_recipe(*back.recipe) == text);

        auto both = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x10","0x10"],
            "op":{"type":"random"},"when":{"every_frames":1,"while":"A","while_not":"B"}}]})",
                                 {});
        CHECK(!both.recipe);
        auto at_load = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x10","0x10"],
            "op":{"type":"random"},"when":{"at_load":true,"while":"A"}}]})",
                                    {});
        CHECK(!at_load.recipe);
    }

    TEST_CASE("a rule in words says its gate")
    {
        CHECK(describe_trigger(counter("Airborne").when) == "every frame, while Airborne");
        CHECK(describe_trigger(counter("Airborne", true).when) == "every frame, while not Airborne");
    }
}

TEST_SUITE("places of some bits (#90)")
{
    Rule on_bit(Op op)
    {
        Rule r;
        r.name = "flag";
        r.range = { Target::WRAM, 0x72, 0x72 };
        r.bits = 0x08;
        r.op = op;
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        return r;
    }

    TEST_CASE("a fill on one bit sets that bit and leaves the other seven")
    {
        FakeMemory mem;
        mem.of(Target::WRAM)[0x72] = 0xA1;
        Engine e;
        e.set_recipe(recipe_of({ on_bit({ .type = OpType::Fill, .value = 0xFF }) }));
        e.set_active(true);
        e.on_frame(mem);
        CHECK(mem.of(Target::WRAM)[0x72] == 0xA9);
        REQUIRE(e.event_log().size() == 1);
        CHECK(e.event_log()[0].write.old_value == 0xA1);
        CHECK(e.event_log()[0].write.new_value == 0xA9); // what landed, not what the op drew
        e.on_frame(mem); // already set: nothing changes, nothing is logged
        CHECK(e.event_log().size() == 1);
    }

    TEST_CASE("a freeze on one bit holds the bit while the game changes the rest")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ on_bit({ .type = OpType::Freeze, .value = 0x00 }) }));
        e.set_active(true);
        for (int i = 0; i < 20; i++)
        {
            mem.of(Target::WRAM)[0x72] = uint8_t(i * 37 + 8); // the game writes the whole byte
            e.on_frame(mem);
            CHECK((mem.of(Target::WRAM)[0x72] & 0x08) == 0);
            CHECK((mem.of(Target::WRAM)[0x72] & 0xF7) == (uint8_t(i * 37 + 8) & 0xF7));
        }
    }

    TEST_CASE("random values on a few bits never reach the others")
    {
        FakeMemory mem;
        std::fill(mem.of(Target::WRAM).begin(), mem.of(Target::WRAM).begin() + 0x100, uint8_t(0x55));
        Engine e;
        Rule r = on_bit({ .type = OpType::Random, .min = 0, .max = 255 });
        r.range = { Target::WRAM, 0, 0xFF };
        r.bits = 0x0C;
        r.count = 64;
        e.set_recipe(recipe_of({ r }));
        e.set_active(true);
        for (int i = 0; i < 50; i++)
            e.on_frame(mem);
        bool changed = false;
        for (int i = 0; i < 0x100; i++)
        {
            uint8_t v = mem.of(Target::WRAM)[size_t(i)];
            CHECK((v & 0xF3) == (0x55 & 0xF3));
            changed |= v != 0x55;
        }
        CHECK(changed);
        for (auto &ev : e.event_log())
            CHECK(((ev.write.old_value ^ ev.write.new_value) & 0xF3) == 0);
    }

    TEST_CASE("an area op on a place of some bits works on those bits only")
    {
        FakeMemory mem;
        for (int i = 0; i < 4; i++)
            mem.of(Target::WRAM)[0x200 + size_t(i)] = uint8_t(0xF0 | i); // 0,1,2,3 in the low bits
        Engine e;
        Rule r = on_bit({ .type = OpType::Flip, .axis = Axis::Horizontal });
        r.range = { Target::WRAM, 0x200, 0x203 };
        r.bits = 0x0F;
        r.when = { .type = TriggerType::OnceAtFrame, .frame = 1 };
        e.set_recipe(recipe_of({ r }));
        e.set_active(true);
        e.on_frame(mem);
        for (int i = 0; i < 4; i++)
            CHECK(mem.of(Target::WRAM)[0x200 + size_t(i)] == uint8_t(0xF0 | (3 - i)));
    }

    TEST_CASE("a rule with every bit is exactly the rule it was")
    {
        auto run = [](uint8_t bits) {
            FakeMemory mem;
            Engine e;
            Rule r = on_bit({ .type = OpType::Random, .min = 0, .max = 255 });
            r.range = { Target::WRAM, 0, 0xFFF };
            r.bits = bits;
            r.count = 8;
            e.set_recipe(recipe_of({ r }));
            e.set_active(true);
            for (int i = 0; i < 100; i++)
                e.on_frame(mem);
            return mem.bytes;
        };
        Rule plain;
        CHECK(plain.bits == 0xFF);
        CHECK(run(0xFF) != run(0x0F));
    }

    TEST_CASE("no bits is no place")
    {
        FakeMemory mem;
        Rule r = on_bit({ .type = OpType::Fill, .value = 1 });
        CHECK(!validate_rule(r, mem));
        r.bits = 0;
        CHECK(validate_rule(r, mem));
        Region none(Target::WRAM, 1, 1);
        none.bits = 0;
        CHECK(validate_region(none, mem));
    }

    TEST_CASE("the files: only_bits on a rule, a recipe's area and a named area of the game")
    {
        Recipe r = recipe_of({ on_bit({ .type = OpType::Fill, .value = 0xFF }) });
        RecipeArea area;
        area.name = "flags";
        area.where = Region(Target::WRAM, 0x80, 0x8F);
        area.where.bits = 0xC0;
        r.areas.push_back(area);
        Rule on_area = on_bit({ .type = OpType::Fill, .value = 0 });
        set_place(on_area, area.where);
        on_area.area = "flags";
        r.rules.push_back(on_area);
        std::string text = write_recipe(r);
        CHECK(text.find("\"only_bits\": \"0x08\"") != std::string::npos);
        CHECK(text.find("\"only_bits\": \"0xC0\"") != std::string::npos);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->rules[0].bits == 0x08);
        CHECK(back.recipe->areas[0].where.bits == 0xC0);
        CHECK(back.recipe->rules[1].bits == 0xC0);
        CHECK(write_recipe(*back.recipe) == text);

        Regions regions;
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 0x08;
        regions["Airborne flag"] = flag;
        std::string file = write_regions(regions);
        CHECK(file.find("\"only_bits\": \"0x08\"") != std::string::npos);
        auto read = parse_regions(file);
        CHECK(read.errors.empty());
        CHECK(read.regions["Airborne flag"].bits == 0x08);
        CHECK(read.regions["Airborne flag"].same_place(flag));
        CHECK(!read.regions["Airborne flag"].same_place(Region(Target::WRAM, 0x72, 0x72)));

        // A rule on the named bit gets its bits from the area, and says only the name.
        auto named = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":"Airborne flag",
            "op":{"type":"fill","value":255},"when":{"every_frames":1}}]})",
                                  regions);
        REQUIRE(named.recipe);
        CHECK(named.recipe->rules[0].bits == 0x08);
        CHECK(write_recipe(*named.recipe).find("only_bits") == std::string::npos);
        auto own = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":"Airborne flag",
            "only_bits":"0x01","op":{"type":"fill","value":255},"when":{"every_frames":1}}]})",
                                regions);
        CHECK(!own.recipe);
        auto zero = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x10","0x10"],
            "only_bits":0,"op":{"type":"fill","value":255},"when":{"every_frames":1}}]})",
                                 {});
        CHECK(!zero.recipe);
    }

    TEST_CASE("a rule in words says its bits")
    {
        CHECK(describe_range(on_bit({ .type = OpType::Fill, .value = 1 })) == "wram 0x00072..0x00072 (bit 3)");
        Rule r = on_bit({ .type = OpType::Fill, .value = 1 });
        r.bits = 0x0C;
        CHECK(describe_range(r) == "wram 0x00072..0x00072 (bits 0x0C)");
    }
}

namespace
{
StrengthMapEntry trigger_entry(const std::string &name, MapChange change, double value, bool not_held = false)
{
    StrengthMapEntry e;
    e.input.trigger = name;
    e.input.not_held = not_held;
    e.change = change;
    e.value = value;
    return e;
}

// A rule on wram 0x10 whose strength the map moves, starting at 50.
Rule mapped(std::vector<StrengthMapEntry> map)
{
    Rule r = counter("");
    r.name = "mapped";
    r.intensity = 0.5;
    r.strength_map = std::move(map);
    return r;
}

void set_airborne(FakeMemory &mem, bool on) { mem.of(Target::WRAM)[0x72] = on ? 0x08 : 0x00; }
double strength(const Engine &e) { return e.recipe().rules[0].intensity * 100.0; }
} // namespace

TEST_SUITE("triggers in strength maps (#91)")
{
    TEST_CASE("a trigger input is down while the trigger is true; not held, while it is false")
    {
        MapInput in;
        in.trigger = "Airborne";
        CHECK(in.assigned());
        HeldInputs held;
        CHECK_FALSE(input_down(in, held)); // the game doesn't have it
        held.triggers["Airborne"] = false;
        CHECK_FALSE(input_down(in, held));
        held.triggers["Airborne"] = true;
        CHECK(input_down(in, held));
        in.not_held = true;
        CHECK_FALSE(input_down(in, held));
        held.triggers["Airborne"] = false;
        CHECK(input_down(in, held));
        held.triggers.clear();
        CHECK_FALSE(input_down(in, held)); // missing: never down, also not held
        held.keys = { "Airborne" };
        in.not_held = false;
        CHECK_FALSE(input_down(in, held)); // a key with the same name is another input
    }

    TEST_CASE("in words: Trigger: and Not:")
    {
        MapInput in;
        in.trigger = "Airborne";
        CHECK(describe_input(in) == "Trigger: Airborne");
        in.not_held = true;
        CHECK(describe_input(in) == "Not: Airborne");
    }

    TEST_CASE("Erik's example: the strength grows every frame in the air and shrinks on the ground")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ mapped({ trigger_entry("Airborne", MapChange::AddWhileHeld, 10),
                                          trigger_entry("Airborne", MapChange::SubtractWhileHeld, 5, true) }) }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(45)); // on the ground
        set_airborne(mem, true);
        for (int i = 0; i < 3; i++)
            e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(75));
        set_airborne(mem, false);
        for (int i = 0; i < 4; i++)
            e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(55));
        CHECK(e.missing_triggers().empty());
    }

    TEST_CASE("a one-press change acts when the trigger becomes true; not held, when it stops")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ mapped({ trigger_entry("Airborne", MapChange::Add, 20),
                                          trigger_entry("Airborne", MapChange::Subtract, 5, true) }) }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50)); // false from the start: no press
        set_airborne(mem, true);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(70)); // took off
        e.on_frame(mem);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(70)); // still in the air: no more
        set_airborne(mem, false);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(65)); // landed
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(65));
    }

    TEST_CASE("no press when the run starts with the trigger already true, or when the map is edited")
    {
        FakeMemory mem;
        Engine e;
        auto add = trigger_entry("Airborne", MapChange::Add, 20);
        e.set_recipe(recipe_of({ mapped({ add }) }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        set_airborne(mem, true);
        e.set_active(true);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50));
        e.set_rule_strength_map(0, { add, add });
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50));
        e.set_held_inputs({}); // the front end's keys: the trigger stays as the game has it
        e.set_rule_strength_map(0, { add, add, add });
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50));
        set_airborne(mem, false);
        e.on_frame(mem);
        set_airborne(mem, true);
        e.on_frame(mem); // a real take-off: three adds
        CHECK(strength(e) == doctest::Approx(100));
    }

    TEST_CASE("a trigger the game doesn't have never moves the map, also not held, and the engine names it")
    {
        FakeMemory mem;
        Engine e;
        e.set_recipe(recipe_of({ mapped({ trigger_entry("Swimming", MapChange::AddWhileHeld, 10),
                                          trigger_entry("Swimming", MapChange::SubtractWhileHeld, 10, true) }) }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        for (int i = 0; i < 5; i++)
            e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50));
        CHECK(e.missing_triggers() == std::vector<std::string>{ "Swimming" });
    }

    TEST_CASE("Only while changed while it runs (UX-43): from the next frame on; not for a rule that can't wait")
    {
        FakeMemory mem;
        Engine e;
        Rule load = mapped({}), turns = mapped({});
        load.when = { .type = TriggerType::AtLoad };
        turns.when = { .type = TriggerType::TurnsTrue, .turns = "Airborne" };
        e.set_recipe(recipe_of({ mapped({}), load, turns }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        set_airborne(mem, false);
        e.set_active(true);
        e.on_frame(mem);
        auto &when = e.recipe().rules[0].when;
        auto fired = [&] { // does rule 1 write in the next frame?
            auto before = e.event_log().size();
            e.on_frame(mem);
            return e.event_log().size() > before;
        };
        e.set_rule_intensity(0, 1.0);
        CHECK(fired());
        CHECK(e.set_rule_only_while(0, "Airborne", false).empty());
        CHECK_FALSE(fired());
        CHECK(e.set_rule_only_while(0, "Airborne", true).empty());
        CHECK(fired());
        CHECK(when.only_while_not);
        CHECK(e.set_rule_only_while(0, "", true).empty());
        CHECK(fired());
        CHECK_FALSE(when.only_while_not); // "not" of nothing isn't kept: the file couldn't say it
        CHECK_FALSE(e.set_rule_only_while(1, "Airborne", false).empty());
        CHECK_FALSE(e.set_rule_only_while(2, "Airborne", false).empty());
        CHECK_FALSE(e.set_rule_only_while(9, "Airborne", false).empty());
        CHECK(e.recipe().rules[1].when.only_while.empty());
        CHECK(e.recipe().rules[2].when.only_while.empty());
    }

    TEST_CASE("a gate and a map on the same trigger see the same answer each frame")
    {
        FakeMemory mem;
        Engine e;
        Rule r = mapped({ trigger_entry("Airborne", MapChange::SetWhileHeld, 100) });
        r.when.only_while = "Airborne";
        e.set_recipe(recipe_of({ r }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        for (int i = 0; i < 3; i++)
            e.on_frame(mem);
        set_airborne(mem, true);
        for (int i = 0; i < 2; i++)
            e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(100)); // full strength: it fires every frame it may
        CHECK(mem.of(Target::WRAM)[0x10] == 2);
        set_airborne(mem, false);
        e.on_frame(mem);
        CHECK(strength(e) == doctest::Approx(50));
        CHECK(mem.of(Target::WRAM)[0x10] == 2);
    }

    TEST_CASE("a rollback carries the map: the same frames again give the same strengths and bytes")
    {
        FakeMemory mem;
        Engine e;
        Rule noise = mapped({ trigger_entry("Airborne", MapChange::Add, 30),
                              trigger_entry("Airborne", MapChange::SubtractWhileHeld, 1, true) });
        noise.range = { Target::WRAM, 0x1000, 0x1FFF };
        noise.op = { .type = OpType::Random, .min = 0, .max = 255 };
        noise.count = 8;
        e.set_recipe(recipe_of({ noise }));
        e.set_memory_triggers({ { "Airborne", airborne() } });
        e.set_active(true);
        auto play = [&](int from, int frames) {
            std::vector<double> track;
            for (int i = from; i < from + frames; i++)
            {
                set_airborne(mem, (i / 7) % 2);
                e.on_frame(mem);
                track.push_back(strength(e));
            }
            return track;
        };
        play(0, 20);
        auto snap = e.snapshot();
        auto bytes = mem.bytes;
        auto first = play(20, 30);
        auto after = mem.bytes;
        e.restore(snap);
        mem.bytes = bytes;
        CHECK(play(20, 30) == first);
        CHECK(mem.bytes == after);
    }

    TEST_CASE("the recipe file: a trigger input, not held, read back the same; one kind an input")
    {
        Recipe r = recipe_of({ mapped({ trigger_entry("Airborne", MapChange::AddWhileHeld, 2.5),
                                        trigger_entry("Airborne", MapChange::RevertWhileHeld, 1, true) }) });
        std::string text = write_recipe(r);
        CHECK(text.find("\"trigger\": \"Airborne\"") != std::string::npos);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        REQUIRE(back.recipe->rules[0].strength_map.size() == 2);
        CHECK(back.recipe->rules[0].strength_map == r.rules[0].strength_map);
        CHECK(write_recipe(*back.recipe) == text);

        auto both = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x10","0x10"],
            "op":{"type":"random"},"when":{"every_frames":1},
            "strength_map":[{"input":{"trigger":"A","key":"Keyboard q"},"change":"add","value":5}]}]})",
                                 {});
        CHECK_FALSE(both.recipe);
        auto empty = parse_recipe(R"({"format":1,"name":"x","rules":[{"name":"a","target":"wram","range":["0x10","0x10"],
            "op":{"type":"random"},"when":{"every_frames":1},
            "strength_map":[{"input":{"trigger":""},"change":"add","value":5}]}]})",
                                  {});
        CHECK_FALSE(empty.recipe);

        MapInput two;
        two.trigger = "A";
        two.pad = 1;
        two.buttons = kPadA;
        CHECK(validate_strength_map({ StrengthMapEntry{ .input = two } }).has_value());
    }

    // UX-26: a recipe from outside brings its triggers into the game.
    MemoryTrigger byte_above(uint32_t at, uint32_t value)
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, at, at };
        t.test = TriggerTest::Above;
        t.value = value;
        return t;
    }

    TEST_CASE("importing adds the triggers a recipe brings; one the game has already is used as it is")
    {
        TempDir tmp;
        Library lib(tmp.path);
        std::vector<std::string> errors;
        auto recipe = recipe_of({ counter("Airborne"), counter("Low") });
        auto done = lib.import_triggers(kGame, { { "Airborne", airborne() }, { "Low", byte_above(5, 1) } }, recipe);
        CHECK(done.error.empty());
        CHECK(done.added == std::vector<std::string>{ "Airborne", "Low" });
        CHECK(done.renamed.empty());
        CHECK(lib.load_triggers(kGame, errors).size() == 2);

        done = lib.import_triggers(kGame, { { "Airborne", airborne() }, { "Low", byte_above(5, 1) } }, recipe);
        CHECK(done.added.empty());
        CHECK(done.renamed.empty());
        CHECK(lib.load_triggers(kGame, errors).size() == 2);
        CHECK(recipe.rules[0].when.only_while == "Airborne");
    }

    TEST_CASE("a trigger of yours is never changed: another condition comes in under a free name, once")
    {
        TempDir tmp;
        Library lib(tmp.path);
        std::vector<std::string> errors;
        REQUIRE(lib.set_trigger(kGame, "Airborne", airborne()).empty());
        for (int time = 0; time < 2; time++)
        {
            auto recipe = recipe_of({ counter("Airborne", true) });
            StrengthMapEntry e;
            e.input.trigger = "Airborne";
            recipe.rules[0].strength_map = { e };
            auto done = lib.import_triggers(kGame, { { "Airborne", byte_above(0x72, 0) } }, recipe);
            CHECK(done.error.empty());
            CHECK(done.added.size() == (time == 0 ? 1 : 0)); // the second time it's there
            CHECK(done.renamed == std::vector<std::pair<std::string, std::string>>{ { "Airborne", "Airborne 2" } });
            CHECK(recipe.rules[0].when.only_while == "Airborne 2");
            CHECK(recipe.rules[0].when.only_while_not);
            CHECK(recipe.rules[0].strength_map[0].input.trigger == "Airborne 2");
            auto all = lib.load_triggers(kGame, errors);
            CHECK(all.size() == 2);
            CHECK(same_condition(all["Airborne"], airborne()));
            CHECK(same_condition(all["Airborne 2"], byte_above(0x72, 0)));
        }
    }

    TEST_CASE("the free name isn't one the recipe uses for something else, and fits in a name's length")
    {
        TempDir tmp;
        Library lib(tmp.path);
        const std::string longest(40, 'a');
        REQUIRE(lib.set_trigger(kGame, "Up", airborne()).empty());
        REQUIRE(lib.set_trigger(kGame, longest, airborne()).empty());
        // "Up 2" is another trigger in the same file, "Up 3" one the file lost.
        auto recipe = recipe_of({ counter("Up"), counter("Up 2"), counter("Up 3"), counter(longest) });
        auto done = lib.import_triggers(kGame, { { "Up", byte_above(1, 0) }, { "Up 2", byte_above(2, 0) }, { longest, byte_above(3, 0) } }, recipe);
        CHECK(done.error.empty());
        CHECK(recipe.rules[0].when.only_while == "Up 4");
        CHECK(recipe.rules[1].when.only_while == "Up 2");
        CHECK(recipe.rules[2].when.only_while == "Up 3");
        CHECK(recipe.rules[3].when.only_while == std::string(38, 'a') + " 2");
        std::vector<std::string> errors;
        auto all = lib.load_triggers(kGame, errors);
        CHECK(errors.empty());
        CHECK(same_condition(all["Up 4"], byte_above(1, 0)));
        CHECK(same_condition(all["Up 2"], byte_above(2, 0)));
    }

    TEST_CASE("a named area with the same address is the same condition; triggers.json that can't be read stops the import")
    {
        auto named = airborne();
        named.region = "jump state";
        CHECK(same_condition(named, airborne()));
        auto other = airborne();
        other.bit = 4;
        CHECK_FALSE(same_condition(other, airborne()));

        TempDir tmp;
        Library lib(tmp.path);
        REQUIRE(lib.set_trigger(kGame, "Airborne", airborne()).empty());
        auto file = lib.game_dir(kGame) / "triggers.json";
        std::ofstream(file) << "{ broken";
        auto recipe = recipe_of({ counter("Low") });
        CHECK_FALSE(lib.import_triggers(kGame, { { "Low", byte_above(5, 1) } }, recipe).error.empty());
        std::ifstream in(file);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(text == "{ broken");
        CHECK(lib.import_triggers(kGame, {}, recipe).error.empty()); // nothing to bring, nothing to read
    }
}
