#include "doctest/doctest.h"
#include "fake_memory.h"
#include "corrupt/engine.h"
#include "corrupt/library.h"
#include "corrupt/recipe_json.h"
#include "corrupt/trigger_script.h"

#include <ctime>

using namespace corrupt;

// The recipe's script (UX-41).

namespace
{

const char *kThreeJumps = R"(# Something happens every third jump.
var jumps = 0
trigger Three jumps

on Jumping
    jumps += 1
    if jumps > 2
        jumps = 0
        fire Three jumps
    end
end
)";

TriggerScript script(std::string_view text)
{
    ScriptError e;
    auto s = TriggerScript::parse(text, e);
    REQUIRE_MESSAGE(s, e.line << ": " << e.what);
    return *s;
}

// What is wrong, as "line: words".
std::string wrong(std::string_view text)
{
    ScriptError e;
    return TriggerScript::parse(text, e) ? "" : std::to_string(e.line) + ": " + e.what;
}

bool says(const std::string &text, const std::string &words) { return text.find(words) != std::string::npos; }

// The value of `x` after one frame of `x = <expression>`.
int32_t reckons(const std::string &expression, const std::map<std::string, bool> &now = {})
{
    auto s = script("var x = 0\nvar a = 7\nvar b = -3\nevery frame\nx = " + expression + "\nend");
    auto state = s.start();
    s.step(state, now, 1);
    return state.values[0];
}

struct Playing
{
    TriggerScript s;
    ScriptState state;
    uint64_t frame = 0;
    explicit Playing(std::string_view text) : s(script(text)), state(s.start()) {}
    void step(std::map<std::string, bool> now) { s.step(state, now, ++frame); }
    int32_t value(const std::string &name) const
    {
        auto &v = s.variables();
        return state.values[size_t(std::find(v.begin(), v.end(), name) - v.begin())];
    }
    bool on(const std::string &name) const
    {
        auto &t = s.own_triggers();
        return state.on[size_t(std::find(t.begin(), t.end(), name) - t.begin())];
    }
};

} // namespace

