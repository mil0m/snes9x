// The bug sweep of 2026-12-22: what was wrong, each held down by a test. (Those of one
// feature are in that feature's file.)
#include "doctest/doctest.h"
#include "fake_memory.h"
#include "tester_fixture.h"
#include "corrupt/safe_json.h"
#include "corrupt/crash_learner.h"
#include "corrupt/exploration.h"
#include "corrupt/library.h"
#include "corrupt/ratings.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rom_blame.h"
#include "corrupt/share.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <random>
#include <set>
#include <sstream>

using namespace corrupt;
namespace fs = std::filesystem;

namespace
{

struct TempLibrary
{
    fs::path root;
    Library lib;
    GameId game{ "GAME", "0123456789abcdef", "00000000" };
    TempLibrary() : root(fresh()), lib(root) { fs::create_directories(dir()); }
    ~TempLibrary() { fs::remove_all(root); }
    static fs::path fresh()
    {
        static int n = 0;
        auto p = fs::temp_directory_path() / ("snes9x-sweep-" + std::to_string(std::random_device{}()) + "-" + std::to_string(n++));
        fs::remove_all(p);
        return p;
    }
    fs::path dir() const { return lib.game_dir(game); }
    void put(const std::string &name, const std::string &text) { std::ofstream(dir() / name, std::ios::binary) << text; }
    std::string text(const std::string &name) const
    {
        std::ifstream in(dir() / name, std::ios::binary);
        std::stringstream s;
        s << in.rdbuf();
        return s.str();
    }
};

Rule rom_rule(OpType op)
{
    Rule r;
    r.name = "r";
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op.type = op;
    r.when.type = TriggerType::EveryFrames;
    r.when.every = 1;
    return r;
}

} // namespace

