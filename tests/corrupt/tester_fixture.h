#pragma once
#include "fake_memory.h"
#include "corrupt/code_map.h"
#include "corrupt/spread_test.h"
#include "corrupt/test_ahead.h"

#include <algorithm>
#include <memory>

// A tiny game to test changes in before they land (#52), for either backend.
namespace tester
{
using namespace corrupt;
namespace cf = codeflag;

constexpr uint8_t kPoison = 0xDB;

// A game whose whole state is a frame counter and a stopped CPU. Each frame the engine runs
// first (as from the frame hook), then the game runs the ROM bytes in `runs`: one holding
// kPoison stops the CPU. `crash_at`: the game stops at that frame anyway (older damage).
struct Game : CoreAccess
{
    Engine &engine;
    RomKeeper &rom;
    std::vector<uint8_t> &flags;
    std::vector<uint32_t> runs = { 0x10 };
    std::optional<std::vector<uint32_t>> fragile; // where poison stops it; unset: everything it runs
    uint32_t frame = 0;
    bool halted = false;
    std::optional<uint32_t> crash_at;
    int saves = 0, loads = 0, unseen_begins = 0, unseen_ends = 0, unseen_frames = 0;

    Game(Engine &e, RomKeeper &r, std::vector<uint8_t> &f) : engine(e), rom(r), flags(f) {}

    void frame_once()
    {
        engine.on_frame(rom);
        if (halted)
            return;
        frame++;
        for (auto o : runs)
        {
            flags[o] |= cf::Opcode | cf::Touched;
            bool weak = !fragile || std::find(fragile->begin(), fragile->end(), o) != fragile->end();
            if (weak && rom.read(Target::ROM, o) == kPoison)
                halted = true;
        }
        if (crash_at && frame >= *crash_at)
            halted = true;
    }
    std::vector<uint8_t> save_state() override
    {
        saves++;
        return { uint8_t(frame), uint8_t(frame >> 8), uint8_t(halted) };
    }
    bool load_state(const std::vector<uint8_t> &s) override
    {
        loads++;
        frame = s[0] | (s[1] << 8);
        halted = s[2];
        return true;
    }
    FrameSignals sample() override
    {
        FrameSignals s;
        s.cpu_halted = halted;
        s.opcode = kPoison;
        return s;
    }
    void begin_unseen() override { unseen_begins++; }
    void run_unseen_frame(bool = false) override
    {
        unseen_frames++;
        frame_once();
    }
    void end_unseen() override { unseen_ends++; }
};

inline Rule live_rom_rule(uint32_t first, uint32_t last, uint8_t min, uint8_t max)
{
    Rule r;
    r.name = "drip";
    r.range = { Target::ROM, first, last };
    r.op = { .type = OpType::Random, .min = min, .max = max };
    r.when = { .type = TriggerType::EveryFrames, .every = 2 };
    return r;
}

enum class Backend
{
    InFrame,
    Spread,
};

inline std::unique_ptr<ChangeTester> make_tester(Backend b)
{
    if (b == Backend::InFrame)
        return std::make_unique<InFrameTester>();
    return std::make_unique<SpreadTester>();
}

struct Fixture
{
    FakeMemory mem;
    RomKeeper rom{ mem };
    Engine engine;
    std::vector<uint8_t> flags;
    Game game{ engine, rom, flags };
    std::unique_ptr<ChangeTester> tester;
    ChangeTester &ahead;

    explicit Fixture(Rule rule, uint64_t seed = 1, Backend b = Backend::InFrame) : tester(make_tester(b)), ahead(*tester)
    {
        rom.set_clock([this] { return engine.current_frame(); });
        rom.game_loaded({});
        flags.assign(mem.size(Target::ROM), 0);
        Recipe r;
        r.name = "test";
        r.seed = seed;
        r.rules.push_back(rule);
        engine.set_recipe(r);
        engine.set_active(true);
        ahead.set_config({ .frames = 30, .tries = 3 });
    }
    uint8_t byte(uint32_t offset) const { return rom.read(Target::ROM, offset); }
    // One real frame, with the test first.
    AheadResult step(const AheadHooks &hooks = {})
    {
        auto out = ahead.before_frame(engine, rom, game, flags, hooks);
        game.frame_once();
        return out;
    }
    // Real frames until a test is decided (and the frame its change lands on has run).
    AheadResult decided(const AheadHooks &hooks = {}, int most = 400)
    {
        for (int i = 0; i < most; i++)
            if (auto out = step(hooks); out.kind != AheadResult::Nothing && out.kind != AheadResult::Testing)
                return out;
        return {};
    }
};

} // namespace tester