TEST_SUITE("trigger scripts (UX-41)")
{
    TEST_CASE("Erik's example: every third jump fires a trigger of its own, for one frame")
    {
        Playing p(kThreeJumps);
        CHECK(p.s.own_triggers() == std::vector<std::string>{ "Three jumps" });
        CHECK(p.s.game_triggers() == std::vector<std::string>{ "Jumping" });
        CHECK(p.s.variables() == std::vector<std::string>{ "jumps" });
        std::vector<int> fired;
        for (int f = 1; f <= 200; f++)
        {
            bool jumping = f % 20 >= 10; // a jump every 20 frames, from the 10th
            p.step({ { "Jumping", jumping } });
            if (p.on("Three jumps"))
                fired.push_back(f);
        }
        CHECK(fired == std::vector<int>{ 50, 110, 170 });
        CHECK(p.value("jumps") == 1);
    }

    TEST_CASE("it reads what people type: his own way of writing it, colons, quotes, comments, any case")
    {
        Playing p("trigger \"Three jumps\"\n"
                  "var counter   // no number: 0\n"
                  "On not \"In the air\":\n"
                  "\tcounter++\r\n"
                  "\tIf counter > 2:\n"
                  "\t\tcounter = 0\n"
                  "\t\tfire \"Three jumps\"\n"
                  "\telse if counter == 2 then # nearly\n"
                  "\t\tcounter = counter * 1\n"
                  "\tend\n"
                  "END");
        for (int i = 0; i < 3; i++)
        {
            CHECK_FALSE(p.on("Three jumps"));
            p.step({ { "In the air", true } });
            p.step({ { "In the air", false } });
        }
        CHECK(p.on("Three jumps"));
        CHECK(p.value("counter") == 0);
    }

    TEST_CASE("reckoning: what goes first, whole numbers, hex, nothing that can fall over")
    {
        CHECK(reckons("2 + 3 * 4") == 14);
        CHECK(reckons("(2 + 3) * 4") == 20);
        CHECK(reckons("10 - 3 - 2") == 5);
        CHECK(reckons("17 / 5") == 3);
        CHECK(reckons("17 % 5") == 2);
        CHECK(reckons("a / 0") == 0);
        CHECK(reckons("a % 0") == 0);
        CHECK(reckons("-a + -(b)") == -4);
        CHECK(reckons("a--1") == 8);
        CHECK(reckons("$0B + 0x10 + #$01") == 28);
        CHECK(reckons("a > 6 and b < 0") == 1);
        CHECK(reckons("a > 6 && b > 0 || 1") == 1);
        CHECK(reckons("not a > 6") == 0);
        CHECK(reckons("!0") == 1);
        CHECK(reckons("a != 7") == 0);
        CHECK(reckons("(a >= 7) + (a <= 7) + (a == 7)") == 3);
        CHECK(reckons("2147483647 + 1") == 2147483647); // stops at the end instead of turning over
        CHECK(reckons("-2147483647 - 5") == std::numeric_limits<int32_t>::min());
        CHECK(reckons("2147483647 * 2147483647") == 2147483647);
        CHECK(reckons("(-2147483647 - 1) / -1") == 2147483647);
        CHECK(reckons("Jumping + 1", { { "Jumping", true } }) == 2);
        CHECK(reckons("\"Facing right\" and not Jumping", { { "Jumping", false }, { "Facing right", true } }) == 1);
        CHECK(reckons("Swimming") == 0); // the game has none
    }

    TEST_CASE("if, else if and else: one of them runs, however they nest")
    {
        for (int x = 0; x < 5; x++)
        {
            Playing p("var x = " + std::to_string(x) + R"(
var hit = 0
var after = 0
every frame
    if x == 0
        hit += 1
    elseif x == 1
        hit += 10
        if hit > 5
            hit += 1000
        else
            hit += 7
        end
    else if x == 2
        hit += 100
    else
        if x == 3
            hit = 5
        end
    end
    after++
end)");
            p.step({});
            CHECK(p.value("hit") == std::array{ 1, 1010, 100, 5, 0 }[size_t(x)]);
            CHECK(p.value("after") == 1);
        }
    }

    TEST_CASE("every: each frame, or each so many")
    {
        Playing p("var a\nvar b\nevery frame\na++\nend\nevery 60 frames\nb++\nend");
        for (int i = 0; i < 180; i++)
            p.step({});
        CHECK(p.value("a") == 180);
        CHECK(p.value("b") == 3);
    }

    TEST_CASE("a trigger of its own can stay on; blocks that listen to it run a frame later, whatever their order")
    {
        Playing p("var seen\nvar over\ntrigger Wild\n"
                  "on Wild\nseen++\nend\n"
                  "on Jumping\nif Wild\nturn Wild off\nelse\nturn Wild on\nend\nend\n"
                  "on not Wild\nover++\nend");
        p.step({ { "Jumping", false } });
        p.step({ { "Jumping", true } });
        CHECK(p.on("Wild"));
        CHECK(p.value("seen") == 0);
        p.step({ { "Jumping", true } });
        CHECK(p.on("Wild"));
        CHECK(p.value("seen") == 1);
        p.step({ { "Jumping", false } });
        p.step({ { "Jumping", true } });
        CHECK_FALSE(p.on("Wild"));
        p.step({ { "Jumping", true } });
        CHECK(p.value("seen") == 1);
        CHECK(p.value("over") == 1);
    }

    TEST_CASE("already true as it starts, or a trigger the game doesn't have (yet), is no turn")
    {
        Playing p("var up\nvar down\non Jumping\nup++\nend\non not Jumping\ndown++\nend");
        p.step({ { "Jumping", true } });
        p.step({ { "Jumping", true } });
        p.step({});
        p.step({});
        p.step({ { "Jumping", true } });
        CHECK(p.value("up") == 0);
        CHECK(p.value("down") == 0);
        p.step({ { "Jumping", false } });
        CHECK(p.value("down") == 1);
    }

    TEST_CASE("what is wrong is said, with its line")
    {
        CHECK(wrong("") == "");
        CHECK(wrong("# only a note") == "");
        CHECK(says(wrong("jumps = 1"), "1: this has to be in a block"));
        CHECK(says(wrong("on Jumping\njumps++\nend"), "2: there is no variable called jumps"));
        CHECK(says(wrong("var x\nevery frame\nif x = 1\nend\nend"), "3: to compare, write =="));
        CHECK(says(wrong("var x\nevery frame\nif x\nend"), "2: this block has no end"));
        CHECK(says(wrong("var x\nevery frame\nif x\n"), "3: this if has no end"));
        CHECK(says(wrong("on Jumping\non Ducking\nend"), "2: the block on line 1 has no end yet"));
        CHECK(says(wrong("end"), "1: this end has nothing to end"));
        CHECK(says(wrong("every frame\nelse\nend"), "2: else without an if"));
        CHECK(says(wrong("every frame\nif 1\nelse\nelse if 2\nend\nend"), "4: this comes after the if's else"));
        CHECK(says(wrong("var x\nvar x"), "2: there is already a variable"));
        CHECK(says(wrong("var if"), "1: 'if' means something else"));
        CHECK(says(wrong("trigger 3 jumps"), "1: a trigger's name"));
        CHECK(says(wrong("trigger A\ntrigger A"), "2: there is already a trigger"));
        CHECK(says(wrong("trigger A\nvar A"), "a variable and a trigger"));
        CHECK(says(wrong("every frame\nfire Jumping\nend"), "2: fire is for the script's own triggers"));
        CHECK(says(wrong("trigger A\nevery frame\nturn A\nend"), "3: write turn"));
        CHECK(says(wrong("trigger A\nevery frame\nA = 1\nend"), "3: A is a trigger"));
        CHECK(says(wrong("var x\nevery frame\nx = Facing right\nend"), "in quotes here: \"Facing right\""));
        CHECK(says(wrong("var x\nevery frame\nx = 0B\nend"), "3: '0B...' isn't a number"));
        CHECK(says(wrong("var x = 99999999999"), "1: that isn't a number a variable can hold"));
        CHECK(says(wrong("var x\nevery frame\nx = (1 + 2\nend"), "3: a bracket isn't closed"));
        CHECK(says(wrong("var x\nevery frame\nx = 1 +\nend"), "3: something is missing"));
        CHECK(says(wrong("var x\nevery frame\nx = 1 2\nend"), "3: '2' is left over"));
        CHECK(says(wrong("every 0 frames\nend"), "1: every needs 1 frame or more"));
        CHECK(says(wrong("every now\nend"), "1: write every frame"));
        CHECK(says(wrong("on\nend"), "1: on needs a trigger's name"));
        CHECK(says(wrong("on \"Jumping\nend"), "1: the quote isn't closed"));
        CHECK(says(wrong("var x\nevery frame\nwhile x\nend\nend"), "3: I don't understand 'while x'"));
        CHECK(says(wrong("every frame\nvar x\nend"), "2: 'var' goes outside"));
    }

    TEST_CASE("a script from anyone: long, deep or nonsense, it is answered at once and never falls over")
    {
        std::string deep = "var x\nevery frame\nx = " + std::string(5000, '(') + "1" + std::string(5000, ')') + "\nend";
        CHECK(says(wrong(deep), "too many brackets"));
        CHECK(says(wrong("var x\nevery frame\nx = " + std::string(5000, '-') + "1\nend"), "too many brackets"));
        std::string ifs = "every frame\n";
        for (int i = 0; i < 200; i++)
            ifs += "if 1\n";
        CHECK(says(wrong(ifs), "too many brackets or ifs"));
        CHECK(says(wrong(std::string(kMaxScriptBytes + 1, ' ')), "0: a script holds up to 64 KB"));

        std::string sum = "var x\nevery frame\nx = 1";
        while (sum.size() < kMaxScriptBytes - 20)
            sum += "+1";
        sum += "\nend";
        Playing p(sum);
        auto from = std::clock(); // the processor's time: a busy computer isn't a slow script
        for (int i = 0; i < 60; i++)
            p.step({});
        CHECK(p.value("x") > 30000);
        CHECK(double(std::clock() - from) / CLOCKS_PER_SEC < 1.0); // a second of play

        // Bits of scripts in any order: parsed or refused, and what parses runs.
        const char *bits[] = { "var x", "trigger T", "on J", "on not T", "every frame", "every 2 frames", "if x > 1", "else",
                               "else if T", "end", "x += 1", "x = (x", "fire T", "turn T off", "x--", "\"", "x = \"J\" + 1", "$", "=" };
        Rng rng(4);
        int ran = 0;
        for (int i = 0; i < 20000; i++)
        {
            std::string text = i % 2 ? "var x\ntrigger T\nevery frame\n" : "";
            for (int64_t n = rng.range(0, 9); n-- > 0;)
                text += std::string(bits[rng.range(0, int64_t(std::size(bits)) - 1)]) + "\n";
            ScriptError e;
            if (auto s = TriggerScript::parse(text, e))
            {
                auto state = s->start();
                for (uint64_t f = 1; f < 6; f++)
                    s->step(state, { { "J", f % 2 == 0 } }, f);
                ran++;
            }
            else
                CHECK_FALSE(e.what.empty());
        }
        CHECK(ran > 100);
    }

    TEST_CASE("the game's trigger gets another name: the script follows, its own triggers and variables don't")
    {
        std::string text = "trigger Up\nvar x\non Air # Air\n  x = Air + \"Air\" + 1\nend\non not Air\n  fire Up\nend";
        auto to = rename_in_script(text, "Air", "In the air");
        CHECK(to == "trigger Up\nvar x\non In the air # Air\n  x = \"In the air\" + \"In the air\" + 1\nend\non not In the air\n  fire Up\nend");
        CHECK(rename_in_script(to, "In the air", "Air") ==
              "trigger Up\nvar x\non Air # Air\n  x = \"Air\" + \"Air\" + 1\nend\non not Air\n  fire Up\nend");
        CHECK(says(rename_in_script(text, "Air", "x"), "x = \"x\" + \"x\"")); // the variable x is something else
        CHECK(says(rename_in_script("on Air\nend", "Air", "not here"), "on \"not here\""));
        CHECK(rename_in_script(text, "Up", "Down") == text);
        CHECK(rename_in_script("on Air", "Air", "B") == "on Air"); // with a mistake: left as it is
    }
}