TEST_SUITE("bug sweep")
{
    TEST_CASE("files anyone can write don't throw or crash, whatever is in them")
    {
        std::string deep = std::string(100000, '[') + std::string(100000, ']');
        for (auto &seed : { std::string("1e999"), deep, std::string("[[1]]") })
        {
            auto recipe = parse_recipe("{\"format\": 1, \"name\": \"x\", \"rules\": [], \"seed\": " + seed + "}", {});
            CHECK_FALSE(recipe.errors.empty());
            std::string error;
            CHECK_FALSE(read_shared("{\"format\": \"snes9x-shared-recipe\", \"version\": 1, \"recipe\": {\"seed\": " + seed + "}}", error));
        }
        CHECK_FALSE(parse_regions("{\"regions\": 1e999}").errors.empty());
        CHECK_FALSE(parse_triggers("{\"triggers\": 1e999}", {}).errors.empty());
        std::string error;
        CHECK_FALSE(read_shared(R"({"format": 1, "rules": []})", error)); // an ordinary recipe
        for (auto odd : { R"({"format": 2})", R"({"format": null, "version": "1", "ratings": []})", "[]", "" })
        {
            CAPTURE(odd);
            CHECK_FALSE(decode_names(odd, error));
            CHECK_FALSE(decode_call_log(odd, 0x8000, error));
            CHECK_FALSE(decode_jump_log(odd, 0x8000, error));
            CHECK_FALSE(decode_script_log(odd, 0x8000, 0, error));
            CHECK_FALSE(decode_ratings(odd, error));
            CHECK_FALSE(decode_exploration(odd, error));
        }
        auto ratings = decode_ratings(R"({"version": 1, "ratings": [{"id": 3, "good": true, "at": null, "find": "x"}]})", error);
        REQUIRE(ratings);
        CHECK(ratings->size() == 1);
    }

    TEST_CASE("a Japanese title goes into a recipe, and its folder is the one it had")
    {
        std::string raw = "\xBE\xDE\xD9\xC0 2";
        Recipe r;
        r.name = "x";
        r.game = { clean_title(raw), "0123456789", "" };
        CHECK(parse_recipe(write_recipe(r), {}).recipe);
        CHECK(game_folder_name(clean_title(raw), "0123456789") == game_folder_name(raw, "0123456789"));
        r.game.title = raw; // from anywhere else: still no exception
        CHECK_FALSE(write_recipe(r).empty());
    }

    TEST_CASE("a recipe that saves loads again: the count, and areas that make sense")
    {
        FakeMemory mem;
        Recipe r;
        r.name = "big";
        r.rules.push_back(rom_rule(OpType::Random));
        r.rules[0].count = 200000;
        CHECK_FALSE(validate_rule(r.rules[0], mem));
        CHECK(parse_recipe(write_recipe(r), {}).recipe);
        r.rules[0].count = kMaxCount + 1;
        CHECK(validate_rule(r.rules[0], mem));
        Rule copy = rom_rule(OpType::Copy);
        copy.op.from = AddressRange{ Target::ROM, 0, 0xFFFF };
        copy.op.length = 0x10000;
        copy.count = 0x10000; // 4 GB a frame
        CHECK(validate_rule(copy, mem));
        for (auto area : { R"("range": ["0x20", "0x10"])", R"("rect": {"start": "0x0", "row": 0, "width": 4, "height": 4})",
                           R"("range": ["0x0", "0xFFFFFF"])" })
        {
            CAPTURE(area);
            auto parsed = parse_recipe(std::string(R"({"format": 1, "name": "x", "rules": [], "areas": [{"name": "a", "target": "wram", )") + area + "}]}", {});
            CHECK_FALSE(parsed.errors.empty());
        }
    }

    TEST_CASE("nested too deep is refused, brackets in strings aren't nesting")
    {
        auto lists = [](int n) { return std::string(size_t(n), '[') + std::string(size_t(n), ']'); };
        CHECK_FALSE(parse_json(lists(kDeepestJson)).is_discarded());
        std::string why;
        CHECK(parse_json(lists(kDeepestJson + 1), &why).is_discarded());
        CHECK(why == "nested too deep");
        CHECK(parse_json(std::string(1000000, '[')).is_discarded());
        CHECK(parse_json(std::string(1000000, '{')).is_discarded());
        std::string many(200, '[');
        CHECK_FALSE(parse_json("[\"" + many + "\", \"a\\\"" + many + "\", \"b\\\\\"]").is_discarded());
        // Side by side isn't nested, and a string that never ends is an error, not a hang.
        CHECK_FALSE(parse_json("[[],[],{},{}]").is_discarded());
        CHECK(parse_json("[\"abc\\").is_discarded());
    }

    TEST_CASE("thousands of painted runs load in no time")
    {
        Recipe r;
        r.name = "photo";
        Patch p;
        for (uint32_t i = 0; i < 20000; i++)
            r.patches.push_back({ Target::ROM, i * 3, { uint8_t(i), uint8_t(i >> 8) } });
        auto text = write_recipe(r);
        auto t0 = std::chrono::steady_clock::now();
        auto back = parse_recipe(text, {});
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        REQUIRE(back.recipe);
        CHECK(back.recipe->patches.size() == 20000);
        CHECK(s < 10); // about 2 in a debug build, 4 with ASan; it was minutes, then 12 and 29
    }

    TEST_CASE("a rule in a rectangle stays in it: aimed, turning functions off, and the ops that reach on")
    {
        FakeMemory mem;
        auto &rom = mem.of(Target::ROM);
        for (size_t i = 0; i < 0x1000; i++)
            rom[i] = uint8_t(i * 7);
        std::vector<uint8_t> flags(rom.size(), codeflag::Opcode);
        Region place;
        auto check = [&](Rule r) {
            set_rect(r, Target::ROM, 0x100, Rect{ 64, 4, 4 });
            place = place_of(r);
            Recipe recipe;
            recipe.rules = { r };
            Engine e;
            e.set_recipe(recipe);
            e.set_code_flags([&] { return std::span<const uint8_t>(flags); });
            e.set_functions([] {
                std::vector<Function> f;
                for (uint32_t at = 0x100; at < 0x200; at++)
                    f.push_back({ .entry = at, .type = CallType::Near, .frames = 1 });
                return f;
            });
            e.set_active(true);
            for (int i = 0; i < 200; i++)
                e.on_frame(mem);
            CHECK(e.event_log().size() > 0);
            for (auto &ev : e.event_log())
                REQUIRE(place.contains(ev.write.offset));
        };
        Rule aimed = rom_rule(OpType::Random);
        aimed.aim.role = Role::Opcode;
        check(aimed);
        check(rom_rule(OpType::Kill));
        Rule shuffle = rom_rule(OpType::Shuffle);
        shuffle.op.window = 16;
        check(shuffle);
        Rule copy = rom_rule(OpType::Copy);
        copy.op.from = AddressRange{ Target::ROM, 0x800, 0x900 };
        copy.op.length = 16;
        check(copy);
        Rule swap = rom_rule(OpType::Swap);
        swap.op.width = 1;
        check(swap);
    }

    TEST_CASE("a sticky kill keeps its functions while the list is learned and changes")
    {
        FakeMemory mem;
        mem.of(Target::ROM).assign(0x10000, 0xEA);
        std::vector<Function> known{ { .entry = 0x500, .type = CallType::Near, .frames = 5 },
                                     { .entry = 0x600, .type = CallType::Near, .frames = 5 } };
        Rule kill = rom_rule(OpType::Kill);
        kill.pick = Pick::Sticky;
        kill.count = 2;
        Recipe r;
        r.rules = { kill };
        Engine e;
        e.set_recipe(r);
        e.set_functions([&] { return known; });
        e.set_active(true);
        for (int i = 0; i < 1500; i++)
        {
            if (i % 300 == 200)
                known.insert(known.begin(), { .entry = uint32_t(0x400 - i / 10), .type = CallType::Near, .frames = 9 });
            if (i == 1100)
                known.resize(1); // the rest turned out to be called both ways
            e.on_frame(mem);
        }
        std::set<uint32_t> off;
        for (uint32_t o = 0; o < 0x10000; o++)
            if (mem.of(Target::ROM)[o] == kRts)
                off.insert(o);
        CHECK(off == std::set<uint32_t>{ 0x500, 0x600 });
    }

    TEST_CASE("a function a rule turned off for a while comes back, whatever happens to the rule; one you turned off stays off")
    {
        auto run = [](auto change) {
            FakeMemory mem;
            auto &rom = mem.of(Target::ROM);
            rom[0x100] = 0xA5;
            Rule kill = rom_rule(OpType::Kill);
            kill.op.put_back = 20;
            kill.when = { .type = TriggerType::OnceAtFrame, .frame = 1 };
            Recipe r;
            r.rules = { kill };
            Engine e;
            e.set_recipe(r);
            e.set_functions([] { return std::vector<Function>{ { .entry = 0x100, .type = CallType::Near, .frames = 5 } }; });
            e.set_active(true);
            e.on_frame(mem);
            CHECK(rom[0x100] == kRts);
            auto snap = e.snapshot();
            change(e, mem, kill);
            for (int i = 0; i < 40; i++)
                e.on_frame(mem);
            uint8_t after = rom[0x100];
            // Back to before the edit: the function was off then, with the time left it had.
            rom[0x100] = kRts;
            e.restore(snap);
            for (int i = 0; i < 40; i++)
                e.on_frame(mem);
            CHECK(rom[0x100] == 0xA5);
            return after;
        };
        CHECK(run([](Engine &e, FakeMemory &, Rule r) { r.count = 3; e.replace_rule(0, r); }) == 0xA5);
        CHECK(run([](Engine &e, FakeMemory &, Rule) { e.remove_rule(0); }) == 0xA5);
        CHECK(run([](Engine &e, FakeMemory &mem, Rule) {
                  e.flip_function(0x100, kRts, 0xA5); // on
                  e.on_frame(mem);
                  e.flip_function(0x100, kRts, 0xA5); // and off, by hand
              }) == kRts);
    }

    TEST_CASE("a rollback puts back every byte of a rule on more than a megabyte, and of steady heavy ones")
    {
        FakeMemory mem;
        mem.of(Target::ROM).assign(0x180000, 0x11);
        RomKeeper rom(mem);
        uint64_t frame = 0;
        rom.set_clock([&] { return frame; });
        rom.game_loaded({});
        frame = 5;
        for (uint32_t o = 0; o < 0x180000; o++)
            rom.write(Target::ROM, o, 0x22);
        rom.revert_after(4);
        CHECK(rom.changed() == 0);

        // 100 KB rewritten every frame for 30 s, then back to checkpoints of every age.
        std::map<uint64_t, uint8_t> at;
        for (frame = 1; frame <= 1500; frame++)
        {
            for (uint32_t o = 0; o < 0x19000; o++)
                rom.write(Target::ROM, o, uint8_t(frame * 3 + 1));
            at[frame] = uint8_t(frame * 3 + 1);
        }
        CHECK(rom.journal_size() < 1500u * 0x19000 / 10); // thinned: not every write of it
        for (uint64_t back : { 1440u, 1380u, 900u, 60u })
        {
            rom.revert_after(back);
            CHECK(mem.of(Target::ROM)[0] == at[back]);
            CHECK(mem.of(Target::ROM)[0x18FFF] == at[back]);
        }
    }

    TEST_CASE("a try ahead leaves the run's log: the guard finds its suspects there")
    {
        FakeMemory mem;
        RomKeeper rom(mem);
        Engine e;
        rom.set_clock([&] { return e.current_frame(); });
        rom.game_loaded({});
        Recipe r;
        Rule busy = rom_rule(OpType::Random);
        busy.range = { Target::WRAM, 0, 0xFFF };
        busy.op.min = 0;
        busy.op.max = 255;
        busy.count = 60;
        r.rules = { busy };
        e.set_recipe(r);
        e.set_active(true);
        std::vector<uint8_t> flags(mem.size(Target::ROM));
        tester::Game game(e, rom, flags);
        for (int i = 0; i < 10; i++)
            game.frame_once();
        size_t before = e.event_log().size();
        REQUIRE(before > 0);
        RunAhead ahead;
        RunSpec spec;
        spec.frames = 300;
        ahead.play(e, rom, game, flags, {}, spec);
        CHECK(e.event_log().size() == before);
        CHECK(e.current_frame() == 10);
    }

    TEST_CASE("the ROM blame forgets the uses of a timeline that was thrown away")
    {
        FakeMemory mem;
        RomKeeper rom(mem);
        rom.game_loaded({});
        RomBlame blame(rom);
        std::vector<uint8_t> flags(mem.size(Target::ROM));
        blame.attach(flags.data(), flags.size());
        rom.write(Target::ROM, 0x100, 1);
        rom.write(Target::ROM, 0x200, 1);
        blame.collect(50);
        flags[0x100] |= codeflag::Touched;
        blame.collect(60);
        flags[0x100] |= codeflag::Touched;
        flags[0x200] |= codeflag::Touched;
        blame.collect(190);
        blame.collect(100); // rolled back to 99, and the next frame ran
        blame.collect(200);
        CHECK(blame.suspects(100, 200) == 0);
        CHECK(blame.suspects(50, 100) == 1);

        // Kept on purpose, then not any more: watched again, being changed still.
        blame.set_pinned({ 0x100 });
        CHECK_FALSE(blame.use(0x100));
        blame.set_pinned({});
        CHECK(blame.use(0x100));
    }

    TEST_CASE("a new run's writes count as survived, however long the last run was")
    {
        CrashLearner learner;
        CrashMap map;
        auto play = [&](uint64_t frames) {
            std::deque<LoggedEvent> log;
            for (uint64_t f = 1; f <= frames; f++)
            {
                log.push_back({ f, 0, { Target::WRAM, 0x40, 0, 1 } });
                learner.observe(log, f, map);
                while (log.size() > 4)
                    log.pop_front();
            }
        };
        play(18000);
        map.clear();
        learner.observe({}, 0, map);
        play(6000);
        CHECK(map.counts(Target::WRAM, 0x40).survivals > 10);
    }

    TEST_CASE("the crash map of a big game is read back, and one odd block doesn't lose the rest")
    {
        TempLibrary t;
        CrashMap map;
        map.add_crash(Target::ROM, 0x2A0000);
        map.add_crash(Target::WRAM, 0x40);
        CHECK(t.lib.save_crash_map(t.game, "mikael", map).empty());
        auto back = t.lib.load_crash_maps(t.game, "mikael");
        CHECK(back.errors.empty());
        CHECK(back.mine.counts(Target::ROM, 0x2A0000).crashes == 1);

        auto text = t.text("crashmap.mikael.json");
        t.put("crashmap.mikael.json", text.replace(text.find("0x2A0000"), 8, "0xFFFFFFF"));
        back = t.lib.load_crash_maps(t.game, "mikael");
        CHECK(back.errors.size() == 1);
        CHECK(back.mine.counts(Target::WRAM, 0x40).crashes == 1);
        CHECK(fs::exists(t.dir() / "damaged-crashmap.mikael.json"));
        CHECK(t.lib.load_crash_maps(t.game, "mikael").errors.empty()); // mended
    }

    TEST_CASE("your own damaged file is set aside before anything is saved over it; someone else's is left")
    {
        TempLibrary t;
        std::string marks = "<<<<<<< HEAD\n{\"format\": \"snes9x-names\"}\n=======\n";
        t.put("names.mikael.json", marks);
        t.put("names.erik.json", marks);
        auto names = t.lib.load_names(t.game, "mikael");
        CHECK(names.errors.size() == 2);
        CHECK(t.lib.save_names(t.game, "mikael", { { 0x100, "gravity" } }).empty());
        CHECK(t.text("damaged-names.mikael.json") == marks);
        CHECK(t.text("names.erik.json") == marks);
        CHECK(t.lib.players(t.game).size() == 2); // the one set aside is nobody's
    }

    TEST_CASE("a shared file that can't all be read isn't written over")
    {
        TempLibrary t;
        Region place(Target::WRAM, 0x10, 0x1F);
        MemoryTrigger trigger;
        trigger.where = { Target::WRAM, 0x10, 0x10 };
        for (auto file : { "regions.json", "triggers.json" })
        {
            bool regions = std::string(file) == "regions.json";
            auto add = [&] {
                return regions ? t.lib.set_region(t.game, "new", place) : t.lib.set_trigger(t.game, "new", trigger);
            };
            CHECK(add().empty()); // no file yet
            for (std::string broken : { std::string("<<<<<<< HEAD\n{}\n"),
                                        std::string(regions ? R"({"regions": {"old": {"target": "wram", "range": ["0x0", "0x1"], "colour": 3}}})"
                                                            : R"({"triggers": {"old": {"target": "wram", "range": ["0x0", "0x0"], "is": 1, "colour": 3}}})") })
            {
                t.put(file, broken);
                CHECK_FALSE(add().empty());
                CHECK(t.text(file) == broken);
            }
            fs::remove(t.dir() / file);
        }
    }

    TEST_CASE("renaming an area takes its triggers along and keeps what it is")
    {
        TempLibrary t;
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 8;
        CHECK(t.lib.set_region(t.game, "Airborne", flag).empty());
        CHECK(t.lib.set_region(t.game, "tiles", rect_region(Target::WRAM, 0x100, Rect{ 64, 4, 4 })).empty());
        CHECK(t.lib.set_region(t.game, "far", Region(Target::ROM, 0x200000, 0x2000FF)).empty()); // FF6 is 3 MB
        t.put("triggers.json", R"({"format": 1, "triggers": {"in air": {"target": "wram", "range": "Airborne", "is": 1, "notes": "jumping"}}})");
        CHECK(t.lib.rename_region(t.game, "Airborne", "Jumping").error.empty());
        CHECK(t.lib.rename_region(t.game, "tiles", "title tiles").error.empty());
        std::vector<std::string> errors;
        auto regions = t.lib.load_regions(t.game, errors);
        CHECK(regions["Jumping"].bits == 8);
        CHECK(regions["title tiles"].rect);
        auto triggers = t.lib.load_triggers(t.game, errors);
        CHECK(errors.empty());
        REQUIRE(triggers.count("in air"));
        CHECK(triggers["in air"].region == "Jumping");
        CHECK(t.text("triggers.json").find("jumping") != std::string::npos);
        CHECK(t.lib.delete_region(t.game, "Jumping").error.empty());
        triggers = t.lib.load_triggers(t.game, errors);
        CHECK(errors.empty());
        CHECK(triggers["in air"].region.empty());
        CHECK(triggers["in air"].where.first == 0x72u);
        CHECK(triggers["in air"].bit == 3);
    }
}