namespace
{

MemoryTrigger jumping()
{
    MemoryTrigger t;
    t.where = { Target::WRAM, 0x72, 0x72 };
    t.value = 11;
    return t;
}

// Adds 1 to that byte of the ROM each time it fires.
Rule add_one(uint32_t at, Trigger when)
{
    Rule r;
    r.name = "add";
    r.range = { Target::ROM, at, at };
    r.op = { .type = OpType::Add, .min = 1, .max = 1 };
    r.when = std::move(when);
    return r;
}

struct Game
{
    FakeMemory mem;
    Engine engine;
    explicit Game(Recipe recipe)
    {
        engine.set_memory_triggers({ { "Jumping", jumping() } });
        engine.set_recipe(std::move(recipe));
        engine.set_active(true);
    }
    void jump(int times = 1)
    {
        for (int i = 0; i < times; i++)
            for (int f = 0; f < 6; f++)
            {
                mem.of(Target::WRAM)[0x72] = f < 3 ? 0 : 11;
                engine.on_frame(mem);
            }
    }
    uint8_t rom(uint32_t at) { return mem.of(Target::ROM)[at]; }
};

Recipe three_jumps()
{
    Recipe r;
    r.name = "three";
    r.script = kThreeJumps;
    r.rules = { add_one(0x10, { .type = TriggerType::TurnsTrue, .turns = "Three jumps" }),
                add_one(0x11, { .type = TriggerType::EveryFrames, .every = 1, .only_while = "Three jumps" }),
                add_one(0x12, { .type = TriggerType::EveryFrames, .every = 1 }) };
    r.rules[2].intensity = 0;
    r.rules[2].strength_map = { { { .trigger = "Three jumps" }, MapChange::Set, 100 } };
    return r;
}

} // namespace

TEST_SUITE("trigger scripts in the engine (UX-41)")
{
    TEST_CASE("its triggers count wherever the game's do, in the same frame: When, Only while, strength maps, the reset")
    {
        auto r = three_jumps();
        r.reset_on = { { .trigger = "Three jumps" } };
        Game g(r);
        CHECK(g.engine.missing_triggers().empty());
        g.jump(2);
        CHECK(g.rom(0x10) == 0);
        CHECK(g.rom(0x11) == 0);
        CHECK(g.rom(0x12) == 0);
        g.jump();
        CHECK(g.rom(0x10) == 1);
        CHECK(g.rom(0x11) == 1);
        CHECK(g.rom(0x12) == 3); // from that very frame on: the jump's last three
        g.jump(3);
        CHECK(g.rom(0x10) == 2);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 0 });
        g.jump(2);
        g.mem.of(Target::WRAM)[0x72] = 0;
        g.engine.on_frame(g.mem);
        CHECK(g.engine.take_reset().empty());
        g.mem.of(Target::WRAM)[0x72] = 11;
        g.engine.on_frame(g.mem);
        CHECK(g.engine.take_reset() == "Trigger: Three jumps");
    }

    TEST_CASE("a new run, or a changed script, starts its variables over; one with a mistake changes nothing")
    {
        Game g(three_jumps());
        g.jump(2);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 2 });
        CHECK_FALSE(g.engine.set_script("on Jumping\nnonsense\nend"));
        CHECK(g.engine.recipe().script == kThreeJumps);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 2 });
        CHECK(g.engine.set_script(std::string(kThreeJumps) + "\nvar more = 5\n"));
        g.jump(1);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 1, 5 });
        g.engine.set_active(false);
        g.engine.set_active(true);
        g.jump(2);
        CHECK(g.rom(0x10) == 0);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 2, 5 });
    }

    TEST_CASE("a rollback has the variables as they were; a test ahead and a look ahead leave them be")
    {
        Game g(three_jumps());
        g.jump(2);
        auto snap = g.engine.snapshot();
        g.jump(1);
        CHECK(g.rom(0x10) == 1);
        g.engine.restore(snap);
        g.jump(1); // the third again
        CHECK(g.rom(0x10) == 2);

        g.jump(2);
        auto kept = g.engine.script_state();
        auto ahead = g.engine.fork();
        g.engine.swap_timeline(ahead);
        g.jump(1);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 0 });
        g.engine.swap_timeline(ahead);
        CHECK(g.engine.script_state() == kept);
        g.engine.preview_next(g.mem);
        CHECK(g.engine.script_state() == kept);

        // The script changed since the checkpoint: it starts over there, not on the old one's numbers.
        CHECK(g.engine.set_script("var other = 40\non Jumping\nother++\nend"));
        g.engine.restore(snap);
        g.jump(1);
        CHECK(g.engine.script_state().values == std::vector<int32_t>{ 41 });
    }

    TEST_CASE("what the game doesn't have is named; one of the script's own isn't asked of the game")
    {
        auto r = three_jumps();
        r.script += "\non Swimming\nend";
        Game g(r);
        CHECK(g.engine.missing_triggers() == std::vector<std::string>{ "Swimming" });
        CHECK(uses_trigger(r, "Jumping"));
        CHECK(uses_trigger(r, "Swimming"));
        CHECK_FALSE(uses_trigger(r, "Three jumps"));
        CHECK(script_triggers(r) == std::vector<std::string>{ "Three jumps" });
        MemoryTriggers all{ { "Jumping", jumping() }, { "Three jumps", jumping() }, { "Other", jumping() } };
        auto along = triggers_of(r, all);
        CHECK(along.size() == 1);
        CHECK(along.count("Jumping"));

        g.jump(2);
        g.engine.set_memory_triggers({ { "Hop", jumping() } });
        g.engine.rename_trigger("Jumping", "Hop"); // the variables go on
        g.jump(1);
        CHECK(g.rom(0x10) == 1);
        rename_trigger_in(r, "Three jumps", "Four"); // the script's own: only its text can
        CHECK(r.rules[0].when.turns == "Three jumps");
    }

    TEST_CASE("the recipe file: a line each, read back the same; a mistake says where")
    {
        auto r = three_jumps();
        auto text = write_recipe(r);
        CHECK(text.find("\"    jumps += 1\"") != std::string::npos);
        auto back = parse_recipe(text, {});
        REQUIRE(back.recipe);
        CHECK(back.recipe->script + "\n" == r.script);
        CHECK(write_recipe(*back.recipe) == text);
        CHECK(write_recipe(Recipe{}).find("script") == std::string::npos);
        CHECK(parse_recipe(R"({"format":1,"rules":[],"script":"var x = 1"})", {}).recipe->script == "var x = 1");
        auto bad = parse_recipe(R"({"format":1,"rules":[],"script":["var x","x = 1"]})", {});
        CHECK_FALSE(bad.recipe);
        REQUIRE_FALSE(bad.errors.empty());
        CHECK(says(bad.errors[0], "line 2: this has to be in a block"));
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"script":[1]})", {}).recipe);
        CHECK_FALSE(parse_recipe(R"({"format":1,"rules":[],"script":{}})", {}).recipe);
    }
}
