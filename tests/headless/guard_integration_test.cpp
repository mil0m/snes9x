#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest/doctest.h"

#include "headless_core.h"
#include "state_diag.h"
#include "test_rom.h"

#include "corrupt/looks.h"
#include "corrupt/bps.h"
#include "corrupt/byte_effects.h"
#include "corrupt/button_probe.h"
#include "corrupt/code_map.h"
#include "corrupt/function_audition.h"
#include "corrupt/core_access.h"
#include "corrupt/core_memory.h"
#include "corrupt/crash_guard.h"
#include "corrupt/hook.h"
#include "corrupt/instant_revert.h"
#include "corrupt/live_reset.h"
#include "corrupt/picture_chip.h"
#include "corrupt/spread_test.h"
#include "corrupt/test_ahead.h"
#include "corrupt/try_change.h"
#include "corrupt/moment.h"
#include "corrupt/jump_tables.h"
#include "corrupt/script_engines.h"
#include "corrupt/pointer_swap.h"
#include "corrupt/rom_heat.h"
#include "corrupt/rom_keeper.h"
#include "corrupt/rom_blame.h"
#include "corrupt/survivors.h"
#include "corrupt/run_control.h"
#include "corrupt/memory_watch.h"
#include "corrupt/function_guard.h"
#include "corrupt/function_change.h"
#include "corrupt/function_repeat.h"
#include "corrupt/paint_history.h"
#include "corrupt/paint_store.h"
#include "corrupt/paint_watch.h"
#include "corrupt/core_picture.h"
#include "corrupt/core_sound.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rng.h"
#include "corrupt/value_search.h"

#include "snes9x.h"
#include "memmap.h"
#include "ppu.h"
#include "dma.h"
#include "apu/apu.h"
#include "apu/bapu/snes/snes.hpp"
void S9xSoftReset(void); // cpuexec.h pulls in the whole CPU core

#include <atomic>
#include <chrono>
#include <thread>
#include <unistd.h>

using namespace corrupt;

namespace
{

// Wired like the Qt front end: the engine runs inside the frame (hook), the
// guard runs between frames.
struct Harness
{
    static inline Harness *current = nullptr;

    Engine engine;
    CoreMemory memory;
    RomKeeper rom{ memory };
    SnesCoreAccess access;
    CrashGuard guard;
    RunControl control;
    std::vector<GuardOutcome> outcomes;
    std::vector<RunControl::Started> starts;

    RomBlame *blame = nullptr; // collects after every frame, before the guard, when set
    // The instant revert, wired like the app when set (needs the blame and a tracer).
    RomTracer *tracer = nullptr;
    InstantRevert *instant = nullptr;
    std::vector<InstantRevertResult> reverts;
    LiveReset reset; // back to normal without stopping (UX-33), wired like the app
    std::vector<LiveReset::Done> resets;
    // Test before applying, wired like the app when set (needs the tracer and its map).
    ChangeTester *ahead = nullptr;
    CodeMap *map = nullptr;
    DerailWatch *watch = nullptr;
    std::vector<AheadResult> tests;
    // The button probe (is a still picture a dead game?), wired like the app by ask_buttons().
    ButtonProbe buttons;
    std::vector<ProbeResult> probes;
    bool probing = false;
    void ask_buttons()
    {
        guard.set_still_check([this] {
            probing = true;
            probes.push_back(buttons.press(access));
            probing = false;
            return probes.back().reacted;
        });
    }

    Harness(testrom::Crash crash, Recipe recipe, PolicyKind policy)
        : Harness(testrom::build(crash), std::move(recipe), policy)
    {
    }

    Harness(const std::vector<uint8_t> &rom_image, Recipe recipe, PolicyKind policy)
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(rom_image));
        SnesCoreAccess::watch_resets();
        rom.set_clock([this] { return engine.current_frame(); });
        rom.game_loaded(SnesCoreAccess::locked_rom());
        engine.set_locked(rom.locked_mask());
        engine.set_recipe(std::move(recipe));
        engine.set_active(true);
        guard.set_policy(policy);
        current = this;
        S9xCorruptFrameHook = [] {
            if (!current->probing)
                current->engine.on_frame(current->rom);
            current->access.note_frame_start();
        };
    }

    ~Harness()
    {
        S9xCorruptFrameHook = nullptr;
        current = nullptr;
    }

    void run(int frames)
    {
        for (int i = 0; i < frames; i++)
        {
            headless::run_frames(1);
            if (tracer && instant && blame)
                if (auto r = instant->after_frame(tracer->take_derail(), engine.current_frame(), access, *blame))
                    reverts.push_back(*r);
            if (auto s = control.between_frames(engine, access, &rom); s != RunControl::Started::Nothing)
                starts.push_back(s);
            if (auto done = reset.between_frames(engine, rom); done.any)
                resets.push_back(done);
            if (blame)
                blame->collect(engine.current_frame());
            auto out = guard.between_frames(engine, access);
            reset.after_guard(out);
            rom.after_guard(out);
            if (out.kind != GuardOutcome::Nothing)
                outcomes.push_back(out);
            if (tracer && instant)
                instant->keep(access, engine.current_frame(), engine.active() && tracer->tracing());
            if (ahead && tracer && map)
            {
                AheadHooks hooks;
                hooks.take_derail = [this] { return tracer->take_derail(); };
                hooks.watch = watch;
                auto t = ahead->before_frame(engine, rom, access, { map->data(), map->size() }, hooks);
                if (t.kind != AheadResult::Nothing && t.kind != AheadResult::Testing)
                    tests.push_back(t);
            }
        }
    }

    uint8_t wram(uint32_t addr) { return memory.read(Target::WRAM, addr); }
};

Recipe trigger_at(uint64_t frame)
{
    Rule poke;
    poke.name = "poke";
    poke.range = { Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerAddr };
    poke.op = { .type = OpType::Random, .min = testrom::kTriggerValue, .max = testrom::kTriggerValue };
    poke.when = { .type = TriggerType::OnceAtFrame, .frame = frame };
    Recipe r;
    r.name = "trigger";
    r.seed = 1;
    r.rules.push_back(poke);
    return r;
}

// The game is alive if its NMI handler keeps counting.
bool alive(Harness &h)
{
    uint8_t before = h.wram(testrom::kFrameCounterAddr);
    h.run(10);
    return h.wram(testrom::kFrameCounterAddr) != before && !(CPU.Flags & HALTED_FLAG);
}

} // namespace

TEST_CASE("a game flipping overscan around VBlank can't freeze the emulator")
{
    // The old core never started VBlank here, so S9xMainLoop never returned. Fail, don't hang.
    std::atomic<bool> done{ false };
    std::thread watchdog([&] {
        for (int i = 0; i < 200 && !done; i++)
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!done)
        {
            fprintf(stderr, "FATAL: the overscan-flipping ROM froze the emulator (no VBlank)\n");
            _exit(1);
        }
    });
    REQUIRE(headless::init());
    REQUIRE(headless::load_rom_memory(testrom::build_overscan_flip()));
    uint8_t before = Memory.RAM[testrom::kFrameCounterAddr];
    headless::run_frames(30);
    done = true;
    watchdog.join();
    CHECK(uint8_t(Memory.RAM[testrom::kFrameCounterAddr] - before) >= 29); // one NMI a frame
}

TEST_CASE("a state loaded after the core stopped mid-frame plays its next frame whole (#47)")
{
    // A deadlock stops S9xMainLoop mid-frame, before VBlank. The core's own note of whether
    // VBlank had started stayed unset through the next load, and the loaded frame ended 15
    // lines early at line 240: a playback of the same moment then went its own way.
    REQUIRE(headless::init());
    REQUIRE(headless::load_rom_memory(testrom::build(testrom::Crash::None)));
    SnesCoreAccess access;
    headless::run_frames(30);
    auto start = access.save_state();
    headless::run_frames(1);
    auto clean = headless::save_state();
    S9xCorruptFrameHook = [] { CPU.Flags |= SCAN_KEYS_FLAG; }; // at line 1: the loop leaves, mid-frame
    headless::run_frames(1);
    S9xCorruptFrameHook = nullptr;
    CHECK(CPU.V_Counter < 100);
    REQUIRE(access.load_state(start));
    headless::run_frames(1);
    CHECK(headless::save_state() == clean);
}

TEST_CASE("the test ROM runs and its NMI counts frames")
{
    Harness h(testrom::Crash::None, trigger_at(100000), PolicyKind::Skip);
    h.run(120);
    CHECK(alive(h));
    CHECK(h.outcomes.empty());
}

TEST_CASE("the healthy ROM ignores the trigger value")
{
    Harness h(testrom::Crash::None, trigger_at(60), PolicyKind::Skip);
    h.run(300);
    CHECK(h.outcomes.empty());
    CHECK(alive(h));
}

TEST_CASE("STP: caught on the spot, rolled back, game keeps running")
{
    Harness h(testrom::Crash::Stop, trigger_at(120), PolicyKind::Skip);
    h.run(130);
    REQUIRE(h.outcomes.size() == 1);
    CHECK(h.outcomes[0].verdict.signal == CrashSignal::CpuStopped);
    CHECK(h.outcomes[0].verdict.text.find("STP") != std::string::npos);
    CHECK(h.outcomes[0].restored_frame < 120);
    h.run(600);
    CHECK(h.outcomes.size() == 1);
    CHECK(h.wram(testrom::kTriggerAddr) != testrom::kTriggerValue);
    CHECK(alive(h));
}

TEST_CASE("NMI switched off: caught after its threshold, rolled back")
{
    Harness h(testrom::Crash::NmiOff, trigger_at(120), PolicyKind::Skip);
    h.run(120 + 330);
    REQUIRE(h.outcomes.size() == 1);
    CHECK(h.outcomes[0].verdict.signal == CrashSignal::NmiOff);
    h.run(600);
    CHECK(h.outcomes.size() == 1);
    CHECK(alive(h));
}

TEST_CASE("a game that never turns the frame interrupt on isn't taken for a crash")
{
    // Star Wing runs with NMI off from power on; before 2026-12-21 every corrupted run of it
    // was caught as "frame interrupt off for 5.0 s" (plan: 2026-12-21-frame-interrupt-plan).
    Rule poke;
    poke.name = "poke";
    poke.range = { Target::WRAM, 0x20, 0x2F }; // bytes the program never reads
    poke.op = { .type = OpType::Random, .min = 0, .max = 255 };
    poke.when = { .type = TriggerType::EveryFrames, .every = 30 };
    Recipe r;
    r.name = "harmless";
    r.seed = 1;
    r.rules.push_back(poke);
    Harness h(testrom::build_no_nmi(), r, PolicyKind::Skip);
    h.run(1200);
    CHECK_FALSE(h.access.sample().nmi_enabled);
    CHECK(h.outcomes.empty());
    CHECK(h.engine.active());
    uint8_t before = h.wram(testrom::kFrameCounterAddr);
    h.run(10);
    CHECK(uint8_t(h.wram(testrom::kFrameCounterAddr) - before) == 10); // it counts frames by polling
}

namespace
{
// Frames with a player pressing buttons: B down and up every 20 frames.
void run_mashing(Harness &h, int frames)
{
    for (int i = 0; i < frames; i++)
    {
        Pads pads{};
        pads[0] = (i / 20) % 2 ? 0x8000 : 0;
        h.access.set_pads(pads);
        h.run(1);
    }
    h.access.set_pads({});
}

Recipe harmless_noise()
{
    Rule poke;
    poke.name = "poke";
    poke.range = { Target::WRAM, 0x20, 0x2F }; // bytes the program never reads
    poke.op = { .type = OpType::Random, .min = 0, .max = 255 };
    poke.when = { .type = TriggerType::EveryFrames, .every = 30 };
    Recipe r;
    r.name = "harmless";
    r.seed = 1;
    r.rules.push_back(poke);
    return r;
}
} // namespace

TEST_CASE("a game that ends every frame with the screen off isn't taken for a black screen")
{
    // Star Wing and Chrono Trigger do: before 2026-12-23, 8 s of corrupted play with button
    // presses was a crash there (plan: 2026-12-23-black-screen-plan).
    Harness h(testrom::build_blank_late(), harmless_noise(), PolicyKind::Skip);
    h.run(10);
    auto s = h.access.sample();
    CHECK(s.forced_blank); // off as the frame ends
    CHECK(s.picture_valid);
    CHECK_FALSE(s.picture_black); // but there is a picture
    run_mashing(h, 1200);
    CHECK(h.outcomes.empty());
    CHECK(alive(h));
}

TEST_CASE("the same game with a screen that stays black is caught")
{
    auto r = trigger_at(100); // $7E:0010 = $42: the screen never comes on again
    Harness h(testrom::build_blank_late(), r, PolicyKind::Skip);
    run_mashing(h, 110);
    CHECK(h.access.sample().picture_black);
    run_mashing(h, 600);
    REQUIRE_FALSE(h.outcomes.empty());
    CHECK(h.outcomes[0].summary.find("black screen") != std::string::npos);
}

TEST_CASE("a text box isn't a crash while it still answers to A")
{
    // The player presses B, which the text box ignores (run_mashing).
    SUBCASE("without the button probe it is taken for one")
    {
        Harness h(testrom::build_text_box(), harmless_noise(), PolicyKind::Skip);
        run_mashing(h, 700);
        REQUIRE_FALSE(h.outcomes.empty());
        CHECK(h.outcomes[0].verdict.signal == CrashSignal::FrozenPicture);
    }
    SUBCASE("with it nothing happens, and the game never notices")
    {
        Harness h(testrom::build_text_box(), harmless_noise(), PolicyKind::Skip);
        h.ask_buttons();
        run_mashing(h, 100);
        uint8_t page = h.wram(0x13), count = h.wram(testrom::kFrameCounterAddr);
        uint64_t frame = h.engine.current_frame();
        run_mashing(h, 1200);
        CHECK(h.outcomes.empty());
        REQUIRE(h.probes.size() >= 3);
        for (auto &p : h.probes)
        {
            CHECK(p.reacted);
            CHECK(p.button == 0x0080);
        }
        CHECK(h.wram(0x13) == page);
        CHECK(uint8_t(h.wram(testrom::kFrameCounterAddr) - count) == uint8_t(1200));
        CHECK(h.engine.current_frame() == frame + 1200);
        CHECK_FALSE(SnesCoreAccess::unseen());
    }
    SUBCASE("a text box that died is still caught")
    {
        Harness h(testrom::build_text_box(), trigger_at(100), PolicyKind::Skip);
        h.ask_buttons();
        run_mashing(h, 900);
        REQUIRE_FALSE(h.outcomes.empty());
        CHECK(h.outcomes[0].verdict.signal == CrashSignal::FrozenPicture);
        REQUIRE_FALSE(h.probes.empty());
        CHECK_FALSE(h.probes[0].reacted);
    }
}

TEST_CASE("a drawn frame nobody sees leaves the screen's picture as it was")
{
    Harness h(testrom::build_text_box(), harmless_noise(), PolicyKind::Skip);
    h.run(30);
    SnesCoreAccess access;
    Picture before, unseen, after;
    REQUIRE(access.picture(before, false));
    auto state = headless::save_state();
    access.begin_unseen();
    Rng rng(3); // a picture of its own: noise in mode 7
    for (int i = 0; i < 0x8000; i++)
        Memory.VRAM[i] = uint8_t(rng.range(0, 255));
    for (int i = 0; i < 256; i++)
    {
        S9xSetPPU(uint8_t(i), 0x2121);
        S9xSetPPU(uint8_t(rng.range(0, 255)), 0x2122);
        S9xSetPPU(uint8_t(rng.range(0, 127)), 0x2122);
    }
    S9xSetPPU(7, 0x2105);
    S9xSetPPU(1, 0x212C);
    for (uint16_t reg : { 0x211B, 0x211E })
        S9xSetPPU(0, reg), S9xSetPPU(1, reg);
    S9xSetPPU(0x0F, 0x2100);
    access.run_unseen_frame(true);
    access.run_unseen_frame(true);
    REQUIRE(access.picture(unseen, false));
    REQUIRE(headless::load_state(state));
    access.end_unseen();
    REQUIRE(access.picture(after, false));
    CHECK(unseen.rgb != before.rgb);
    CHECK(after.rgb == before.rgb);
}

TEST_CASE("mode 7 with mosaic in double width: the same picture, and nothing past its end")
{
    // A corrupted game turned all three on: each block's rows were drawn twice as far down.
    Harness h(testrom::build_text_box(), harmless_noise(), PolicyKind::Skip);
    h.run(30);
    SnesCoreAccess access;
    Rng rng(3);
    for (int i = 0; i < 0x8000; i++)
        Memory.VRAM[i] = uint8_t(rng.range(0, 255));
    for (int i = 0; i < 256; i++)
    {
        S9xSetPPU(uint8_t(i), 0x2121);
        S9xSetPPU(uint8_t(rng.range(0, 255)), 0x2122);
        S9xSetPPU(uint8_t(rng.range(0, 127)), 0x2122);
    }
    S9xSetPPU(7, 0x2105);
    S9xSetPPU(1, 0x212C);
    for (uint16_t reg : { 0x211B, 0x211E }) // the matrix: life size
        S9xSetPPU(0, reg), S9xSetPPU(1, reg);
    for (uint16_t reg : { 0x211C, 0x211D })
        S9xSetPPU(0, reg), S9xSetPPU(0, reg);
    S9xSetPPU(0x0F, 0x2100);
    auto state = headless::save_state();
    auto draw = [&](uint8_t mosaic, uint8_t screen) {
        REQUIRE(headless::load_state(state));
        S9xSetPPU(mosaic, 0x2106);
        S9xSetPPU(screen, 0x2133);
        headless::run_frames(2);
        Picture p;
        REQUIRE(access.picture(p, false));
        return p;
    };
    for (uint8_t mosaic : { 0x31, 0x71, 0xF1 })
        for (uint8_t lines : { 0x00, 0x04 }) // 224 and 239 of them
        {
            CAPTURE(mosaic);
            auto narrow = draw(mosaic, lines), wide = draw(mosaic, uint8_t(lines | 0x08)); // pseudo-hires
            REQUIRE(narrow.w == 256);
            REQUIRE(wide.w == 512);
            REQUIRE(wide.h == narrow.h);
            int differ = 0, colours = 0;
            for (int y = 0; y < narrow.h; y++)
                for (int x = 0; x < 256; x++)
                {
                    auto a = &narrow.rgb[size_t(y * 256 + x) * 3], b = &wide.rgb[size_t(y * 512 + 2 * x + 1) * 3];
                    differ += !std::equal(a, a + 3, b);
                    colours += a[0] || a[1] || a[2];
                }
            CHECK(differ == 0);
            CHECK(colours > 20000);
        }
}

TEST_CASE("what each byte of work RAM does, from the real core (#114)")
{
    Harness h(testrom::build_text_box(), harmless_noise(), PolicyKind::Skip);
    h.run(30);
    SnesCoreAccess access;
    std::span<uint8_t> ram(Memory.RAM, sizeof(Memory.RAM)), rom(Memory.ROM, Memory.CalculatedSize);
    std::vector<uint8_t> before(ram.begin(), ram.end());
    std::vector<ByteEffect> effects;
    ByteProbe probe;
    REQUIRE(probe.start(access, ram, rom, 0, uint32_t(ram.size() - 1)));
    int steps = 0;
    while (!probe.step(access, rom, {}, 40, effects))
    {
        REQUIRE(++steps < 10000);
        CHECK(std::equal(before.begin(), before.end(), ram.begin()));
        CHECK_FALSE(SnesCoreAccess::unseen());
    }
    CHECK(probe.of() >= 3);
    CHECK(probe.of() < 40);
    CHECK(effects[0x13].does == ByteDoes::Shows); // the page: the whole backdrop's colour
    CHECK(effects[0x13].apart == 255);
    CHECK(effects[testrom::kFrameCounterAddr].does == ByteDoes::Nothing); // read, and nothing depends on it
    CHECK(effects[0x5000].does == ByteDoes::Unknown);
    CHECK(std::equal(before.begin(), before.end(), ram.begin()));
    CHECK_FALSE(access.count_ram_reads({})); // only for unseen frames
}

TEST_CASE("a crash that keeps happening: gives up, corruption off, game alive")
{
    // Re-rolling can't help when the only value crashes.
    Harness h(testrom::Crash::Stop, trigger_at(120), PolicyKind::Reroll);
    h.run(2000);
    REQUIRE_FALSE(h.outcomes.empty());
    CHECK(h.outcomes.back().kind == GuardOutcome::GaveUp);
    CHECK_FALSE(h.engine.active());
    CHECK(alive(h));
}

TEST_SUITE("saved moments in the real core")
{
    Recipe busy_noise()
    {
        Rule wram;
        wram.name = "wram";
        wram.range = { Target::WRAM, 0x4000, 0x4FFF };
        wram.op = { .type = OpType::Random, .min = 0, .max = 255 };
        wram.when = { .type = TriggerType::ChancePerFrame, .chance = 0.5 };
        wram.count = 8;
        Rule palette = wram;
        palette.name = "palette";
        palette.range = { Target::CGRAM, 0, 0x1FF };
        palette.op = { .type = OpType::Add, .min = -3, .max = 3 };
        palette.when = { .type = TriggerType::EveryFrames, .every = 4 };
        Recipe r;
        r.name = "busy";
        r.seed = 2024;
        r.rules = { wram, palette };
        return r;
    }

    std::vector<uint8_t> all_wram(Harness & h)
    {
        std::vector<uint8_t> out;
        for (uint32_t a = 0; a < 0x20000; a++)
            out.push_back(h.wram(a));
        return out;
    }

    TEST_CASE("starting from the saved moment replays the same run in the emulator")
    {
        Harness h(testrom::Crash::None, busy_noise(), PolicyKind::Skip);
        h.engine.set_active(false);
        h.engine.hold_starts(true);
        h.run(45); // the game has been running for a while

        h.engine.set_active(true);
        h.run(1);
        REQUIRE(h.starts == std::vector{ RunControl::Started::Fresh });
        auto anchor = h.control.anchor();
        h.run(240);
        auto wram = all_wram(h);
        auto picture = headless::frame_hash();
        auto counter = h.wram(testrom::kFrameCounterAddr);

        h.run(133); // play on
        CHECK(h.wram(testrom::kFrameCounterAddr) != counter);
        h.control.request_start_from(anchor);
        h.engine.reroll(busy_noise().seed);
        h.run(1);
        CHECK(h.starts.back() == RunControl::Started::FromAnchor);
        h.run(240);
        CHECK(h.wram(testrom::kFrameCounterAddr) == counter);
        CHECK(all_wram(h) == wram);
        CHECK(headless::frame_hash() == picture);
        CHECK(h.outcomes.empty());
    }
}

TEST_SUITE("reboots in the real core")
{
    TEST_CASE("booting and resetting the console are not reboots")
    {
        Harness h(testrom::Crash::None, trigger_at(100000), PolicyKind::Skip);
        auto before = h.access.sample().reboots; // a process-wide count
        h.run(120);
        CHECK(h.access.sample().reboots == before);
        S9xSoftReset();
        h.run(120);
        CHECK(h.access.sample().reboots == before);
        CHECK(alive(h));
    }

    TEST_CASE("a game that reboots itself is caught, rolled back, and plays on")
    {
        Harness h(testrom::Crash::Reboot, trigger_at(120), PolicyKind::Skip);
        auto before = h.access.sample().reboots;
        h.run(130);
        CHECK(h.access.sample().reboots == before + 1);
        REQUIRE(h.outcomes.size() == 1);
        CHECK(h.outcomes[0].kind == GuardOutcome::RolledBack);
        CHECK(h.outcomes[0].verdict.signal == CrashSignal::Reboot);
        CHECK(h.outcomes[0].restored_frame < 120);
        h.run(600);
        CHECK(h.outcomes.size() == 1);
        CHECK(alive(h));
        // Rolled back past the reboot: the frame counter never went back to zero.
        CHECK(h.wram(testrom::kFrameCounterAddr) > 100);
    }

    TEST_CASE("a reboot with no corruption before it is left alone")
    {
        Harness h(testrom::Crash::Reboot, trigger_at(100000), PolicyKind::Skip);
        auto before = h.access.sample().reboots;
        h.run(100);
        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue); // the game's own doing
        h.run(60);
        CHECK(h.access.sample().reboots == before + 1);
        CHECK(h.outcomes.empty());
        CHECK(alive(h));
    }
}

TEST_CASE("the memory watch sees the game's frame counter and the recipe's writes")
{
    Rule noise;
    noise.name = "noise";
    noise.range = { Target::WRAM, 0x4000, 0x40FF };
    noise.op = { .type = OpType::Random, .min = 0, .max = 255 };
    noise.when = { .type = TriggerType::EveryFrames, .every = 2 };
    noise.count = 4;
    Recipe r;
    r.name = "noise";
    r.seed = 5;
    r.rules = { noise };
    Harness h(testrom::Crash::None, r, PolicyKind::Skip);

    MemoryWatch watch;
    watch.watch(Target::WRAM, h.memory.size(Target::WRAM));
    for (int i = 0; i < 300; i++)
    {
        h.run(1);
        watch.observe(h.memory, h.engine.event_log(), h.engine.current_frame());
    }
    auto &s = watch.snapshot();
    CHECK(s.heat[testrom::kFrameCounterAddr] > 40.0f); // NMI counts every frame
    CHECK(s.heat[0x3000] == 0.0f);                       // nobody touches it
    uint64_t hits = 0;
    for (uint32_t a = 0x4000; a <= 0x40FF; a++)
        hits += s.hits[a];
    CHECK(hits >= 590); // 150 firings x 4 bytes, minus the odd unchanged value
    CHECK(s.hits[0x3000] == 0u);
    CHECK(s.bytes[testrom::kFrameCounterAddr] == h.wram(testrom::kFrameCounterAddr));
}


void S9xSetCPU(uint8, uint16); // the $42xx/$43xx registers; cpuexec.h pulls in the whole CPU core
void S9xSetPPU(uint8, uint16); // the $21xx registers
extern uint32 *S9xWramReads, *S9xWramWrites;
extern uint8 *S9xWramWritten;

TEST_CASE("the core counts the game's WRAM reads and writes while asked to")
{
    Harness h(testrom::Crash::None, Recipe{}, PolicyKind::Skip);
    h.run(5);
    std::vector<uint32_t> reads(0x20000), writes(0x20000);
    S9xWramReads = reads.data();
    S9xWramWrites = writes.data();
    h.run(60);

    SUBCASE("CPU reads and writes, once a frame each")
    {
        // main: WAI; LDA $10 (once a frame). NMI: INC $11 (a read and a write).
        CHECK(reads[testrom::kTriggerAddr] >= 58);
        CHECK(reads[testrom::kTriggerAddr] <= 62);
        CHECK(writes[testrom::kTriggerAddr] == 0u);
        CHECK(reads[testrom::kFrameCounterAddr] >= 58);
        CHECK(writes[testrom::kFrameCounterAddr] >= 58);
        CHECK(writes[testrom::kFrameCounterAddr] <= 62);
        uint64_t stack = 0; // the NMI pushes its return address and flags
        for (uint32_t a = 0x100; a < 0x200; a++)
            stack += writes[a];
        CHECK(stack >= 4 * 58);
        CHECK(reads[0x3000] + writes[0x3000] == 0u);
    }

    SUBCASE("a DMA from WRAM to OAM reads its source")
    {
        std::fill(reads.begin(), reads.end(), 0);
        S9xSetCPU(0x00, 0x4300); // CPU -> PPU, one register
        S9xSetCPU(0x04, 0x4301); // $2104, OAM data
        S9xSetCPU(0x00, 0x4302); // from $7E:0300
        S9xSetCPU(0x03, 0x4303);
        S9xSetCPU(0x7E, 0x4304);
        S9xSetCPU(0x20, 0x4305); // 32 bytes
        S9xSetCPU(0x00, 0x4306);
        S9xSetCPU(0x01, 0x420B); // go, channel 0
        for (uint32_t a = 0x300; a < 0x320; a++)
            CHECK(reads[a] == 1u);
        CHECK(reads[0x2FF] == 0u);
        CHECK(reads[0x320] == 0u);
    }

    SUBCASE("writes through the WMDATA port count at its address")
    {
        std::fill(writes.begin(), writes.end(), 0);
        S9xSetPPU(0x00, 0x2181); // WRAM address $1:5000
        S9xSetPPU(0x50, 0x2182);
        S9xSetPPU(0x01, 0x2183);
        for (int i = 0; i < 3; i++)
            S9xSetPPU(0xAB, 0x2180);
        CHECK(writes[0x15000] == 1u);
        CHECK(writes[0x15002] == 1u);
        CHECK(writes[0x15003] == 0u);
        CHECK(h.wram(0x15001) == 0xAB);
    }

    S9xWramReads = S9xWramWrites = nullptr;
    h.run(2); // and nothing counts once they're gone
}

TEST_CASE("the access counter feeds the memory watch per frame")
{
    Harness h(testrom::Crash::None, Recipe{}, PolicyKind::Skip);
    MemoryWatch watch;
    watch.watch(Target::WRAM, h.memory.size(Target::WRAM));
    {
        WramAccessCounter counter;
        counter.start();
        CHECK(S9xWramReads != nullptr);
        for (int i = 0; i < 300; i++)
        {
            h.run(1);
            counter.take(watch);
        }
        auto &s = watch.snapshot();
        REQUIRE(s.reads.size() == 0x20000);
        CHECK(s.reads[testrom::kTriggerAddr] == doctest::Approx(1.0).epsilon(0.05)); // LDA $10 a frame
        CHECK(s.writes[testrom::kFrameCounterAddr] == doctest::Approx(1.0).epsilon(0.05)); // INC $11
        CHECK(s.reads[0x3000] == 0.0f);
    }
    CHECK(S9xWramReads == nullptr); // stopped when it went away
    CHECK(S9xWramWrites == nullptr);
}

TEST_SUITE("ROM corruption in the real core")
{
    // The test ROM is 32 KB of LoROM at $00:8000, so ROM offset = address - 0x8000.
    constexpr uint32_t kNmiInc = 0x0030; // INC $11 (E6 11): the frame counter
    constexpr uint32_t kMainWai = 0x0011; // WAI (CB), once a frame in the main loop

    Rule poke_rom(uint32_t offset, uint8_t value, Trigger when)
    {
        Rule r;
        r.name = "poke rom";
        r.range = { Target::ROM, offset, offset };
        r.op = { .type = OpType::Random, .min = value, .max = value };
        r.when = when;
        return r;
    }

    Recipe one(Rule r)
    {
        Recipe recipe;
        recipe.name = "rom";
        recipe.seed = 1;
        recipe.rules = { r };
        return recipe;
    }

    TEST_CASE("the header and vectors are locked, wherever the mapping puts them")
    {
        Harness h(testrom::Crash::None, one(poke_rom(0x7FFC, 0x00, { .type = TriggerType::OnceAtFrame, .frame = 5 })),
                  PolicyKind::Skip);
        auto locked = SnesCoreAccess::locked_rom();
        REQUIRE(locked.size() == 1);
        CHECK(locked[0].first == 0x7FB0); // LoROM: $00:FFB0 is ROM 0x7FB0
        CHECK(locked[0].last == 0x7FFF);
        h.run(20);
        CHECK(h.memory.read(Target::ROM, 0x7FFC) == 0x00); // the reset vector's low byte: $8000
        CHECK(h.memory.read(Target::ROM, 0x7FFD) == 0x80);
        CHECK(h.rom.changed() == 0);
        CHECK(alive(h));
    }

    TEST_CASE("classic: an at_load patch boots with the game (INC becomes DEC, the counter runs backwards)")
    {
        Harness h(testrom::Crash::None, one(poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad })), PolicyKind::Skip);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.run(30); // the clean game counts up
        uint8_t a = h.wram(testrom::kFrameCounterAddr);
        h.run(10);
        CHECK(uint8_t(h.wram(testrom::kFrameCounterAddr) - a) == 10);

        h.engine.set_active(true);
        h.run(1); // the start: patch, power cycle, anchor
        REQUIRE(h.starts.size() == 1);
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xC6);
        CHECK(h.wram(testrom::kFrameCounterAddr) == 0x55); // freshly booted: RAM is 0x55
        h.run(20);
        uint8_t b = h.wram(testrom::kFrameCounterAddr);
        h.run(10);
        CHECK(uint8_t(b - h.wram(testrom::kFrameCounterAddr)) == 10); // down now

        h.engine.set_active(false);
        h.engine.set_recipe({}); // another recipe starts from the clean ROM
        h.engine.set_active(true);
        h.run(1);
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xE6);
    }

    TEST_CASE("the same patch without the reset: the game plays on and runs the changed ROM (UX-34)")
    {
        auto recipe = one(poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad }));
        recipe.reset_at_start = false;
        Harness h(testrom::Crash::None, recipe, PolicyKind::Skip);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.run(30);
        uint8_t a = h.wram(testrom::kFrameCounterAddr);
        h.engine.set_active(true);
        h.run(1);
        REQUIRE(h.starts.size() == 1);
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xC6);
        uint8_t started = h.wram(testrom::kFrameCounterAddr);
        CHECK(uint8_t(started - a + 1) <= 2); // on from where it was, not a boot's 0x55
        h.run(10);
        CHECK(uint8_t(started - h.wram(testrom::kFrameCounterAddr)) == 10); // down now
        CHECK(alive(h));
        CHECK(h.outcomes.empty());
    }

    TEST_CASE("Export ROM: the corrupted bytes, with a checksum that matches them")
    {
        Harness h(testrom::Crash::None, one(poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad })), PolicyKind::Skip);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(1);
        auto image = SnesCoreAccess::rom_image();
        REQUIRE(image.size() == 0x8000);
        CHECK(image[kNmiInc] == 0xC6);
        uint16_t sum = 0;
        for (auto b : image)
            sum = uint16_t(sum + b);
        uint16_t complement = uint16_t(image[0x7FDC] | image[0x7FDD] << 8);
        uint16_t checksum = uint16_t(image[0x7FDE] | image[0x7FDF] << 8);
        CHECK(checksum == sum);
        CHECK(uint16_t(complement ^ checksum) == 0xFFFF);
        CHECK(h.memory.read(Target::ROM, 0x7FDE) != image[0x7FDE]); // the live ROM keeps its header
        auto raw = SnesCoreAccess::rom_image(false);
        CHECK(raw[0x7FDE] == h.memory.read(Target::ROM, 0x7FDE));
    }

    TEST_CASE("Export Patch: the core itself puts the corrupted ROM together from the clean one and the patch (#134)")
    {
        namespace fs = std::filesystem;
        auto name = fs::temp_directory_path() / "s9x-export-patch-test";
        auto sfc = fs::path(name).replace_extension(".sfc"), bps = fs::path(name).replace_extension(".bps");
        std::vector<uint8_t> want;
        {
            Harness h(testrom::Crash::None, one(poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad })), PolicyKind::Skip);
            h.engine.hold_starts(true);
            h.engine.set_active(false);
            h.engine.set_active(true);
            h.run(1);
            want = SnesCoreAccess::rom_image();
            auto clean = h.rom.clean();
            auto patch = bps_patch(clean, want);
            std::ofstream(sfc, std::ios::binary).write(reinterpret_cast<const char *>(clean.data()), long(clean.size()));
            std::ofstream(bps, std::ios::binary).write(reinterpret_cast<const char *>(patch.data()), long(patch.size()));
        }
        bool loaded = headless::load_rom_file(sfc.string());
        auto got = SnesCoreAccess::rom_image(false);
        int patched = Settings.IsPatched;
        fs::remove(sfc);
        fs::remove(bps);
        REQUIRE(loaded);
        CHECK(patched == 2); // the core's word for "with a BPS patch"
        CHECK(got == want);
    }

    TEST_CASE("blame by execution: only the changed byte the game ran into is reverted")
    {
        namespace rare = testrom::rare;
        constexpr uint32_t kPadding = 0x5000; // never run, never read
        Recipe recipe;
        recipe.name = "classic";
        recipe.seed = 1;
        recipe.rules = { poke_rom(rare::kRoutine, 0xDB, { .type = TriggerType::AtLoad }), // INC -> STP
                         poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad }),        // INC -> DEC, harmless
                         poke_rom(kPadding, 0x12, { .type = TriggerType::AtLoad }) };
        Harness h(testrom::build_rare(), recipe, PolicyKind::Skip);
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        RomBlame blame(h.rom);
        blame.attach(map.data(), map.size());
        h.guard.set_byte_blame(&blame);
        h.blame = &blame;
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(200); // boots from the corrupted ROM; the routine hasn't run yet
        CHECK(h.outcomes.empty());
        CHECK(blame.watched() == 3);
        CHECK(blame.used() == 1); // the DEC
        CHECK(alive(h));

        uint8_t runs = h.wram(rare::kRunsAddr);
        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue); // the player goes somewhere new
        h.run(60);
        REQUIRE(h.outcomes.size() == 1); // STP: caught
        auto &out = h.outcomes[0];
        CHECK(out.kind == GuardOutcome::RolledBack);
        CHECK(out.suspects.empty()); // no rule wrote anything near the crash
        CHECK(out.rom_blamed == std::vector<uint32_t>{ rare::kRoutine });
        CHECK(h.memory.read(Target::ROM, rare::kRoutine) == 0xE6); // the STP is gone for good
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xC6);       // the rest of the corruption stays
        CHECK(h.memory.read(Target::ROM, kPadding) == 0x12);
        CHECK(h.rom.changed() == 2);
        CHECK(alive(h));

        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue); // and there again
        h.run(10);
        CHECK(h.outcomes.size() == 1);
        CHECK(h.wram(rare::kRunsAddr) == uint8_t(runs + 1)); // the routine ran, fixed
        CHECK(alive(h));
        tracer.stop();
    }

    TEST_CASE("a resting tracer learns nothing, and learns again after (#104)")
    {
        Harness h(testrom::Crash::None, one(Rule{}), PolicyKind::Skip);
        h.engine.set_active(false);
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        auto known = [&] { return std::count_if(map.data(), map.data() + map.size(), [](uint8_t f) { return f != 0; }); };
        tracer.rest(true);
        h.run(10);
        CHECK(known() == 0);
        CHECK(tracer.tracing());
        tracer.rest(false);
        tracer.rest(false); // twice does nothing
        h.run(10);
        CHECK(known() > 0);
        tracer.stop();
        h.run(10);
        CHECK(alive(h));
    }

    // Learns a code map from the clean game, then runs `rule` as a classic run aimed with it.
    struct Aimed
    {
        CodeMap map{ Memory.CalculatedSize };
        RomTracer tracer;
        Harness h;
        Aimed(Rule rule) : h(testrom::Crash::None, one(rule), PolicyKind::Skip)
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map));
            h.engine.hold_starts(true);
            h.engine.set_active(false);
            h.run(30);
            h.engine.set_code_flags([this] { return std::span<const uint8_t>(map.flags()); });
            h.engine.set_active(true);
            h.run(1);
        }
        ~Aimed() { tracer.stop(); }
    };

    Rule aimed_rule(OpType type, Aim aim)
    {
        Rule r = poke_rom(0, 0, { .type = TriggerType::AtLoad });
        r.range = { Target::ROM, 0, 0x7FFF };
        r.op = { .type = type, .min = 0, .max = 255 };
        r.aim = aim;
        return r;
    }

    TEST_CASE("code ops in the real core: a NOP-out of the only arith instruction stops the frame counter")
    {
        Aimed a(aimed_rule(OpType::NopOut, { .classes = { OpClass::Arith } }));
        CHECK(a.h.engine.aimed_count(0) == 1); // INC $11 in the NMI handler
        CHECK(a.h.memory.read(Target::ROM, kNmiInc) == 0xEA);
        CHECK(a.h.memory.read(Target::ROM, kNmiInc + 1) == 0xEA);
        CHECK(a.h.memory.read(Target::ROM, kNmiInc + 2) == 0x40); // the RTI after it stays
        a.h.run(5); // booted: the reset code cleared the counter
        uint8_t before = a.h.wram(testrom::kFrameCounterAddr);
        a.h.run(20);
        CHECK(a.h.wram(testrom::kFrameCounterAddr) == before);
        CHECK(!(CPU.Flags & HALTED_FLAG));
        CHECK(a.h.outcomes.empty());
    }

    TEST_CASE("code ops in the real core: a branch flip, and operands that keep the code aligned")
    {
        {
            Aimed flip(aimed_rule(OpType::BranchFlip, {}));
            CHECK(flip.h.engine.aimed_count(0) == 1); // the main loop's BNE
            CHECK(flip.h.memory.read(Target::ROM, 0x0016) == 0xF0);
            CHECK(alive(flip.h)); // BEQ falls through to BRA main: still a loop
        }

        Rule operands = aimed_rule(OpType::Random, { .role = Role::Operand });
        operands.count = 3;
        Aimed op(operands);
        REQUIRE(op.h.engine.event_log().size() >= 1);
        for (auto &e : op.h.engine.event_log())
        {
            CAPTURE(e.write.offset);
            CHECK((op.map.at(e.write.offset) & codeflag::Operand));
            CHECK(!(op.map.at(e.write.offset) & codeflag::Opcode));
        }
    }

    TEST_CASE("survivors and pins: a change that proved itself is kept, through crashes and new runs")
    {
        namespace rare = testrom::rare;
        Recipe recipe = one(poke_rom(kNmiInc, 0xC6, { .type = TriggerType::AtLoad })); // INC -> DEC: harmless
        Harness h(testrom::build_rare(), recipe, PolicyKind::Skip);
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        RomBlame blame(h.rom);
        blame.attach(map.data(), map.size());
        h.guard.set_byte_blame(&blame);
        h.blame = &blame;
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(1000); // 15 s and more of use, no crash

        std::span<const uint8_t> now(h.memory.data(Target::ROM), h.memory.size(Target::ROM));
        auto list = find_survivors(blame, h.rom.clean(), now, map.flags(), SnesCoreAccess::rom_addresses());
        REQUIRE(list.size() == 1);
        CHECK(list[0].offset == kNmiInc);
        CHECK(list[0].before == "INC $11");
        CHECK(list[0].after == "DEC $11");
        CHECK(list[0].address == 0x808030);

        // Pin it, then drop the rule that made it: the pin alone keeps it, from the next run on.
        h.engine.add_pins({ { kNmiInc, 0xC6, 0xE6, "count down" } });
        h.engine.remove_rule(0);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(1);
        blame.set_pinned({ kNmiInc });
        CHECK(h.control.last_pins().written == 1);
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xC6);
        CHECK(h.wram(testrom::kFrameCounterAddr) == 0x55); // a pinned ROM boots fresh, like any classic run

        // A crash with the pinned byte in use: something else is blamed, the pin stays.
        h.engine.add_rule(poke_rom(rare::kRoutine, 0xDB, { .type = TriggerType::OnceAtFrame, .frame = 300 }));
        h.run(400);
        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue);
        h.run(60);
        REQUIRE(!h.outcomes.empty());
        CHECK(h.memory.read(Target::ROM, kNmiInc) == 0xC6);
        CHECK(h.memory.read(Target::ROM, rare::kRoutine) == 0xE6);
        CHECK(alive(h));
        tracer.stop();
    }

    TEST_CASE("live: a ROM edit that crashes the game is rolled back and undone")
    {
        Harness h(testrom::Crash::None, one(poke_rom(kMainWai, 0xDB, { .type = TriggerType::OnceAtFrame, .frame = 150 })),
                  PolicyKind::Skip);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(400);
        REQUIRE_FALSE(h.outcomes.empty()); // STP: caught
        CHECK(h.outcomes[0].kind == GuardOutcome::RolledBack);
        CHECK(h.outcomes.size() == 1); // without the undo the STP would stay and crash again
        CHECK(h.memory.read(Target::ROM, kMainWai) == 0xCB); // the WAI is back
        CHECK(alive(h));
    }

    TEST_CASE("reset and keep corrupting: normal at once, no reboot, and a crash after it doesn't bring it back (UX-33)")
    {
        Recipe r;
        r.seed = 1;
        r.patches = { { Target::ROM, 0x3000, { 0x11, 0x22 } } }; // painted: a start power-cycles the game
        auto every = [](Target t, uint32_t at) {
            Rule rule;
            rule.name = "every frame";
            rule.range = { t, at, at };
            rule.op = { .type = OpType::Add, .min = 1, .max = 1 };
            rule.when = { .type = TriggerType::EveryFrames, .every = 1 };
            return rule;
        };
        r.rules = { every(Target::ROM, 0x3100), every(Target::PICTURE, picture::ShiftX), every(Target::VRAM, 0x4000) };
        Harness h(testrom::Crash::Stop, r, PolicyKind::Skip);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        h.run(200);
        uint8_t clean = h.rom.clean()[0x3100];
        CHECK(h.memory.read(Target::ROM, 0x3100) != clean);
        CHECK(h.memory.read(Target::PICTURE, picture::ShiftX) != 0);
        CHECK(h.rom.changed() == 3);

        auto timeline = h.access.timeline();
        auto frame = h.engine.current_frame();
        h.engine.set_rule_enabled(0, false); // so what is seen after it is the reset, not the next change
        h.engine.set_rule_enabled(1, false);
        h.engine.set_rule_enabled(2, false);
        h.reset.ask_all();
        h.run(1);
        CHECK(h.access.timeline() == timeline); // not reset, no state loaded
        CHECK(h.engine.current_frame() == frame + 1);
        CHECK(h.engine.active());
        CHECK(h.rom.changed() == 0);
        CHECK(h.memory.read(Target::PICTURE, picture::ShiftX) == 0);
        CHECK(h.memory.read(Target::VRAM, 0x4000) == 0);

        // The game crashes soon after: the guard goes back to before the reset, and it's done again.
        h.run(5);
        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue);
        h.run(60);
        REQUIRE_FALSE(h.outcomes.empty());
        CHECK(h.outcomes[0].kind == GuardOutcome::RolledBack);
        CHECK(h.outcomes[0].restored_frame < frame + 1);
        REQUIRE(h.resets.size() == 2);
        CHECK(h.resets[1].again);
        CHECK(h.rom.changed() == 0);
        CHECK(h.memory.read(Target::PICTURE, picture::ShiftX) == 0);
        CHECK(h.memory.read(Target::VRAM, 0x4000) == 0);
        CHECK(alive(h));
    }

    // Paint (#66): drafted, applied as a batch with a restore point, watched for ten seconds.
    struct Painting
    {
        RecipePaintStore store;
        PaintHistory history{ store };
        PaintWatch watch;
        explicit Painting(Harness &h) : store(h.rom, h.engine) {}

        PaintWatch::Outcome play(Harness &h, int frames)
        {
            PaintWatch::Outcome out;
            for (int i = 0; i < frames && out.result == PaintWatch::Result::Nothing; i++)
            {
                h.run(1);
                out = watch.observe(h.access.sample());
            }
            return out;
        }
    };

    TEST_CASE("paint: a stroke that stops the game is taken back after Apply, with corruption off")
    {
        Harness h(testrom::Crash::None, Recipe{}, PolicyKind::Skip);
        h.engine.set_active(false); // not corrupting: the crash guard isn't watching
        Painting p(h);
        h.run(30);
        p.history.stroke(Target::ROM, { { kMainWai, 0xDB } }); // STP over the main loop's WAI
        CHECK(h.memory.read(Target::ROM, kMainWai) == 0xCB);   // drafted: not in the game
        CHECK(alive(h));

        auto restore = h.access.save_state();
        auto applied = p.history.apply();
        REQUIRE(applied);
        p.watch.arm(restore, applied->entry);
        CHECK(h.memory.read(Target::ROM, kMainWai) == 0xDB);
        CHECK(patch_byte(h.engine.recipe().patches, Target::ROM, kMainWai) == 0xDB);

        auto out = p.play(h, 120);
        REQUIRE(out.result == PaintWatch::Result::Crashed);
        CHECK(out.verdict->signal == CrashSignal::CpuStopped);
        CHECK(h.outcomes.empty()); // the guard never saw it
        REQUIRE(h.access.load_state(out.state));
        CHECK(p.history.take_back(out.entry));
        CHECK(h.memory.read(Target::ROM, kMainWai) == 0xCB);
        CHECK_FALSE(patch_byte(h.engine.recipe().patches, Target::ROM, kMainWai));
        CHECK(p.history.draft().at(kMainWai) == 0xDB); // back in the draft, to change
        CHECK(alive(h));
    }

    TEST_CASE("paint: the eraser gives applied ROM paint its clean byte back at Apply, and takes RAM paint out of the recipe")
    {
        Harness h(testrom::Crash::None, Recipe{}, PolicyKind::Skip);
        h.engine.set_active(false);
        Painting p(h);
        h.run(30);
        constexpr uint32_t kData = 0x3000; // padding the game never runs
        uint8_t clean = h.memory.read(Target::ROM, kData);
        uint8_t clean2 = h.memory.read(Target::ROM, kData + 1);
        p.history.stroke(Target::ROM, { { kData, uint8_t(clean ^ 0x55) }, { kData + 1, uint8_t(clean2 ^ 0x66) } });
        REQUIRE(p.history.apply());
        CHECK(h.memory.read(Target::ROM, kData) == uint8_t(clean ^ 0x55));
        CHECK(h.rom.changed() == 2);

        p.history.erase(Target::ROM, { kData, kData + 7 }); // the second wasn't painted
        p.history.end_stroke();
        CHECK(h.memory.read(Target::ROM, kData) == uint8_t(clean ^ 0x55)); // drafted
        CHECK(p.history.erasing() == std::set<uint32_t>{ kData });
        auto applied = p.history.apply();
        REQUIRE(applied);
        CHECK(applied->bytes == 1);
        CHECK(h.memory.read(Target::ROM, kData) == clean); // the clean game's byte
        CHECK(h.memory.read(Target::ROM, kData + 1) == uint8_t(clean2 ^ 0x66));
        CHECK_FALSE(patch_byte(h.engine.recipe().patches, Target::ROM, kData));
        CHECK(patch_byte(h.engine.recipe().patches, Target::ROM, kData + 1));
        CHECK(h.rom.changed() == 1);
        h.run(60);
        CHECK(alive(h));

        // Undo: the paint is back, in the game and the recipe.
        CHECK(p.history.undo());
        CHECK(h.memory.read(Target::ROM, kData) == uint8_t(clean ^ 0x55));
        CHECK(patch_byte(h.engine.recipe().patches, Target::ROM, kData) == uint8_t(clean ^ 0x55));

        // RAM: the patch goes, the byte is the game's.
        p.history.stroke(Target::WRAM, { { 0x1F00, 0x42 } });
        CHECK(patch_byte(h.engine.recipe().patches, Target::WRAM, 0x1F00) == 0x42);
        p.history.erase(Target::WRAM, { 0x1F00 });
        p.history.end_stroke();
        CHECK_FALSE(patch_byte(h.engine.recipe().patches, Target::WRAM, 0x1F00));
        CHECK(h.memory.read(Target::WRAM, 0x1F00) == 0x42); // as it is, until the game or the next run changes it
    }

    TEST_CASE("paint: a stroke the game survives for ten seconds stays, in the game and the recipe")
    {
        Harness h(testrom::Crash::None, Recipe{}, PolicyKind::Skip);
        h.engine.set_active(false);
        Painting p(h);
        h.run(30);
        constexpr uint32_t kData = 0x3000; // padding the game never runs
        uint8_t clean = h.memory.read(Target::ROM, kData);
        p.history.stroke(Target::ROM, { { kData, 0x55 }, { kData + 1, 0x66 } });
        auto restore = h.access.save_state();
        auto applied = p.history.apply();
        REQUIRE(applied);
        p.watch.arm(restore, applied->entry);
        auto out = p.play(h, int(PaintWatch::kFrames) + 10);
        CHECK(out.result == PaintWatch::Result::Kept);
        CHECK(h.memory.read(Target::ROM, kData) == 0x55);
        CHECK(patch_byte(h.engine.recipe().patches, Target::ROM, kData + 1) == 0x66);
        CHECK(alive(h));
        // Undo still takes it out, by hand.
        CHECK(p.history.undo());
        CHECK(h.memory.read(Target::ROM, kData) == clean);
        CHECK_FALSE(patch_byte(h.engine.recipe().patches, Target::ROM, kData));
    }
}

extern uint8 S9xOpLengthsM0X0[256], S9xOpLengthsM0X1[256], S9xOpLengthsM1X0[256], S9xOpLengthsM1X1[256];

TEST_SUITE("the code map tracer in the real core")
{
    namespace cf = codeflag;
    namespace tr = testrom::traced;

    TEST_CASE("instruction lengths agree with the core's own tables")
    {
        for (int op = 0; op < 256; op++)
        {
            CAPTURE(op);
            CHECK(op_length(uint8_t(op), false, false) == S9xOpLengthsM0X0[op]);
            CHECK(op_length(uint8_t(op), false, true) == S9xOpLengthsM0X1[op]);
            CHECK(op_length(uint8_t(op), true, false) == S9xOpLengthsM1X0[op]);
            CHECK(op_length(uint8_t(op), true, true) == S9xOpLengthsM1X1[op]);
        }
    }

    TEST_CASE("it marks opcodes, operands, widths, data reads and DMA, byte for byte")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_traced()));
        SnesCoreAccess::watch_resets();
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        headless::run_frames(10);
        tracer.stop();
        CHECK(!(CPU.Flags & HALTED_FLAG));

        auto at = [&](uint32_t o) { return uint8_t(map.at(o) & cf::All); }; // without the touched bit
        uint32_t n = tr::kNmi;
        CHECK(at(n + 0) == cf::Opcode); // REP: no width of its own
        CHECK(at(n + 1) == cf::Operand);
        CHECK(at(n + 2) == (cf::Opcode | cf::Op16)); // LDA #$1234
        CHECK(at(n + 3) == (cf::Operand | cf::Op16));
        CHECK(at(n + 4) == (cf::Operand | cf::Op16));
        CHECK(at(n + 5) == (cf::Opcode | cf::Op16)); // LDA $9000: its operand isn't data
        CHECK(at(n + 6) == (cf::Operand | cf::Op16));
        CHECK(at(n + 7) == (cf::Operand | cf::Op16));
        CHECK(at(n + 8) == cf::Opcode); // SEP
        CHECK(at(n + 10) == (cf::Opcode | cf::Op8)); // LDA #$05
        CHECK(at(n + 11) == (cf::Operand | cf::Op8));
        CHECK(at(n + 12) == (cf::Opcode | cf::Op8)); // LDA long
        CHECK(at(n + 15) == (cf::Operand | cf::Op8));
        CHECK(at(n + 0x34) == cf::Opcode); // RTI
        CHECK(at(n + 0x35) == 0);          // never runs

        CHECK(at(tr::kTable + 0) == cf::Data); // the 16-bit read
        CHECK(at(tr::kTable + 1) == cf::Data);
        CHECK(at(tr::kTable + 2) == 0);
        CHECK(at(tr::kTable + 0x10) == cf::Data); // the 8-bit read
        CHECK(at(tr::kTable + 0x11) == 0);

        CHECK(at(tr::kDmaSource) == cf::Dma);
        CHECK(at(tr::kDmaSource + tr::kDmaBytes - 1) == cf::Dma);
        CHECK(at(tr::kDmaSource + tr::kDmaBytes) == 0);

        CHECK(at(0x0000) == cf::Opcode);            // SEI, in emulation mode
        CHECK(at(0x0003) == (cf::Opcode | cf::Op8)); // STZ $10
        CHECK(at(0x0011) == cf::Opcode);            // WAI in the main loop
        CHECK(at(0x0030) == cf::Opcode);            // the JMP to the handler
        CHECK(at(0x0031) == cf::Operand);
        CHECK((at(0x7FEA) & cf::Data)); // the NMI vector, read by the CPU
        CHECK(at(0x5000) == 0);         // padding nobody touches

        // Every byte used carries the touched bit too, and nothing else does.
        for (uint32_t o : { n, n + 3, n + 0x34, tr::kTable, tr::kTable + 0x10, tr::kDmaSource, 0x0011u, 0x7FEAu })
        {
            CAPTURE(o);
            CHECK((map.at(o) & cf::Touched));
        }
        for (uint32_t o : { n + 0x35, tr::kTable + 2, tr::kDmaSource + tr::kDmaBytes, 0x5000u })
        {
            CAPTURE(o);
            CHECK(map.at(o) == 0);
        }

        auto c = map.coverage();
        CHECK(c.data == 5); // the table bytes and the NMI vector
        CHECK(c.dma == size_t(tr::kDmaBytes));
        CHECK(c.both_widths == 0);
    }

    TEST_CASE("live heat: what ran and was read this frame glows, padding doesn't")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_traced()));
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        RomHeat heat;
        heat.reset(map.size());
        headless::run_frames(3);
        heat.observe(map.data(), map.size()); // starts watching: only clears
        CHECK(heat.level(tr::kNmi) == 0);
        headless::run_frames(1);
        heat.observe(map.data(), map.size());
        tracer.stop();
        CHECK(heat.level(tr::kNmi) == 255);    // the handler ran
        CHECK(heat.level(tr::kTable) == 255);  // its table was read
        CHECK(heat.level(tr::kDmaSource) == 255); // and DMA copied from here
        CHECK(heat.level(0x5000) == 0);        // padding nobody touches
        CHECK(heat.level(0x0000) == 0);        // the reset code ran long ago, not this frame
        CHECK(!(map.at(tr::kNmi) & codeflag::Touched));
    }

    TEST_CASE("ROM offsets get the CPU addresses a LoROM game runs them from")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_traced()));
        auto where = SnesCoreAccess::rom_addresses();
        REQUIRE(where.chunks.size() == 8); // 32 KB
        CHECK(where.cpu_address(0x0000) == 0x808000);
        CHECK(where.cpu_address(tr::kNmi) == 0x808040);
        CHECK(where.cpu_address(0x7FFF) == 0x80FFFF);
        CHECK(where.cpu_address(0x8000) == std::nullopt);
    }

    TEST_CASE("it records nothing once stopped, and puts every table entry back")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_traced()));
        SnesCoreAccess::watch_resets();
        auto before = RomTracer::opcode_tables();
        CodeMap map(Memory.CalculatedSize);
        {
            RomTracer tracer;
            REQUIRE(tracer.start(map));
            CHECK(RomTracer::opcode_tables() != before);
            CHECK(!RomTracer().start(map)); // one at a time
        } // stops when it goes
        CHECK(RomTracer::opcode_tables() == before);
        headless::run_frames(5);
        CHECK(map.coverage().seen == 0);
        CodeMap wrong(Memory.CalculatedSize + 1);
        CHECK(!RomTracer().start(wrong));
    }

    TEST_CASE("it chains with the reset watch, which keeps counting reboots")
    {
        Harness h(testrom::Crash::Reboot, trigger_at(100000), PolicyKind::Skip);
        auto watched = RomTracer::opcode_tables();
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        auto before = h.access.sample().reboots;
        h.run(100);
        h.memory.write(Target::WRAM, testrom::kTriggerAddr, testrom::kTriggerValue);
        h.run(60);
        CHECK(h.access.sample().reboots == before + 1);
        // Resetting the console moves the reset watch; the tracer stays on top of it.
        h.access.reset_console();
        h.run(30);
        CHECK((map.at(0x0018) & cf::All) == cf::Opcode); // the JML back to reset
        CHECK((map.at(0x0019) & cf::All) == cf::Operand);
        tracer.stop();
        CHECK(RomTracer::opcode_tables() == watched);
        CHECK(alive(h));
    }
}

TEST_SUITE("jump tables in the real core")
{
    namespace dp = testrom::dispatch;

    TEST_CASE("the tracer notes both kinds of dispatch, and the tables are found behind them")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        SnesCoreAccess::watch_resets();
        CodeMap map(Memory.CalculatedSize);
        JumpLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map, &log));
        headless::run_frames(20);
        tracer.stop();
        SnesCoreAccess::unwatch_resets();
        CHECK(!(CPU.Flags & HALTED_FLAG));

        for (int i = 0; i < dp::kEntries; i++)
        {
            CAPTURE(i);
            CHECK(Memory.RAM[dp::kCounts + i] > 0); // every routine ran
            CHECK(Memory.RAM[dp::kRamCounts + i] > 0);
            auto routine = 0x008000 + dp::kRoutines + 0x10 * uint32_t(i);
            auto direct = log.all().find(JumpKey{ dp::kSite, dp::kTable + 2 * uint32_t(i), routine });
            REQUIRE(direct != log.all().end());
            CHECK(direct->second.opcode == jumpop::JsrIndexed);
            auto through = log.all().find(JumpKey{ dp::kRamSite, kNoEntry, 0x008000 + dp::kRamRoutines + 0x10 * uint32_t(i) });
            REQUIRE(through != log.all().end());
            CHECK(through->second.opcode == jumpop::JmpPointer);
        }
        CHECK(log.size() == size_t(2 * dp::kEntries));

        auto offsets = SnesCoreAccess::rom_offsets();
        CHECK(offsets.offset(0x008100) == dp::kRoutines);
        CHECK(offsets.offset(0x808100) == dp::kRoutines); // a mirror
        CHECK(offsets.offset(0x7E0000) == std::nullopt);  // WRAM
        CHECK(offsets.offset(0x002100) == std::nullopt);  // I/O

        std::span<const uint8_t> rom(Memory.ROM, Memory.CalculatedSize);
        auto found = find_jump_tables(log, rom, map.flags(), offsets);
        REQUIRE(found.tables.size() == 2);
        auto &direct = found.tables[0];
        CHECK(direct.site == dp::kSite);
        CHECK(direct.kind == JumpKind::Direct);
        CHECK(direct.first() == dp::kTable);
        CHECK(direct.seen() == size_t(dp::kEntries));
        CHECK(direct.likely() == 1); // the fifth entry, which points at routine 0
        auto &through = found.tables[1];
        CHECK(through.site == dp::kRamSite);
        CHECK(through.kind == JumpKind::ThroughRam);
        CHECK(through.first() == dp::kRamTable);
        CHECK(through.seen() == size_t(dp::kEntries));
        CHECK(through.likely() == 0);
        CHECK(found.pointer_jumps == 0);
        CHECK(found.ambiguous == 0);
    }

    TEST_CASE("the tracer finds the state variable behind both dispatches, and state jumps aim at it (#28, #33)")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        std::vector<uint8_t> clean(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
        S9xCorruptFrameHook = [] { SnesCoreAccess().note_frame_start(); };
        CodeMap map(Memory.CalculatedSize);
        JumpLog jumps;
        StateLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map, &jumps));
        tracer.note_states(&log, clean);

        // Neither a run ahead nor corrupted play teaches it.
        tracer.note_jumps(false);
        headless::run_frames(10);
        CHECK(log.empty());
        CHECK_FALSE(RomTracer::state_in_play(0x11));
        tracer.note_jumps(true);
        tracer.learn_states(false);
        headless::run_frames(10);
        CHECK(log.empty());
        CHECK(RomTracer::state_in_play(0x11)); // still knows what the game is using now
        RomTracer::forget_state_reads();
        CHECK_FALSE(RomTracer::state_in_play(0x11));
        tracer.learn_states(true);
        headless::run_frames(100);
        CHECK(RomTracer::state_in_play(0x11));
        CHECK_FALSE(RomTracer::state_in_play(0x400));

        // The counter's low two bits pick, so past 3 the byte is no rule's: held to 0..3 here.
        CHECK_FALSE(log.empty());
        StateLog low;
        tracer.note_states(&low, clean);
        for (int i = 0; i < 120; i++)
        {
            Memory.RAM[0x11] &= 3;
            headless::run_frames(1);
        }
        tracer.stop();
        S9xCorruptFrameHook = nullptr;
        CHECK_FALSE(RomTracer::state_in_play(0x11));
        auto found = find_state_variables(low);
        REQUIRE(found.size() == 2); // both jumps go by it
        for (auto &v : found)
        {
            CHECK((v.site == dp::kSite || v.site == dp::kRamSite));
            CHECK(v.through_pointer == (v.site == dp::kRamSite));
            CHECK(v.stride == 2);
            CHECK(v.bias == (v.through_pointer ? dp::kRamTable : 0));
            REQUIRE(v.places.size() == 1);
            CHECK(v.places[0].address == 0x11);
            CHECK(v.values.size() == size_t(dp::kEntries));
        }
    }

    TEST_CASE("the tracer finds the table two instructions read with one index (#27)")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        CodeMap map(Memory.CalculatedSize);
        TableLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        headless::run_frames(20);
        CHECK(log.all().empty()); // nothing until asked
        tracer.note_tables(&log);
        headless::run_frames(20);
        tracer.stop();
        size_t noted = log.all().size();
        headless::run_frames(5);
        CHECK(log.all().size() == noted);
        auto tables = find_tables(log);
        REQUIRE(tables.size() == 1); // LDA $9200,X and LDA $9201,X
        CHECK(tables[0].columns.size() == 2);
        CHECK(tables[0].columns[0].zero == dp::kRamTable);
        CHECK(tables[0].records.size() == size_t(dp::kEntries));
        CHECK(tables[0].stride == 2);
    }

    TEST_CASE("the tracer finds both script engines, their commands and lengths (#43)")
    {
        namespace sc = testrom::script;
        auto image = testrom::build_script();
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(image));
        std::vector<uint8_t> clean(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
        CodeMap map(Memory.CalculatedSize);
        JumpLog jumps;
        ScriptLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map, &jumps));
        tracer.note_scripts(&log, clean);
        headless::run_frames(300);
        tracer.stop();
        CHECK(!(CPU.Flags & HALTED_FLAG));
        CHECK(Memory.RAM[0x50] != 0); // A's command 1 ran

        auto engines = find_script_engines(log);
        REQUIRE(engines.size() == 2);
        const ScriptEngine *a = nullptr, *b = nullptr;
        for (auto &e : engines)
            (e.site == sc::kSiteA ? a : b) = &e;
        REQUIRE(a);
        REQUIRE(b);

        CHECK_FALSE(a->through_pointer);
        CHECK(a->stride == 2);
        CHECK(a->bias == 0);
        CHECK(a->dispatches == a->site_dispatches);
        CHECK(a->places.size() == size_t(sc::kCommandsA));
        CHECK(a->first == sc::kScriptA);
        REQUIRE(a->commands.size() == 4);
        CHECK(a->commands.at(0).length == 1);
        CHECK(a->commands.at(1).length == 2);
        CHECK(a->commands.at(2).length == 3);
        CHECK_FALSE(a->commands.at(3).usable()); // back to the start: it never steps forward
        CHECK(a->commands.at(1).handler == 0x008110);

        CHECK(b->site == sc::kSiteB);
        CHECK(b->through_pointer);
        CHECK(b->stride == 2);
        CHECK(b->bias == sc::kTableB);
        CHECK(b->places.size() == size_t(sc::kCommandsB));
        REQUIRE(b->commands.size() == 5);
        CHECK(b->commands.at(0).length == 1);
        CHECK(b->commands.at(1).length == 2);
        CHECK(b->commands.at(2).length == 1);
        CHECK(b->commands.at(3).length == 3);
        CHECK(b->same_length(1) == std::vector<uint8_t>{ 0, 2 });
    }

    TEST_CASE("the script log learns only from real frames and from the clean ROM (#43)")
    {
        namespace sc = testrom::script;
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_script()));
        std::vector<uint8_t> clean(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
        CodeMap map(Memory.CalculatedSize);
        ScriptLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        tracer.note_scripts(&log, clean);
        // A run ahead (test-ahead, Try 5 s Ahead, F8's check) pauses it.
        tracer.note_jumps(false);
        headless::run_frames(30);
        CHECK(log.empty());
        tracer.note_jumps(true);
        // A rule changed A's first command from 0 to 1 in the live ROM: the game now runs 1 there,
        // but the log keeps what the script says.
        Memory.ROM[sc::kScriptA] = 0x01;
        headless::run_frames(60);
        tracer.stop();
        Memory.ROM[sc::kScriptA] = clean[sc::kScriptA];
        REQUIRE(log.all().count(sc::kSiteA));
        bool seen = false;
        for (auto &[key, c] : log.all().at(sc::kSiteA).candidates)
            if (auto p = c.places.find(sc::kScriptA); p != c.places.end())
            {
                seen = true;
                CHECK(p->second.value == 0x00);
            }
        CHECK(seen);
        // Without a clean ROM of the right size it notes nothing.
        ScriptLog none;
        REQUIRE(tracer.start(map));
        tracer.note_scripts(&none, std::span<const uint8_t>(clean.data(), 16));
        headless::run_frames(10);
        tracer.stop();
        CHECK(none.empty());
    }

    TEST_CASE("a pointer swap makes the dispatcher run another real routine, both kinds")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        CodeMap map(Memory.CalculatedSize);
        JumpLog log;
        RomTracer tracer;
        REQUIRE(tracer.start(map, &log));
        headless::run_frames(20);
        tracer.stop();
        std::span<const uint8_t> rom(Memory.ROM, Memory.CalculatedSize);
        auto tables = find_jump_tables(log, rom, map.flags(), SnesCoreAccess::rom_offsets()).tables;

        CoreMemory memory;
        for (auto [table, counts, routines] : { std::tuple{ dp::kTable, dp::kCounts, dp::kRoutines },
                                                std::tuple{ dp::kRamTable, dp::kRamCounts, dp::kRamRoutines } })
        {
            CAPTURE(table);
            auto slots = swap_slots(tables, table, table + 1, false); // entry 0 only
            REQUIRE(slots.size() == 1);
            CHECK(slots[0].donors.size() == size_t(dp::kEntries - 1));
            Rng rng(5);
            CHECK(apply_pointer_swap(slots, { 0 }, false, memory, rng).size() >= 1);
            uint16_t now = uint16_t(Memory.ROM[table] | (Memory.ROM[table + 1] << 8));
            int k = (now - 0x8000 - int(routines)) / 0x10;
            REQUIRE(k >= 1);
            REQUIRE(k < dp::kEntries);
            for (int i = 0; i < dp::kEntries; i++)
                Memory.RAM[counts + i] = 0;
            headless::run_frames(8); // each entry comes up twice
            CHECK(Memory.RAM[counts] == 0);     // routine 0 no longer runs...
            CHECK(Memory.RAM[counts + k] == 4); // ...routine k runs in its place, and for its own entry
            CHECK(!(CPU.Flags & HALTED_FLAG));
        }
    }

    TEST_CASE("without a jump log the tracer notes nothing and still records the map")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        REQUIRE(tracer.start(map));
        headless::run_frames(5);
        tracer.stop();
        CHECK((map.at(dp::kSite) & codeflag::Opcode));
    }
}

TEST_SUITE("instant revert in the real core")
{
    namespace dr = testrom::derail;

    // The derail ROM with its code map learned, the blame and the instant revert wired up,
    // and corruption on with nothing in the recipe: changes are made by hand below.
    struct Derailing
    {
        Harness h;
        CodeMap map{ 0 };
        RomTracer tracer;
        DerailWatch watch;
        RomBlame blame{ h.rom };
        InstantRevert instant;

        explicit Derailing(const std::vector<uint8_t> &image, bool on = true, Recipe recipe = {})
            : h(image, std::move(recipe), PolicyKind::Skip)
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map));
            tracer.watch_derails(&watch);
            blame.attach(map.data(), map.size());
            h.guard.set_byte_blame(&blame);
            h.blame = &blame;
            h.tracer = &tracer;
            h.watch = &watch;
            instant.set_enabled(on);
            h.instant = &instant;
            REQUIRE(h.engine.active());
            h.run(30); // the clean game: the map learns its code
        }
        uint8_t rom(uint32_t o) { return h.memory.read(Target::ROM, o); }
    };

    TEST_CASE("a branch into the middle of an instruction is put back within the frame")
    {
        Derailing d(testrom::build_derail());
        CHECK((d.map.at(dr::kStp) & codeflag::Code) == codeflag::Operand);
        d.h.rom.write(Target::ROM, dr::kInnocent, 0x15); // INC $15: harmless
        d.h.rom.write(Target::ROM, dr::kBranch, 0x02);   // BRA +2: onto the STP
        uint8_t frames = d.h.wram(testrom::kFrameCounterAddr);
        uint8_t runs = d.h.wram(dr::kRunsAddr);
        d.h.run(1);
        REQUIRE(d.h.reverts.size() == 1);
        auto &r = d.h.reverts[0];
        CHECK(r.kind == Landing::MidInstruction);
        CHECK(r.pc == 0x008000 + dr::kStp);
        CHECK(r.offsets == std::vector<uint32_t>{ dr::kBranch });
        CHECK(d.rom(dr::kBranch) == 0x00);
        CHECK(d.rom(dr::kInnocent) == 0x15); // ran 160 instructions before: out of the window
        // The frame never happened: the counters are where they were, the CPU isn't stopped.
        CHECK(d.h.wram(testrom::kFrameCounterAddr) == frames);
        CHECK(d.h.wram(dr::kRunsAddr) == runs);
        CHECK(!(CPU.Flags & HALTED_FLAG));
        // The STP was never marked as an opcode: the map stopped learning at the landing.
        CHECK(!(d.map.at(dr::kStp) & codeflag::Opcode));

        d.h.run(20);
        CHECK(d.h.outcomes.empty()); // the guard never saw a crash
        CHECK(d.h.reverts.size() == 1);
        CHECK(uint8_t(d.h.wram(testrom::kFrameCounterAddr) - frames) == 20);
        CHECK(uint8_t(d.h.wram(dr::kRunsAddr) - runs) == 20);
        CHECK(d.h.rom.changed() == 1);
        CHECK(d.instant.total() == 1);
        CHECK(alive(d.h));
    }

    // #57: after a landing the map learns nothing more that frame, but the blame still sees
    // the changed bytes the game runs. (The slow opcode table's half isn't reached: the core
    // only runs it for an instruction crossing the end of a bank.)
    TEST_CASE("after a landing, changed bytes run later in the frame still count as used")
    {
        namespace la = testrom::landing;
        Derailing d(testrom::build_landing(), false); // no instant revert: the frame stands
        REQUIRE((d.map.at(la::kLanding) & codeflag::Code) == codeflag::Operand);
        d.h.rom.write(Target::ROM, la::kInnocent, 0x17);
        uint8_t runs = d.h.wram(la::kRunsAddr);
        d.h.run(1);
        // No landing yet: ordinary uses.
        REQUIRE(d.blame.use(la::kInnocent));
        CHECK(d.blame.use(la::kInnocent)->frames_used == 1);
        CHECK(d.tracer.seen_after_landing() == 0);

        d.h.rom.write(Target::ROM, la::kBranch, 0x01); // BRA +1: onto the NOP in LDA #$EA
        d.h.run(1);
        CHECK(uint8_t(d.h.wram(la::kRunsAddr) - runs) == 2); // the game went on
        CHECK(d.blame.use(la::kInnocent)->frames_used == 2);
        CHECK(d.tracer.seen_after_landing() == 1);
        // Nothing taught: the landing is still only an operand.
        CHECK((d.map.at(la::kLanding) & codeflag::Code) == codeflag::Operand);
        d.h.run(5);
        CHECK(d.blame.use(la::kInnocent)->frames_used == 7);
        CHECK(d.tracer.seen_after_landing() == 6);
        CHECK((d.map.at(la::kLanding) & codeflag::Code) == codeflag::Operand);
        CHECK(alive(d.h));
    }

    TEST_CASE("blind after a landing (as before #57, for measuring), they go unseen")
    {
        namespace la = testrom::landing;
        Derailing d(testrom::build_landing(), false);
        d.tracer.set_blind_after_landing(true);
        d.h.rom.write(Target::ROM, la::kInnocent, 0x17);
        d.h.rom.write(Target::ROM, la::kBranch, 0x01);
        d.h.run(3);
        REQUIRE(d.blame.use(la::kInnocent));
        CHECK(d.blame.use(la::kInnocent)->frames_used == 0);
        CHECK(d.blame.use(la::kBranch)->frames_used == 3); // ran before the landing
        CHECK(d.tracer.seen_after_landing() == 0);
    }

    TEST_CASE("switched off, the guard catches the same crash as before")
    {
        Derailing d(testrom::build_derail(), false);
        d.h.rom.write(Target::ROM, dr::kBranch, 0x02);
        d.h.run(5);
        CHECK(d.h.reverts.empty());
        REQUIRE(d.h.outcomes.size() == 1);
        CHECK(d.h.outcomes[0].verdict.signal == CrashSignal::CpuStopped);
        CHECK(d.h.outcomes[0].rom_blamed == std::vector<uint32_t>{ dr::kBranch });
        CHECK(d.rom(dr::kBranch) == 0x00);
        CHECK(alive(d.h));
    }

    TEST_CASE("a changed byte that never sends the CPU astray stays")
    {
        Derailing d(testrom::build_derail());
        d.h.rom.write(Target::ROM, dr::kInnocent, 0x15);
        d.h.run(60);
        CHECK(d.h.reverts.empty());
        CHECK(d.h.outcomes.empty());
        CHECK(d.rom(dr::kInnocent) == 0x15);
        CHECK(d.h.wram(0x15) > 0);
        CHECK(alive(d.h));
    }

    TEST_CASE("a jump table entry pointing into the middle of a routine is put back; a swapped one stays")
    {
        namespace dp = testrom::dispatch;
        Derailing d(testrom::build_dispatch());
        // Entry 1 one byte on: into routine 1's operand. Entry 2 pointing at routine 3: a swap.
        uint32_t bad = dp::kTable + 2, swapped = dp::kTable + 4;
        d.h.rom.write(Target::ROM, bad, uint8_t(d.rom(bad) + 1));
        d.h.rom.write(Target::ROM, swapped, uint8_t(dp::kRoutines + 0x30));
        d.h.run(8);
        REQUIRE(d.h.reverts.size() == 1);
        CHECK(d.h.reverts[0].kind == Landing::MidInstruction);
        CHECK(d.h.reverts[0].offsets == std::vector<uint32_t>{ bad });
        CHECK(d.rom(bad) == uint8_t(dp::kRoutines + 0x10));
        CHECK(d.rom(swapped) == uint8_t(dp::kRoutines + 0x30));
        CHECK(d.h.outcomes.empty());
        CHECK(alive(d.h));
    }

    Recipe live_branch_and_innocent()
    {
        Recipe r;
        r.name = "live";
        r.seed = 5;
        Rule bad;
        bad.name = "bad branch";
        bad.range = { Target::ROM, dr::kBranch, dr::kBranch };
        bad.op = { .type = OpType::Random, .min = 2, .max = 2 }; // onto the STP, every pick
        bad.when = { .type = TriggerType::EveryFrames, .every = 60 };
        r.rules.push_back(bad);
        Rule fine = bad;
        fine.name = "innocent";
        fine.range = { Target::ROM, dr::kInnocent, dr::kInnocent };
        fine.op = { .type = OpType::Random, .min = 0x15, .max = 0x15 };
        r.rules.push_back(fine);
        return r;
    }

    TEST_CASE("test before applying: a live change that would branch onto the STP never reaches the game")
    {
        Derailing d(testrom::build_derail(), true, live_branch_and_innocent());
        InFrameTester ahead;
        ahead.set_config({ .frames = 60, .tries = 3 });
        d.h.ahead = &ahead;
        d.h.map = &d.map;
        uint32_t reboots = d.h.access.sample().reboots;
        uint8_t frames = d.h.wram(testrom::kFrameCounterAddr);
        d.h.run(130); // two firings (frames 60 and 120) after the warm-up's 30
        REQUIRE(!d.h.tests.empty());
        for (auto &t : d.h.tests)
        {
            CAPTURE(t.summary);
            // The bad rule has nothing else to pick, so after its tries it's skipped; the
            // landing named its byte, so the innocent rule's write goes ahead.
            CHECK(t.kind == AheadResult::Skipped);
            CHECK(t.skipped == std::vector<uint32_t>{ dr::kBranch });
            CHECK(t.runs == 3); // a landing is proof: no control runs
        }
        CHECK(d.rom(dr::kBranch) == 0x00);
        CHECK(d.rom(dr::kInnocent) == 0x15);
        CHECK(d.h.reverts.empty());  // the instant revert never had anything to catch
        CHECK(d.h.outcomes.empty()); // nor the guard
        CHECK(uint8_t(d.h.wram(testrom::kFrameCounterAddr) - frames) == 130); // no frame repeated or lost
        CHECK(d.h.access.sample().reboots == reboots);
        CHECK(IPPU.RenderThisFrame);
        CHECK(alive(d.h));
    }

    TEST_CASE("spread over frames: a live change that would branch onto the STP never reaches the game")
    {
        Derailing d(testrom::build_derail(), true, live_branch_and_innocent());
        SpreadTester ahead;
        ahead.set_config({ .frames = 60, .tries = 3 });
        d.h.ahead = &ahead;
        d.h.map = &d.map;
        uint32_t reboots = d.h.access.sample().reboots;
        uint8_t frames = d.h.wram(testrom::kFrameCounterAddr);
        d.h.run(130); // two firings (frames 60 and 120) after the warm-up's 30
        REQUIRE(!d.h.tests.empty());
        for (auto &t : d.h.tests)
        {
            CAPTURE(t.summary);
            CHECK(t.kind == AheadResult::Skipped);
            CHECK(t.skipped == std::vector<uint32_t>{ dr::kBranch });
            CHECK(t.runs == 3);
        }
        CHECK(d.rom(dr::kBranch) == 0x00);
        CHECK(d.rom(dr::kInnocent) == 0x15);
        CHECK(d.h.reverts.empty());
        CHECK(d.h.outcomes.empty());
        CHECK(uint8_t(d.h.wram(testrom::kFrameCounterAddr) - frames) == 130); // no frame repeated or lost
        CHECK(d.h.access.sample().reboots == reboots);
        CHECK(IPPU.RenderThisFrame);
        CHECK(alive(d.h));
    }

    TEST_CASE("spread over frames: the game's picture, memory and sound are what they are without a test")
    {
        struct Seen
        {
            std::vector<uint64_t> memory, picture;
            std::vector<int16_t> sound;
            size_t testing = 0;
        };
        auto play = [](bool test) {
            Recipe r;
            r.name = "one change";
            r.seed = 3;
            Rule fine;
            fine.name = "innocent";
            fine.range = { Target::ROM, dr::kInnocent, dr::kInnocent };
            fine.op = { .type = OpType::Random, .min = 0x15, .max = 0x15 };
            fine.when = { .type = TriggerType::OnceAtFrame, .frame = 40 };
            if (test)
                r.rules.push_back(fine);
            Derailing d(testrom::build_derail(), true, r);
            // A voice of noise, so there's something to hear.
            auto dsp = [](uint8_t reg, uint8_t v) { SNES::dsp.spc_dsp.write(reg, v); };
            dsp(0x6C, 0x3F); // FLG: noise as fast as it goes, not muted
            dsp(0x0C, 0x7F); // main volume
            dsp(0x1C, 0x7F);
            dsp(0x3D, 0x01); // voice 0 is noise
            dsp(0x00, 0x7F); // its volume
            dsp(0x01, 0x7F);
            dsp(0x05, 0x00); // no envelope but the gain
            dsp(0x07, 0x7F);
            dsp(0x4C, 0x01); // key on
            Settings.Mute = FALSE;
            static std::vector<int16_t> heard;
            heard.clear();
            S9xClearSamples();
            S9xSetSamplesAvailableCallback(
                [](void *) {
                    std::vector<int16_t> some(size_t(S9xGetSampleCount()) & ~size_t(1));
                    S9xMixSamples(reinterpret_cast<uint8_t *>(some.data()), int(some.size()));
                    heard.insert(heard.end(), some.begin(), some.end());
                },
                nullptr);
            SpreadTester ahead;
            ahead.set_config({ .frames = 150, .settle_frames = 150 });
            d.h.ahead = &ahead;
            d.h.map = &d.map;
            Seen s;
            for (int i = 0; i < 55; i++) // held from frame 40 (10 on) until past the end
            {
                d.h.run(1);
                s.memory.push_back(headless::state_hash(d.h.memory));
                s.picture.push_back(d.h.access.sample().picture_hash);
                s.testing += ahead.testing();
            }
            S9xSetSamplesAvailableCallback(nullptr, nullptr);
            S9xClearSamples();
            Settings.Mute = TRUE;
            s.sound = heard;
            return s;
        };
        auto with = play(true), without = play(false);
        CHECK(with.testing > 40);
        CHECK(without.testing == 0);
        CHECK(with.memory == without.memory);
        CHECK(with.picture == without.picture);
        CHECK(std::count_if(without.sound.begin(), without.sound.end(), [](int16_t v) { return v != 0; }) > 10000);
        CHECK(with.sound == without.sound);
    }

    // The fuse ROM with a light (20 frames) and an innocent change made by hand, and a rule
    // that sends the game somewhere new (the rare routine) at `frame`.
    Recipe somewhere_new_at(uint64_t frame)
    {
        Recipe r = trigger_at(frame);
        r.name = "somewhere new";
        return r;
    }

    TEST_CASE("a lit fuse stops the game and the guard rolls back")
    {
        namespace fz = testrom::fuse;
        Derailing d(testrom::build_fuse(), true, somewhere_new_at(60));
        d.h.rom.write(Target::ROM, fz::kLight, 20);
        d.h.run(80);
        REQUIRE(d.h.outcomes.size() == 1);
        CHECK(d.h.outcomes[0].verdict.signal == CrashSignal::CpuStopped);
        CHECK(d.h.reverts.empty()); // no landing: nothing for the instant revert
        CHECK(d.rom(fz::kLight) == 0x00);
    }

    constexpr uint32_t kNmiCounterInc = 0x0030; // INC $11 in the NMI handler (the frame counter)

    // A fuse lit long before the crash (200 frames): the guard's usual window never sees it,
    // so guessing costs more than one rollback. A known limit: #56 tried replaying the crash
    // to find the fuse and was removed (it didn't pay off on real games; see the safety plan).
    // The instant revert is off: the STP comes right after the NMI handler runs the DEC, so
    // it would put that innocent byte back (blaming what ran last) before the guard sees it.
    struct LongFuse
    {
        Derailing d{ testrom::build_fuse(), false, somewhere_new_at(60) };
        LongFuse()
        {
            namespace fz = testrom::fuse;
            // Made as a run's start makes them (a rollback doesn't undo those).
            d.h.rom.write_at_start(Target::ROM, fz::kLight, 200);
            d.h.rom.write_at_start(Target::ROM, kNmiCounterInc, 0xC6); // INC -> DEC in the NMI handler: harmless, runs every frame
        }
    };

    TEST_CASE("a fuse lit long before the crash costs guessing more than one rollback")
    {
        LongFuse lf;
        auto &d = lf.d;
        d.h.run(900);
        CHECK(d.h.outcomes.size() >= 2); // it blames the DEC first: it's what ran near the crash
        CHECK(alive(d.h));
    }

    TEST_CASE("without testing first, the same recipe needs the instant revert")
    {
        Derailing d(testrom::build_derail(), true, live_branch_and_innocent());
        d.h.run(130);
        CHECK(!d.h.reverts.empty());
        CHECK(d.rom(dr::kInnocent) == 0x15);
    }
}


TEST_SUITE("call graph")
{
    namespace cl = testrom::calls;

    const Function *function_at(const std::vector<Function> &fs, uint32_t entry)
    {
        auto it = std::find_if(fs.begin(), fs.end(), [&](const Function &f) { return f.entry == entry; });
        return it == fs.end() ? nullptr : &*it;
    }

    TEST_CASE("the tracer notes every call, near, long and mixed, and in how many frames each ran")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_calls()));
        SnesCoreAccess::watch_resets();
        CodeMap map(Memory.CalculatedSize);
        CallKeeper calls;
        RomTracer tracer;
        REQUIRE(tracer.start(map, nullptr, &calls.mine()));
        for (int i = 0; i < 30; i++)
        {
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
        SnesCoreAccess::unwatch_resets();
        CHECK(!(CPU.Flags & HALTED_FLAG));
        CHECK(Memory.RAM[cl::kCounts + 3] != 0x55); // the inline one ran and came back past its data

        auto &all = calls.mine().all();
        REQUIRE(all.count({ cl::kNearSite, cl::kNear }));
        CHECK(all.at({ cl::kNearSite, cl::kNear }).opcode == callop::Jsr);
        CHECK(all.at({ cl::kLongSite, cl::kLong }).opcode == callop::Jsl);
        CHECK(all.at({ cl::kMixedNearSite, cl::kMixed }).opcode == callop::Jsr);
        CHECK(all.at({ cl::kMixedLongSite, cl::kMixed }).opcode == callop::Jsl);
        CHECK(all.at({ cl::kInlineSite, cl::kInline }).opcode == callop::Jsr);
        CHECK(calls.mine().size() == 5);

        auto fs = calls.functions();
        REQUIRE(fs.size() == 4);
        auto *near = function_at(fs, cl::kNear);
        REQUIRE(near);
        CHECK(near->type == CallType::Near);
        CHECK(near->callers == 1);
        CHECK(near->frames >= 28); // once a frame, every frame
        CHECK(near->now == near->frames);
        CHECK(near->calls == near->frames);
        CHECK(function_at(fs, cl::kLong)->type == CallType::Long);
        auto *mixed = function_at(fs, cl::kMixed);
        CHECK(mixed->type == CallType::Mixed);
        CHECK(mixed->callers == 2);
        CHECK(mixed->calls == 2 * mixed->frames);
        CHECK(function_at(fs, cl::kInline)->type == CallType::Near);
    }

    TEST_CASE("a JSR through a table is a near call; a JMP through RAM isn't a call")
    {
        namespace dp = testrom::dispatch;
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_dispatch()));
        SnesCoreAccess::watch_resets();
        CodeMap map(Memory.CalculatedSize);
        CallKeeper calls;
        RomTracer tracer;
        REQUIRE(tracer.start(map, nullptr, &calls.mine()));
        for (int i = 0; i < 20; i++)
        {
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
        SnesCoreAccess::unwatch_resets();
        auto fs = calls.functions();
        REQUIRE(fs.size() == size_t(dp::kEntries)); // the four routines behind JSR ($9100,X)
        for (int i = 0; i < dp::kEntries; i++)
        {
            auto *f = function_at(fs, dp::kRoutines + 0x10 * uint32_t(i));
            REQUIRE(f);
            CHECK(f->type == CallType::Near);
            CHECK(f->first_site == dp::kSite);
        }
    }

    TEST_CASE("frames that aren't real (a run ahead) teach it nothing")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_calls()));
        SnesCoreAccess::watch_resets();
        CodeMap map(Memory.CalculatedSize);
        CallKeeper calls;
        RomTracer tracer;
        REQUIRE(tracer.start(map, nullptr, &calls.mine()));
        tracer.note_jumps(false);
        headless::run_frames(10);
        CHECK(calls.mine().empty());
        tracer.note_jumps(true);
        headless::run_frames(1);
        tracer.stop();
        SnesCoreAccess::unwatch_resets();
        CHECK(calls.mine().size() == 5);
    }
}

TEST_SUITE("kill switches")
{
    namespace cl = testrom::calls;

    // The calls ROM, guarded like the app: the tracer, the derail watch, the blame and the
    // instant revert, after 30 clean frames.
    struct Switching
    {
        Harness h{ testrom::build_calls(), Recipe{}, PolicyKind::Skip };
        CodeMap map{ 0 };
        RomTracer tracer;
        DerailWatch watch;
        RomBlame blame{ h.rom };
        InstantRevert instant;

        Switching()
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map));
            tracer.watch_derails(&watch);
            blame.attach(map.data(), map.size());
            h.guard.set_byte_blame(&blame);
            h.blame = &blame;
            h.tracer = &tracer;
            h.instant = &instant;
            h.run(30);
        }
        uint8_t rom(uint32_t o) { return h.memory.read(Target::ROM, o); }
        uint8_t runs(int i) { return h.wram(cl::kCounts + uint32_t(i)); }
        void flip(uint32_t entry, uint8_t ret) { h.engine.flip_function(entry, ret, h.rom.clean()[entry]); }
    };

    TEST_CASE("a near function switched off stops running and the game goes on; switched on, it runs again")
    {
        Switching s;
        s.flip(cl::kNear, kRts);
        s.h.run(1);
        CHECK(s.rom(cl::kNear) == kRts);
        uint8_t near = s.runs(0), others = s.runs(1);
        s.h.run(20);
        CHECK(s.runs(0) == near);
        CHECK(s.runs(1) == uint8_t(others + 20));
        CHECK(alive(s.h));
        s.flip(cl::kNear, kRts);
        s.h.run(5);
        CHECK(s.rom(cl::kNear) == 0xE6);
        CHECK(s.runs(0) != near);
        CHECK(s.h.reverts.empty());
        CHECK(s.h.outcomes.empty());
        CHECK(s.h.engine.event_log().empty()); // not a rule's write
    }

    TEST_CASE("audition (#95): held off it stops, let go it runs again, one after the other")
    {
        Switching s;
        FunctionAudition audition;
        CHECK(audition.hold(s.h.engine, s.h.rom, cl::kNear, kRts).empty());
        s.h.run(1);
        uint8_t near = s.runs(0), others = s.runs(1);
        s.h.run(20);
        CHECK(s.runs(0) == near);
        CHECK(s.runs(1) == uint8_t(others + 20));
        CHECK(audition.hold(s.h.engine, s.h.rom, cl::kLong, kRtl).empty()); // the arrow down
        s.h.run(3);
        CHECK(s.rom(cl::kNear) == 0xE6);
        CHECK(s.rom(cl::kLong) == kRtl);
        CHECK(s.runs(0) != near);
        audition.end(s.h.engine, s.h.rom);
        s.h.run(3);
        CHECK(s.rom(cl::kLong) == 0xE6);
        CHECK(s.h.rom.changed() == 0);
        CHECK(alive(s.h));
        CHECK(s.h.outcomes.empty());
    }

    TEST_CASE("a long function switched off with RTL, from a recipe switch on its hotkey")
    {
        Switching s;
        Switch sw;
        sw.entry = cl::kLong;
        sw.ret = kRtl;
        sw.was = 0xE6;
        sw.hotkey = 2;
        s.h.engine.add_switch(sw);
        s.h.engine.press_hotkey(2);
        s.h.run(1);
        CHECK(s.rom(cl::kLong) == kRtl);
        uint8_t long_runs = s.runs(1), near = s.runs(0);
        s.h.run(20);
        CHECK(s.runs(1) == long_runs);
        CHECK(s.runs(0) == uint8_t(near + 20));
        CHECK(alive(s.h));
        s.h.engine.press_hotkey(2);
        s.h.run(2);
        CHECK(s.rom(cl::kLong) == 0xE6);
        CHECK(s.runs(1) != long_runs);
    }

    TEST_CASE("a switch on a timer (#61): off 3 frames of every 10, the counter misses exactly those")
    {
        Switching s;
        REQUIRE(s.h.engine.current_frame() == 30);
        Switch sw;
        sw.entry = cl::kNear;
        sw.ret = kRts;
        sw.was = 0xE6;
        sw.every = 10;
        sw.for_frames = 3;
        s.h.engine.add_switch(sw);
        uint8_t near = s.runs(0), others = s.runs(1);
        s.h.run(30); // frames 31-60: off in 31-33, 41-43 and 51-53
        CHECK(s.runs(0) == uint8_t(near + 21));
        CHECK(s.runs(1) == uint8_t(others + 30));
        CHECK(s.rom(cl::kNear) == 0xE6);
        CHECK(alive(s.h));
    }

    TEST_CASE("a rollback to before the flip turns it back on")
    {
        Switching s;
        uint64_t before = s.h.engine.current_frame();
        s.flip(cl::kNear, kRts);
        s.h.run(10);
        CHECK(s.rom(cl::kNear) == kRts);
        s.h.rom.revert_after(before);
        CHECK(s.rom(cl::kNear) == 0xE6);
    }

    TEST_CASE("a function that reads data after its call runs into it when switched off: the instant revert turns it back on")
    {
        Switching s;
        uint8_t inline_runs = s.runs(3);
        s.flip(cl::kInline, kRts);
        s.h.run(3);
        REQUIRE(s.h.reverts.size() == 1);
        CHECK(s.h.reverts[0].kind == Landing::Brk);
        CHECK(s.h.reverts[0].offsets == std::vector<uint32_t>{ cl::kInline });
        CHECK(s.rom(cl::kInline) == 0xC2);
        CHECK(s.runs(3) != inline_runs); // the frame played again with it back on
        CHECK(alive(s.h));
    }
}

TEST_SUITE("function bodies and guards")
{
    namespace bd = testrom::bodies;

    // The bodies ROM after 30 frames of learning, with every function's body found.
    struct Learned
    {
        Harness h{ testrom::build_bodies(), Recipe{}, PolicyKind::Skip };
        CodeMap map{ 0 };
        CallKeeper calls;
        RomTracer tracer;
        FunctionBodies bodies;

        Learned()
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map, nullptr, &calls.mine()));
            for (int i = 0; i < 30; i++)
            {
                h.run(1);
                calls.end_frame();
            }
            bodies = function_bodies(h.rom.clean(), map.flags(), calls.functions(), SnesCoreAccess::rom_addresses());
        }
        uint8_t rom(uint32_t o) { return h.memory.read(Target::ROM, o); }
    };

    TEST_CASE("the map gives a function's body exactly: both sides of its branch, past its call, not its helper")
    {
        Learned l;
        REQUIRE(l.bodies.count(bd::kStep));
        auto &b = l.bodies.at(bd::kStep);
        std::vector<uint32_t> starts;
        for (auto &i : b.code)
            starts.push_back(i.at);
        CHECK(starts == std::vector<uint32_t>{ 0x60, 0x62, 0x63, 0x65, 0x67, 0x69, 0x6B, 0x6D, 0x70 });
        CHECK(b.bytes == bd::kStepBytes);
        CHECK_FALSE(b.contains(bd::kHelper));
        CHECK_FALSE(b.open_ended);
        CHECK(l.bodies.at(bd::kHelper).bytes == 3);
        CHECK(l.bodies.at(bd::kOther).bytes == 3);
    }

    TEST_CASE("guarded with what it calls, a rule over all its code leaves it alone and it keeps counting")
    {
        Learned l;
        auto calls = l.calls.combined();
        HotMask guard = guard_mask({ { bd::kStep, true } }, l.bodies, &calls);
        CHECK(guard.count(Target::ROM) == bd::kStepBytes + 3);
        l.h.engine.set_guarded(guard);
        Rule r;
        r.range = { Target::ROM, bd::kStep, 0xBF }; // the step, the padding after it and the helper
        r.op.type = OpType::Random;
        r.op.min = 0;
        r.op.max = 255;
        r.when.type = TriggerType::EveryFrames;
        r.when.every = 1;
        r.count = 32;
        l.h.engine.add_rule(r);
        uint8_t counter = l.h.wram(bd::kCounter), helper = l.h.wram(bd::kHelperRuns);
        l.h.run(30);
        size_t changed = 0;
        for (uint32_t o = bd::kStep; o <= 0xBF; o++)
        {
            bool guarded = guard.is_hot(Target::ROM, o);
            if (guarded)
                CHECK(l.rom(o) == l.h.rom.clean()[o]);
            else
                changed += l.rom(o) != l.h.rom.clean()[o];
        }
        CHECK(changed > 20);
        for (auto &e : l.h.engine.event_log())
            CHECK_FALSE(guard.is_hot(Target::ROM, e.write.offset));
        CHECK(l.h.wram(bd::kCounter) == uint8_t(counter + 30));
        CHECK(l.h.wram(bd::kHelperRuns) == uint8_t(helper + 30));
        CHECK(alive(l.h));
    }
}

TEST_SUITE("function changes")
{
    namespace bd = testrom::bodies;

    // The bodies ROM learned for 30 frames, and its step function's change options.
    struct Changing
    {
        Harness h{ testrom::build_bodies(), Recipe{}, PolicyKind::Skip };
        CodeMap map{ 0 };
        CallKeeper calls;
        RomTracer tracer;
        RomAddresses where;
        std::vector<ChangeOption> options;

        Changing()
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map, nullptr, &calls.mine()));
            for (int i = 0; i < 30; i++)
            {
                h.run(1);
                calls.end_frame();
            }
            where = SnesCoreAccess::rom_addresses();
            auto body = function_body(h.rom.clean(), map.flags(), bd::kStep, where);
            options = change_options(body, h.rom.clean(), map.flags(), where);
        }
        const ChangeOption &at(uint32_t offset)
        {
            for (auto &o : options)
                if (o.at == offset)
                    return o;
            FAIL("no option at " << offset);
            return options.front();
        }
        void apply(const ChangeOption &o, ChangeKind kind, std::vector<uint8_t> value)
        {
            auto c = make_change(bd::kStep, o, kind, std::move(value), h.rom.clean());
            h.engine.flip_bytes({ c.at, c.value, c.was, Engine::Flip::How::On });
            h.run(1); // the flip lands at the start of this frame
        }
        uint8_t ram(uint32_t a) { return h.wram(a); }
    };

    TEST_CASE("the step function's options: two numbers, CLC and INC to swap, its write, its branch and its call")
    {
        Changing c;
        REQUIRE(c.options.size() == 7);
        CHECK(c.at(0x62).kind == ChangeKind::Math); // CLC -> SEC
        CHECK(c.at(0x67).kind == ChangeKind::Number); // AND #$01
        CHECK(c.at(0x6B).kind == ChangeKind::Math); // INC $22 -> DEC
        CHECK(c.at(bd::kAdc).kind == ChangeKind::Number);
        CHECK(c.at(bd::kAdc).value == 1);
        CHECK(c.at(bd::kAdc).other == 0xE9);
        CHECK(c.at(bd::kBeq).kind == ChangeKind::Branch);
        CHECK(c.at(bd::kCall).kind == ChangeKind::Skip);
        CHECK(c.at(bd::kCall).target == bd::kHelper);
    }

    TEST_CASE("its write left out, the counter stands still; put back, it counts on from there (#111)")
    {
        Changing c;
        auto store = std::find_if(c.options.begin(), c.options.end(), [](auto &o) { return o.kind == ChangeKind::Store; });
        REQUIRE(store != c.options.end());
        CHECK(store->operand[0] == uint8_t(bd::kCounter));
        c.h.run(5);
        c.apply(*store, ChangeKind::Store, no_write_bytes(*store));
        uint8_t before = c.ram(bd::kCounter);
        c.h.run(10);
        CHECK(c.ram(bd::kCounter) == before);
        auto back = make_change(bd::kStep, *store, ChangeKind::Store, no_write_bytes(*store), c.h.rom.clean());
        c.h.engine.flip_bytes({ back.at, back.value, back.was, Engine::Flip::How::Off });
        c.h.run(5);
        CHECK(c.ram(bd::kCounter) != before);
        c.apply(*store, ChangeKind::Store, store_bytes(*store, store_partners(store->opcode).front())); // a zero
        c.h.run(2);
        CHECK(c.ram(bd::kCounter) == 0);
    }

    TEST_CASE("who sets the counter: its store, with the ADC just before it; frames nobody sees aren't noted (#112)")
    {
        Changing c;
        auto store = std::find_if(c.options.begin(), c.options.end(), [](auto &o) { return o.kind == ChangeKind::Store; });
        REQUIRE(store != c.options.end());
        WriteWatch watch(bd::kCounter, bd::kCounter);
        c.tracer.watch_writes(&watch);
        auto before = c.ram(bd::kCounter);
        c.h.run(10);
        CHECK(c.ram(bd::kCounter) == uint8_t(before + 10)); // watching changes nothing
        auto all = watch.writers();
        REQUIRE(all.size() == 1);
        CHECK(all[0].at == store->at);
        CHECK(all[0].in_rom);
        CHECK(all[0].times == 10);
        CHECK(all[0].changes == 10);
        CHECK(uint8_t(all[0].was + 1) == all[0].now);
        REQUIRE_FALSE(all[0].before.empty());
        CHECK(all[0].before[0] == bd::kAdc);
        // A test ahead plays frames nobody sees.
        auto state = headless::save_state();
        c.h.access.begin_unseen();
        for (int i = 0; i < 5; i++)
            c.h.access.run_unseen_frame();
        headless::load_state(state);
        c.h.access.end_unseen();
        CHECK(watch.writers()[0].times == 10);
        c.tracer.watch_writes(nullptr);
        c.h.run(3);
        CHECK(watch.writers()[0].times == 10);
        // An instruction that isn't the first of the function's still finds where its run begins.
        CHECK(run_start(c.h.rom.clean(), c.map.flags(), store->at, c.where) <= bd::kAdc);
        c.tracer.stop();
        CHECK(S9xWramWritten == nullptr);
    }

    TEST_CASE("its number changed, the counter goes up by 3 a frame; as SBC it goes down")
    {
        Changing c;
        auto &adc = c.at(bd::kAdc);
        c.apply(adc, ChangeKind::Number, number_bytes(adc, 3));
        uint8_t before = c.ram(bd::kCounter);
        c.h.run(10);
        CHECK(c.ram(bd::kCounter) == uint8_t(before + 30));
        auto sbc = number_bytes(adc, 1);
        sbc[0] = adc.other;
        c.h.engine.flip_bytes({ adc.at, sbc, { 0x69, 0x01 }, Engine::Flip::How::On });
        c.h.run(1);
        before = c.ram(bd::kCounter);
        c.h.run(10);
        // SBC with the carry clear takes one more: 2 a frame.
        CHECK(c.ram(bd::kCounter) == uint8_t(before - 20));
        CHECK(alive(c.h));
        CHECK(c.h.engine.event_log().empty()); // not a rule's write
    }

    TEST_CASE("its call skipped, the helper stops; sent to the other function, that one runs twice a frame")
    {
        Changing c;
        auto &call = c.at(bd::kCall);
        c.apply(call, ChangeKind::Skip, skip_bytes(call));
        uint8_t helper = c.ram(bd::kHelperRuns), counter = c.ram(bd::kCounter);
        c.h.run(10);
        CHECK(c.ram(bd::kHelperRuns) == helper);
        CHECK(c.ram(bd::kCounter) == uint8_t(counter + 10));

        auto to = redirect_bytes(call, bd::kOther, c.where);
        REQUIRE(to);
        c.h.engine.flip_bytes({ call.at, *to, { 0x20, 0xA0, 0x80 }, Engine::Flip::How::On });
        c.h.run(1);
        uint8_t other = c.ram(bd::kOtherRuns);
        helper = c.ram(bd::kHelperRuns);
        c.h.run(10);
        CHECK(c.ram(bd::kOtherRuns) == uint8_t(other + 20)); // from main and from step
        CHECK(c.ram(bd::kHelperRuns) == helper);
        CHECK(alive(c.h));
    }

    TEST_CASE("its branch made always, the every-other-frame count stops; never, it counts every frame")
    {
        Changing c;
        auto &beq = c.at(bd::kBeq);
        c.apply(beq, ChangeKind::Branch, branch_bytes(beq, BranchTo::Always));
        uint8_t n = c.ram(bd::kBranchRuns);
        c.h.run(10);
        CHECK(c.ram(bd::kBranchRuns) == n);
        c.h.engine.flip_bytes({ beq.at, branch_bytes(beq, BranchTo::Never), { 0xF0, 0x02 }, Engine::Flip::How::On });
        c.h.run(1);
        n = c.ram(bd::kBranchRuns);
        c.h.run(10);
        CHECK(c.ram(bd::kBranchRuns) == uint8_t(n + 10));
        CHECK(alive(c.h));
    }

    TEST_CASE("a kept change on a hotkey toggles; a rollback to before it puts the game's code back")
    {
        Changing c;
        auto &adc = c.at(bd::kAdc);
        auto change = make_change(bd::kStep, adc, ChangeKind::Number, number_bytes(adc, 5), c.h.rom.clean());
        change.hotkey = 6;
        c.h.engine.add_change(change);
        uint64_t before = c.h.engine.current_frame();
        c.h.engine.press_hotkey(6);
        c.h.run(2);
        CHECK(change_on(change, c.h.memory));
        c.h.rom.revert_after(before);
        CHECK_FALSE(change_on(change, c.h.memory));
        CHECK(c.h.memory.read(Target::ROM, adc.at + 1) == 0x01);
    }
}

TEST_SUITE("run a function twice (#97)")
{
    namespace rp = testrom::repeat;

    struct Repeating
    {
        Harness h{ testrom::build_repeat(), Recipe{}, PolicyKind::Skip };
        CodeMap map{ 0 };
        CallKeeper calls;
        RomTracer tracer;

        Repeating()
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map, nullptr, &calls.mine()));
            for (int i = 0; i < 30; i++)
            {
                h.run(1);
                calls.end_frame();
            }
        }
        RepeatPlan plan(uint32_t entry, int times)
        {
            auto where = SnesCoreAccess::rom_addresses();
            for (auto &f : calls.functions())
                if (f.entry == entry)
                    return plan_repeat(f, function_body(h.rom.clean(), map.flags(), entry, where), times, h.rom.clean(),
                                       map.flags(), where, h.rom.locked_mask());
            return {};
        }
        uint32_t word(uint32_t a) { return h.wram(a) | (h.wram(a + 1) << 8); }
    };

    TEST_CASE("near and far run as many times as asked, each run called exactly as the game called it")
    {
        for (int times = 2; times <= kMaxRepeats; times++)
        {
            CAPTURE(times);
            Repeating r;
            auto near = r.plan(rp::kNear, times), far = r.plan(rp::kFar, times);
            REQUIRE_MESSAGE(near.change, near.why);
            REQUIRE_MESSAGE(far.change, far.why);
            CHECK(repeat_times(*near.change) == times);
            CHECK(repeat_times(*far.change) == times);
            CHECK(near.change->stub_at >= rp::kRoom);
            CHECK(near.change->stub_at + near.change->stub.size() <= rp::kRoomEnd);
            r.h.engine.add_change(*near.change); // the next one keeps clear of it
            auto taken = stub_bytes(r.h.engine.recipe().changes);
            auto where = SnesCoreAccess::rom_addresses();
            for (auto &f : r.calls.functions())
                if (f.entry == rp::kFar)
                    far = plan_repeat(f, function_body(r.h.rom.clean(), r.map.flags(), rp::kFar, where), times,
                                      r.h.rom.clean(), r.map.flags(), where, r.h.rom.locked_mask(), taken);
            REQUIRE(far.change);
            CHECK_FALSE(changes_overlap(*near.change, *far.change));
            r.h.engine.flip_bytes(Engine::flip_of(*near.change, Engine::Flip::How::On));
            r.h.engine.flip_bytes(Engine::flip_of(*far.change, Engine::Flip::How::On));
            r.h.run(1);
            uint8_t sum = r.h.wram(rp::kNearSum), runs = r.h.wram(rp::kNearRuns);
            uint8_t far_sum = r.h.wram(rp::kFarSum), far_runs = r.h.wram(rp::kFarRuns);
            uint32_t x = r.word(rp::kNearX), far_x = r.word(rp::kFarX);
            r.h.run(10);
            CHECK(r.h.wram(rp::kNearRuns) == uint8_t(runs + 10 * times));
            CHECK(r.h.wram(rp::kFarRuns) == uint8_t(far_runs + 10 * times));
            CHECK(r.h.wram(rp::kNearSum) == uint8_t(sum + 10 * times * 8)); // A = 7 and the carry, every run
            CHECK(r.h.wram(rp::kFarSum) == uint8_t(far_sum + 10 * times * 8));
            CHECK(r.word(rp::kNearX) == ((x + 10 * times * 0x102) & 0xFFFF)); // all 16 bits of X
            CHECK(r.word(rp::kFarX) == ((far_x + 10 * times * 0x102) & 0xFFFF));
            CHECK(r.h.wram(rp::kNearA) == 0x55); // the last run's answer
            CHECK(r.h.wram(rp::kFarA) == 0x55);
            CHECK(alive(r.h));
        }
    }

    TEST_CASE("put back, it runs once again; on its hotkey it toggles; a rollback takes the stub out too")
    {
        Repeating r;
        auto plan = r.plan(rp::kNear, 2);
        REQUIRE(plan.change);
        auto change = *plan.change;
        change.hotkey = 5;
        r.h.engine.add_change(change);
        uint64_t before = r.h.engine.current_frame();
        auto runs_in_ten = [&] {
            uint8_t n = r.h.wram(rp::kNearRuns);
            r.h.run(10);
            return uint8_t(r.h.wram(rp::kNearRuns) - n);
        };
        CHECK(runs_in_ten() == 10);
        r.h.engine.press_hotkey(5);
        r.h.run(1);
        CHECK(change_on(change, r.h.memory));
        CHECK(runs_in_ten() == 20);
        r.h.engine.press_hotkey(5);
        r.h.run(1);
        CHECK_FALSE(change_on(change, r.h.memory));
        CHECK(runs_in_ten() == 10);
        CHECK(r.h.memory.read(Target::ROM, change.stub_at) == change.stub[0]); // it stays: the CPU may be in it
        r.h.engine.press_hotkey(5); // over its own stub
        r.h.run(1);
        CHECK(runs_in_ten() == 20);
        r.h.rom.revert_after(before);
        CHECK(r.h.memory.read(Target::ROM, change.stub_at) == 0xFF);
        CHECK(r.h.memory.read(Target::ROM, change.at) == change.was[0]);
    }

    TEST_CASE("the landing watch sees nothing wrong with a stub")
    {
        Repeating r;
        DerailWatch watch;
        r.tracer.watch_derails(&watch);
        RomBlame blame(r.h.rom); // marks what changed, which opens the watch's window
        blame.attach(r.map.data(), r.map.size());
        auto plan = r.plan(rp::kFar, 3);
        REQUIRE(plan.change);
        r.h.engine.flip_bytes(Engine::flip_of(*plan.change, Engine::Flip::How::On));
        for (int i = 0; i < 20; i++)
        {
            r.h.run(1);
            CHECK_FALSE(r.tracer.take_derail());
        }
        r.tracer.watch_derails(nullptr);
    }
}

TEST_SUITE("try a change before it lands (#78)")
{
    namespace fz = testrom::freeze;

    struct Trying
    {
        Harness h{ testrom::build_freeze(), Recipe{}, PolicyKind::Skip };
        CodeMap map{ 0 };
        RomTracer tracer;
        RunAhead runner;

        Trying()
        {
            map = CodeMap(Memory.CalculatedSize);
            REQUIRE(tracer.start(map));
            h.run(30);
        }
        Change change(uint32_t at, uint8_t value)
        {
            Change c;
            c.at = at;
            c.value = { value };
            c.was = { h.rom.clean()[at] };
            return c;
        }
        TryResult go(const Change &c)
        {
            return try_change(runner, h.engine, h.rom, h.access, { map.data(), map.size() }, {}, c, 300, true);
        }
    };

    TEST_CASE("the freeze ROM's picture moves, unseen frames drawn for a try included")
    {
        Trying t;
        uint64_t a = t.h.access.sample().picture_hash;
        t.h.run(1);
        CHECK(t.h.access.sample().picture_valid);
        CHECK(t.h.access.sample().picture_hash != a);
    }

    TEST_CASE("a value that stops the picture is a freeze; one nothing reads keeps running; the game is as it was")
    {
        Trying t;
        uint8_t frames = t.h.wram(testrom::kFrameCounterAddr);
        uint64_t frame = t.h.engine.current_frame();
        auto map_before = std::vector<uint8_t>(t.map.data(), t.map.data() + t.map.size());

        auto froze = t.go(t.change(fz::kStill, 0x01));
        CAPTURE(froze.text);
        CHECK(froze.kind == TryResult::Froze);
        CHECK(froze.at <= 2); // at once: the routine runs every frame
        CHECK(froze.text.find("froze after") != std::string::npos);

        auto fine = t.go(t.change(fz::kInnocent, 0x07));
        CAPTURE(fine.text);
        CHECK(fine.kind == TryResult::Running);
        CHECK(!fine.differs); // nothing reads it: the same picture
        CHECK(!fine.still_anyway);

        // Nothing of either try is left: the ROM, the frame, the map, the counter.
        CHECK(t.h.memory.read(Target::ROM, fz::kStill) == 0x00);
        CHECK(t.h.memory.read(Target::ROM, fz::kInnocent) == 0x00);
        CHECK(t.h.rom.changed() == 0);
        CHECK(t.h.engine.current_frame() == frame);
        CHECK(t.h.wram(testrom::kFrameCounterAddr) == frames);
        CHECK(std::equal(map_before.begin(), map_before.end(), t.map.data()));
        CHECK(t.h.engine.pending_flips().empty());
        CHECK(!SnesCoreAccess::unseen());
        CHECK(alive(t.h));
        // And the game plays on with its picture moving.
        uint64_t a = t.h.access.sample().picture_hash;
        t.h.run(1);
        CHECK(t.h.access.sample().picture_hash != a);
    }
}

TEST_SUITE("keep a golden moment (#47)")
{
    namespace pd = testrom::pads;

    // Wired like the app: corruption writes reach the recorder, before_frame() right before
    // each frame, the frame hook plays a moment back when one is playing.
    struct Keeping
    {
        static inline Keeping *current = nullptr;
        Engine engine;
        CoreMemory memory;
        MomentRecorder rec;
        RecordedMemory recorded{ memory, rec };
        RomKeeper rom{ recorded };
        SnesCoreAccess access;
        MomentPlayer player;
        Pads pads{};
        int frame = 0;

        explicit Keeping(const std::vector<uint8_t> &image = testrom::build_pads())
        {
            REQUIRE(headless::init());
            REQUIRE(headless::load_rom_memory(image));
            rom.game_loaded(SnesCoreAccess::locked_rom());
            Rule noise;
            noise.name = "noise";
            noise.range = { Target::WRAM, pd::kNoise, pd::kNoise };
            noise.op = { .type = OpType::Random, .min = 0, .max = 255 };
            noise.when = { .type = TriggerType::EveryFrames, .every = 1 };
            Recipe r;
            r.name = "noise";
            r.seed = 5;
            r.rules.push_back(noise);
            engine.set_recipe(r);
            engine.set_active(true);
            rec.set_config({ .keyframe_every = 120, .keyframes = 3, .lead = 120 });
            current = this;
            S9xCorruptFrameHook = [] {
                auto &k = *current;
                if (k.player.playing())
                    k.player.in_hook(k.memory);
                else
                {
                    k.rec.hook_begin();
                    k.engine.on_frame(k.rom);
                    k.rec.hook_end();
                }
                k.access.note_frame_start();
            };
            headless::run_frames(10); // past the boot
        }
        ~Keeping()
        {
            S9xCorruptFrameHook = nullptr;
            current = nullptr;
        }
        std::span<const uint8_t> clean() { return { rom.clean().data(), rom.clean().size() }; }
        void run(int n)
        {
            for (int i = 0; i < n; i++, frame++)
            {
                if (frame % 17 == 0)
                    pads[0] = uint16_t(0x0101u * (1 + frame % 7)) << (frame % 3);
                access.set_pads(pads);
                rec.before_frame(access, memory, clean(), access.timeline());
                headless::run_frames(1);
            }
        }
        std::vector<uint8_t> wram() { return std::vector<uint8_t>(memory.data(Target::WRAM), memory.data(Target::WRAM) + memory.size(Target::WRAM)); }
        MomentCheck check(const Moment &m, bool draw = true)
        {
            CheckHooks hooks;
            hooks.draw = draw;
            rec.hold(true);
            auto c = check_moment(m, player, access, memory, clean(), hooks);
            rec.hold(false);
            rec.accept(access.timeline());
            return c;
        }
    };

    TEST_CASE("a change that was held back for its test plays back where it landed")
    {
        Keeping k;
        Rule live;
        live.name = "live";
        live.range = { Target::ROM, pd::kRomByte, pd::kRomByte };
        live.op = { .type = OpType::Add, .min = 1, .max = 1 };
        live.when = { .type = TriggerType::EveryFrames, .every = 25 };
        k.engine.add_rule(live);
        SpreadTester tester;
        tester.set_config({ .frames = 90, .settle_frames = 30 });
        std::vector<uint8_t> flags(Memory.CalculatedSize);
        static bool ahead;
        ahead = false;
        S9xCorruptFrameHook = [] {
            auto &c = *Keeping::current;
            if (c.player.playing())
                c.player.in_hook(c.memory);
            else if (ahead)
                c.engine.on_frame(c.rom);
            else
            {
                c.rec.hook_begin();
                c.engine.on_frame(c.rom);
                c.rec.hook_end();
            }
            c.access.note_frame_start();
        };
        int landed = 0;
        for (int i = 0; i < 300; i++)
        {
            k.run(1);
            ahead = true;
            k.rec.hold(true);
            landed += tester.before_frame(k.engine, k.rom, k.access, flags).kind == AheadResult::Kept;
            ahead = false;
            k.rec.hold(false);
            k.rec.accept(k.access.timeline());
        }
        CHECK(landed >= 5);
        CHECK(k.rom.changed() == 1);
        auto m = k.rec.take();
        REQUIRE(m);
        auto c = k.check(*m);
        CAPTURE(c.text);
        CHECK(c.exact);
        // Checked in the middle of a test: it goes on as if nothing happened.
        REQUIRE(tester.testing());
        tester.accept(k.access.timeline());
        unsigned tested = tester.tested();
        tester.before_frame(k.engine, k.rom, k.access, flags);
        CHECK(tester.tested() == tested);
        CHECK(tester.testing());
    }

    TEST_CASE("a kept moment plays back exactly in the real core: the buttons, the writes and the ROM")
    {
        Keeping k;
        k.run(200);
        k.rom.write(Target::ROM, pd::kRomByte, 0x05); // between frames, like Paint
        k.run(200);
        CHECK(k.wram()[pd::kPadSum] != 0); // the pads reach the game
        auto m = k.rec.take();
        REQUIRE(m);
        CHECK(m->frames.size() == 160); // keyframes at 120, 240, 360: 240 is the newest 2 s back
        REQUIRE(m->rom.size() == 1);
        CHECK(m->rom[0] == std::pair<uint32_t, uint8_t>{ pd::kRomByte, 0x05 });
        auto before = k.wram();
        auto drawn = k.check(*m);
        CAPTURE(drawn.text);
        CHECK(drawn.exact);
        CHECK(drawn.frames == 160);
        CHECK(k.check(*m, false).exact);
        // Without its buttons, its writes or its ROM byte, it ends somewhere else.
        Moment no_pads = *m, no_writes = *m, no_rom = *m;
        for (auto &f : no_pads.frames)
            f.pads = {};
        for (auto &f : no_writes.frames)
            f.during.clear();
        no_rom.rom.clear();
        CHECK(!k.check(no_pads).exact);
        CHECK(!k.check(no_writes).exact);
        CHECK(!k.check(no_rom).exact);
        // Nothing of the checks is left, and the game goes on.
        CHECK(k.wram() == before);
        CHECK(k.memory.read(Target::ROM, pd::kRomByte) == 0x05);
        CHECK(!SnesCoreAccess::unseen());
        k.run(10);
        CHECK(k.rec.take());
    }

    TEST_CASE("a game that reads the sprite overflow flags plays back exactly: the state's trailer keeps them (#86)")
    {
        // The flags ($213E) are set while a frame is drawn and read in VBlank; a save state
        // doesn't hold them. The explorer's corruptions made games read them.
        Keeping k(testrom::build_overflow());
        k.run(200);
        CHECK(k.wram()[testrom::overflow::kSum] != 0); // the flags reach the game
        auto m = k.rec.take();
        REQUIRE(m);
        auto drawn = k.check(*m, true);
        CAPTURE(drawn.text);
        CHECK(drawn.exact);
        CHECK(k.check(*m, false).exact);
        // Without the trailer (a moment kept before #86) the keyframe loads with the flags clear.
        Moment old = *m;
        old.state.resize(old.state.size() - (3 + kPictureBytes + 1 + 4)); // the trailer, lens and all (#88)
        auto without = k.check(old, true);
        CHECK(without.played); // it still loads
        CHECK(!without.exact);
    }

    TEST_CASE("sounds that play for others (#136): the chip gets the other, the game its own answer, and a kept moment has them")
    {
        Keeping k(testrom::build_orders());
        auto &orders = sound_orders();
        orders.forget();
        watch_sound_orders();
        for (int i = 0; i < 20; i++)
        {
            orders.begin_frame();
            k.run(1);
            orders.end_frame();
        }
        auto known = orders.orders();
        REQUIRE(known.size() == 2);
        CHECK(known[0].port == 3);
        CHECK(known[0].number == 5);
        CHECK(known[1].number == 6);
        auto said = [] { return int(S9xAPUReadPort(3)); }; // past the hook: what the chip really answers
        k.run(3);
        CHECK((said() == 5 || said() == 6));
        auto plain = k.access.save_state();

        orders.set_swaps({ { 3, 5, 9 }, { 3, 6, 10 } });
        k.rec.cut("swapped");
        k.run(200);
        CHECK((said() == 9 || said() == 10));
        CHECK((k.wram()[0x23] == 5 || k.wram()[0x23] == 6)); // the game can't tell
        auto m = k.rec.take();
        REQUIRE(m);
        auto drawn = k.check(*m);
        CAPTURE(drawn.text);
        CHECK(drawn.exact);

        // A state from before knows of no swaps; one from now brings them back.
        auto now = k.access.save_state();
        CHECK(now.size() > plain.size());
        REQUIRE(k.access.load_state(plain));
        CHECK(orders.swaps().empty());
        k.run(3);
        CHECK((said() == 5 || said() == 6));
        REQUIRE(k.access.load_state(now));
        CHECK(orders.swaps().size() == 2);
        k.run(3);
        CHECK((said() == 9 || said() == 10));
        CHECK((k.wram()[0x23] == 5 || k.wram()[0x23] == 6));
        orders.forget();
    }

    TEST_CASE("a state loaded from elsewhere starts the history again")
    {
        Keeping k;
        k.run(300);
        auto s = k.access.save_state();
        k.run(50);
        REQUIRE(k.access.load_state(s));
        k.run(100);
        auto m = k.rec.take();
        REQUIRE(m);
        CHECK(m->frames.size() == 100);
        CHECK(m->starts == "the game jumped to another moment");
        CHECK(k.check(*m).exact);
    }

    TEST_CASE("a rollback to a checkpoint keeps the history before it: the replay plays straight through what the game loaded (#79)")
    {
        Keeping k;
        k.run(200);
        k.rec.mark(1); // the guard's checkpoint of its frame 1
        auto cp = k.access.save_state();
        k.rom.write(Target::ROM, pd::kRomByte, 0x05); // after it, and it stands (save states don't hold the ROM)
        k.run(60); // a keyframe at 240 of the timeline that's left
        REQUIRE(k.access.load_state(cp));
        CHECK(k.rec.back_to(1, k.access.timeline(), "the crash guard rolled back"));
        k.run(100);
        auto m = k.rec.take();
        REQUIRE(m);
        CHECK(m->frames.size() == 180); // from the keyframe at 120, through the checkpoint at 200
        CHECK(m->starts.empty());
        auto drawn = k.check(*m);
        CAPTURE(drawn.text);
        CHECK(drawn.exact);
        CHECK(k.check(*m, false).exact);
    }

    TEST_CASE("playing a moment for real ends on the game as it was when it was kept")
    {
        Keeping k;
        k.run(400);
        auto kept = k.wram();
        auto m = k.rec.take();
        REQUIRE(m);
        k.run(150); // the game moves on
        CHECK(k.wram() != kept);
        REQUIRE(k.player.start(*m, k.access, k.rom, k.clean()));
        int played = 0;
        while (k.player.before_frame(k.access, k.memory))
        {
            headless::run_frames(1);
            played++;
        }
        CHECK(played == int(m->frames.size()));
        CHECK(k.wram() == kept);
    }
}

// The picture chip as a memory (#88): Target::PICTURE changes what is drawn and nothing else.
namespace
{
namespace pc = corrupt::picture;

// The picture test ROM with something on every layer: 16 tiles of noise per layer, maps
// that don't repeat, a few sprites spread out (the rest at 0,0, too many for a line, so the
// overflow flags are set).
struct Scene
{
    CoreMemory memory;
    std::vector<uint8_t> start;

    Scene()
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_picture()));
        clear_picture_lens();
        headless::run_frames(20);
        Rng rng(88);
        auto noise = [&](uint32_t at, uint32_t n) {
            for (uint32_t i = 0; i < n; i++)
                memory.write(Target::VRAM, at + i, uint8_t(rng.range(0, 255)));
        };
        noise(testrom::picture::kTiles1, 16 * 32);
        noise(testrom::picture::kTiles2, 16 * 32);
        noise(testrom::picture::kSpriteTiles, 16 * 32);
        for (uint32_t i = 0; i < 32 * 32; i++)
        {
            memory.write(Target::VRAM, testrom::picture::kMap1 + 2 * i, uint8_t((i * 7 + (i >> 5) * 5) % 15 + 1));
            memory.write(Target::VRAM, testrom::picture::kMap1 + 2 * i + 1, uint8_t(((i >> 3) & 7) << 2)); // palettes
            memory.write(Target::VRAM, testrom::picture::kMap2 + 2 * i, uint8_t((i * 11 + (i >> 5) * 3) % 16));
            memory.write(Target::VRAM, testrom::picture::kMap2 + 2 * i + 1, 0);
        }
        for (uint32_t i = 2; i < 512; i++) // every colour but the backdrop
            memory.write(Target::CGRAM, i, uint8_t(rng.range(0, i & 1 ? 0x7F : 0xFF)));
        for (uint32_t i = 0; i < 6; i++) // sprites 0-5, through the table's bytes
        {
            memory.write(Target::OAM, 4 * i, uint8_t(20 + 37 * i));
            memory.write(Target::OAM, 4 * i + 1, uint8_t(30 + 29 * i));
            memory.write(Target::OAM, 4 * i + 2, uint8_t(i));
            memory.write(Target::OAM, 4 * i + 3, uint8_t(0x30 | (i << 1))); // in front of the layers
        }
        headless::run_frames(3);
        start = headless::save_state();
    }
    ~Scene() { clear_picture_lens(); }

    struct After
    {
        uint64_t picture;
        std::vector<uint8_t> game; // the state, without the lens it carries
        bool operator==(const After &) const = default;
    };
    // The state with its lens bytes blanked: what the game is.
    static std::vector<uint8_t> game_of(std::vector<uint8_t> state)
    {
        std::fill(state.end() - std::ptrdiff_t(chips_in_state()), state.end(), uint8_t(0));
        return state;
    }
    // From the start, `frames` on with these settings.
    After after(const PictureBytes &lens, int frames = 3)
    {
        REQUIRE(headless::load_state(start));
        for (uint32_t i = 0; i < kPictureBytes; i++)
            memory.write(Target::PICTURE, i, lens[i]);
        headless::run_frames(frames);
        return { headless::frame_hash(), game_of(headless::save_state()) };
    }
    After after(std::initializer_list<std::pair<int, int>> set, int frames = 3)
    {
        PictureBytes lens{};
        for (auto [at, v] : set)
            lens[size_t(at)] = uint8_t(v);
        return after(lens, frames);
    }
};
} // namespace

TEST_SUITE("picture chip (#88)")
{
    TEST_CASE("a changed sprite table byte shows: the core's decoded sprites follow it")
    {
        Scene s;
        auto before = s.after({});
        REQUIRE(headless::load_state(s.start));
        s.memory.write(Target::OAM, 0, 200); // sprite 0's x
        CHECK(PPU.OBJ[0].HPos == 200);
        s.memory.write(Target::OAM, 1, 99);
        CHECK(PPU.OBJ[0].VPos == 99);
        s.memory.write(Target::OAM, 3, 0xF5);
        CHECK(PPU.OBJ[0].HFlip == 1);
        CHECK(PPU.OBJ[0].VFlip == 1);
        CHECK(PPU.OBJ[0].Priority == 3);
        CHECK(PPU.OBJ[0].Palette == 2);
        CHECK(PPU.OBJ[0].Name == 0x100);
        s.memory.write(Target::OAM, 2, 5);
        CHECK(PPU.OBJ[0].Name == 0x105);
        s.memory.write(Target::OAM, 512, 0x0B); // sprite 0: x's ninth bit and large; sprite 1: large
        CHECK(PPU.OBJ[0].HPos == 200 - 256);
        CHECK(PPU.OBJ[0].Size != 0);
        CHECK(PPU.OBJ[1].HPos == 20 + 37);
        CHECK(PPU.OBJ[1].Size != 0);
        CHECK(PPU.OBJ[2].Size == 0);
        headless::run_frames(3);
        CHECK(headless::frame_hash() != before.picture);
    }

    TEST_CASE("every kind of setting changes the picture, and the game is the same as without it")
    {
        Scene s;
        auto clean = s.after({});
        CHECK(s.memory.read(Target::WRAM, testrom::picture::kSum) != 0); // the flags do reach the game
        CHECK(s.after({}) == clean);                                    // and it replays

        struct Try
        {
            const char *what;
            std::initializer_list<std::pair<int, int>> set;
        };
        const Try tries[] = {
            { "whole picture sideways", { { pc::ShiftX, 40 } } },
            { "whole picture down", { { pc::ShiftY, 10 } } },
            { "layer 1 sideways", { { pc::Bg1X, 9 } } },
            { "layer 2 down", { { pc::Bg2Y, 9 } } },
            { "sprites sideways", { { pc::SpritesX, 30 } } },
            { "sprites down", { { pc::SpritesY, 30 } } },
            { "slabs", { { pc::SlabAmount, 20 } } },
            { "lean", { { pc::Lean, 16 } } },
            { "wave", { { pc::WaveAmount, 10 } } },
            { "wave up and down", { { pc::WaveTall, 5 } } },
            { "upside down", { { pc::UpsideDown, 1 } } },
            { "stretch", { { pc::Stretch, 32 } } },
            { "mode 0", { { pc::Mode, 1 } } },
            { "mode 3", { { pc::Mode, 4 } } },
            { "mode 5", { { pc::Mode, 6 } } },
            { "mode 7", { { pc::Mode, 8 } } },
            { "layer 1 hidden", { { pc::MainLayers, 1 } } },
            { "layer 3 shown", { { pc::MainLayers, 4 } } },
            { "mosaic", { { pc::Mosaic, 5 } } },
            { "layer 1 draws layer 2", { { pc::Bg1Source, 2 } } },
            { "layer 1's tiles from elsewhere", { { pc::Bg1Tiles, 1 } } },
            { "layer 2's map from elsewhere", { { pc::Bg2Map, 1 } } },
            { "16 pixel tiles", { { pc::TileSize, 1 } } },
            { "sprite sizes", { { pc::SpriteSize, 6 } } },
            { "sprite tiles from elsewhere", { { pc::SpriteTiles, 1 } } },
            { "mirror", { { pc::Mirror, 1 } } },
            { "everything at once", { { pc::ShiftX, 40 }, { pc::ShiftY, 100 }, { pc::Mirror, 1 }, { pc::Lean, 9 }, { pc::Mode, 6 } } },
        };
        for (auto &t : tries)
        {
            CAPTURE(t.what);
            auto with = s.after(t.set);
            CHECK(with.picture != clean.picture);
            CHECK(with.game == clean.game);
        }

        // Mode 7's own settings, against a mode 7 picture.
        auto seven = s.after({ { pc::Mode, 8 } });
        for (int setting : { pc::M7Zoom, pc::M7Turn, pc::M7Lean, pc::M7Mirror })
        {
            CAPTURE(setting);
            auto with = s.after({ { pc::Mode, 8 }, { setting, 33 } });
            CHECK(with.picture != seven.picture);
            CHECK(with.game == clean.game);
        }
        // Rolled a whole screen round, sideways or down, is where it started; so is mirrored twice
        // over... which one setting can't be, so: an even Mirror.
        CHECK(s.after({ { pc::ShiftY, 224 }, { pc::Mirror, 2 } }) == clean);
        // Rolling moves the picture and loses none of it: the same pixels, elsewhere.
        {
            auto pixels = [&](std::initializer_list<std::pair<int, int>> set) {
                s.after(set);
                Picture p;
                SnesCoreAccess().picture(p, false);
                std::vector<uint32_t> sorted;
                for (size_t i = 0; i + 2 < p.rgb.size(); i += 3)
                    sorted.push_back(uint32_t(p.rgb[i] << 16 | p.rgb[i + 1] << 8 | p.rgb[i + 2]));
                std::sort(sorted.begin(), sorted.end());
                return sorted;
            };
            auto own = pixels({});
            CHECK(pixels({ { pc::ShiftX, 77 }, { pc::ShiftY, 50 } }) == own);
            CHECK(pixels({ { pc::Mirror, 1 }, { pc::SlabAmount, 40 }, { pc::Lean, 20 }, { pc::WaveAmount, 9 } }) == own);
        }
        // An even "upside down" and a pattern with no slabs are nothing.
        CHECK(s.after({ { pc::UpsideDown, 2 }, { pc::SlabPattern, 9 }, { pc::WavePhase, 77 } }) == clean);
    }

    TEST_CASE("300 frames with every setting re-rolled each frame: the game never notices")
    {
        Scene s;
        REQUIRE(headless::load_state(s.start));
        std::vector<std::vector<uint8_t>> clean;
        std::vector<uint64_t> pictures;
        for (int f = 0; f < 300; f++)
        {
            headless::run_frames(1);
            clean.push_back(Scene::game_of(headless::save_state()));
            pictures.push_back(headless::frame_hash());
        }
        REQUIRE(headless::load_state(s.start));
        Rng rng(2026);
        int differ = 0, changed = 0;
        for (int f = 0; f < 300; f++)
        {
            for (uint32_t i = 0; i < kPictureBytes; i++) // sparse and dense frames alike
                s.memory.write(Target::PICTURE, i, rng.chance(f % 3 ? 0.3 : 1.0) ? uint8_t(rng.range(0, 255)) : 0);
            headless::run_frames(1);
            differ += Scene::game_of(headless::save_state()) != clean[size_t(f)];
            changed += headless::frame_hash() != pictures[size_t(f)];
        }
        CHECK(differ == 0);
        CHECK(changed > 280);
        CHECK(s.memory.read(Target::WRAM, testrom::picture::kSum) != 0);

        // Cleared, the picture is the game's own again.
        clear_chips(s.memory);
        headless::run_frames(1);
        auto after_clear = headless::frame_hash();
        REQUIRE(headless::load_state(s.start));
        headless::run_frames(301);
        CHECK(after_clear == headless::frame_hash());
    }

    TEST_CASE("a processor that gets things wrong (#138): another game from the same bytes, the same one each time, and none of it left after")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_repeat())); // it adds
        CoreMemory memory;
        clear_chips(memory);
        headless::run_frames(30);
        auto start = headless::save_state();
        std::vector<uint8_t> rom(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
        auto run = [&](std::vector<std::pair<uint32_t, uint8_t>> set) {
            REQUIRE(headless::load_state(start));
            CHECK(S9xSlipHook == nullptr);
            for (auto [at, v] : set)
                memory.write(Target::CPU, at, v);
            headless::run_frames(20);
            return std::vector<uint8_t>(Memory.RAM, Memory.RAM + 0x2000);
        };
        auto clean = run({});
        auto worn = run({ { cpu::SumsOff, 1 }, { cpu::SumsPlaces, 255 } });
        CHECK(worn != clean);
        namespace rp = testrom::repeat;
        CHECK(uint8_t(worn[rp::kNearSum] - clean[rp::kNearSum]) == 20); // one more with each run of it
        CHECK(run({ { cpu::SumsOff, 1 }, { cpu::SumsPlaces, 255 } }) == worn);
        CHECK(run({ { cpu::SumsPlaces, 255 }, { cpu::Arrangement, 3 } }) == clean);
        CHECK(std::equal(rom.begin(), rom.end(), Memory.ROM));

        // A state has it, and one from before brings it back to normal.
        memory.write(Target::CPU, cpu::CountsOff, 255);
        auto with = headless::save_state();
        clear_chips(memory);
        CHECK(S9xSlipHook == nullptr);
        REQUIRE(headless::load_state(with));
        CHECK(memory.read(Target::CPU, cpu::CountsOff) == 255);
        CHECK(S9xSlipHook != nullptr);
        // Where it did sums can be noted (#140), and one of those places alone be wrong.
        REQUIRE(headless::load_state(start));
        std::map<uint32_t, uint8_t> places;
        note_cpu_places(&places);
        headless::run_frames(20);
        note_cpu_places(nullptr);
        CHECK(S9xSlipHook == nullptr);
        CHECK(!places.empty());
        CHECK(std::vector<uint8_t>(Memory.RAM, Memory.RAM + 0x2000) == clean); // noting changes nothing
        size_t moved = 0;
        for (auto &[pc, kind] : places)
        {
            auto one = PlacePicker::settings({ pc, kind, 1 });
            auto ran = run(one.set);
            moved += ran != clean;
        }
        CHECK(moved > 0);
        CHECK(moved <= places.size());
        // A state from before there were single places (#138).
        clear_chips(memory);
        memory.write(Target::CPU, cpu::CountsOff, 255);
        auto older = headless::save_state();
        older.erase(older.end() - 4 - (cpu::Count - cpu::OnePlaces), older.end() - 4);
        older.back() = 'P';
        clear_chips(memory);
        REQUIRE(headless::load_state(older));
        CHECK(memory.read(Target::CPU, cpu::CountsOff) == 255);
        // Also while nothing is wrong: which places it would be are settings as well.
        clear_chips(memory);
        memory.write(Target::CPU, cpu::Arrangement, 42);
        auto unused = headless::save_state();
        clear_chips(memory);
        REQUIRE(headless::load_state(unused));
        CHECK(memory.read(Target::CPU, cpu::Arrangement) == 42);
        CHECK(S9xSlipHook == nullptr);
        memory.write(Target::CPU, cpu::CountsOff, 255);
        // Next to the swapped sounds, which have their own part.
        sound_orders().set_swaps({ { 0, 5, 9 } });
        auto both = headless::save_state();
        sound_orders().set_swaps({});
        clear_chips(memory);
        REQUIRE(headless::load_state(both));
        CHECK(memory.read(Target::CPU, cpu::CountsOff) == 255);
        CHECK(sound_orders().swaps().size() == 1);
        REQUIRE(headless::load_state(start));
        CHECK(sound_orders().swaps().empty());
        CHECK(S9xSlipHook == nullptr);
        clear_chips(memory);
    }

    TEST_CASE("sprites drawn from further on (#137): video memory gets other bytes, and the game can't tell")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build_traced()));
        CoreMemory memory;
        clear_chips(memory);
        auto start = headless::save_state();
        auto run = [&](std::vector<std::pair<uint32_t, uint8_t>> set) {
            REQUIRE(headless::load_state(start));
            for (auto [at, v] : set)
                memory.write(Target::PICTURE, at, v);
            headless::run_frames(20);
            // Where the last transfer went: the test game never says where, so they follow each other, and
            // the address steps after the low byte, so each high one is a word further.
            uint32_t first = PPU.VMA.Address - 16;
            std::vector<uint8_t> sent;
            for (uint32_t i = 0; i < 16; i++)
            {
                sent.push_back(memory.read(Target::VRAM, 2 * (first + i)));
                sent.push_back(memory.read(Target::VRAM, 2 * (first + i + 1) + 1));
            }
            return std::tuple(sent, std::vector<uint8_t>(Memory.RAM, Memory.RAM + 0x20000), DMA[0].AAddress, DMA[0].ABank);
        };
        auto source = [](uint32_t from) { return std::vector<uint8_t>(Memory.ROM + from, Memory.ROM + from + 32); };
        auto clean = run({});
        CHECK(std::get<0>(clean) == source(testrom::traced::kDmaSource));
        for (auto [near, far] : std::vector<std::pair<int, int>>{ { 1, 0 }, { 3, 0 }, { 0, 1 }, { 7, 2 }, { 255, 255 } })
        {
            CAPTURE(near);
            CAPTURE(far);
            auto other = run({ { picture::SpriteNear, uint8_t(near) }, { picture::SpriteFar, uint8_t(far) } });
            uint32_t from = uint32_t((testrom::traced::kDmaSource + near * 32 + far * 8192) % Memory.CalculatedSize);
            CHECK(std::get<0>(other) == source(from));
            CHECK(std::get<1>(other) == std::get<1>(clean)); // work RAM
            CHECK(std::get<2>(other) == std::get<2>(clean)); // and the channel, as if its own had gone
            CHECK(std::get<3>(other) == std::get<3>(clean));
        }
        // The layers' own pair doesn't touch the sprites' part, and never the map of which tile goes where.
        CHECK(std::get<0>(run({ { picture::LayerNear, 1 } })) == source(testrom::traced::kDmaSource));
        clear_chips(memory);
        CHECK(run({}) == clean);
        CHECK(S9xPictureHook == nullptr);

        // The map learns what the game copies, not what came instead.
        {
            memory.write(Target::PICTURE, picture::SpriteNear, 4);
            CodeMap seen(Memory.CalculatedSize);
            RomTracer tracer;
            REQUIRE(tracer.start(seen, nullptr, nullptr));
            headless::run_frames(3);
            tracer.stop();
            CHECK((seen.flags()[testrom::traced::kDmaSource] & codeflag::Dma) != 0);
            CHECK((seen.flags()[testrom::traced::kDmaSource + 4 * 32] & codeflag::Dma) == 0);
        }

        // Whose pictures lie where: both halves of the sprites' tiles, and the maps of the layers this mode has.
        auto before = PPU;
        uint32 rom = 0;
        for (uint32 a = 0x8000; a < 0x10000 && !rom; a += 0x100)
            if (S9xGetBasePointer(a) && S9xGetBasePointer(a) + a == Memory.ROM + (a - 0x8000))
                rom = a;
        REQUIRE(rom);
        auto changed = [&](uint32_t setting, uint32 to_byte, int count = 64) {
            clear_chips(memory);
            memory.write(Target::PICTURE, setting, 1);
            return S9xPictureHook(rom, count, to_byte / 2) != rom;
        };
        PPU.OBJNameBase = 0xC000;
        PPU.OBJNameSelect = 0;
        PPU.BGMode = 1;
        for (auto &bg : PPU.BG)
            bg.SCBase = 0, bg.SCSize = 0;
        for (int i = 0; i < 3; i++)
            PPU.BG[i].SCBase = uint16(0x3000 + i * 0x400); // words: bytes 0x6000 to 0x7800
        CHECK(changed(picture::SpriteNear, 0xC000));
        CHECK(changed(picture::SpriteNear, 0xE000)); // tiles 256 to 511
        CHECK_FALSE(changed(picture::LayerNear, 0xE000));
        PPU.OBJNameBase = 0x8000;
        PPU.OBJNameSelect = 0x2000;
        CHECK(changed(picture::SpriteNear, 0xC000));
        CHECK_FALSE(changed(picture::SpriteNear, 0xA000));
        CHECK(changed(picture::LayerNear, 0)); // the fourth layer's map, says its address, but mode 1 has three
        CHECK_FALSE(changed(picture::LayerNear, 0x6000));
        CHECK_FALSE(changed(picture::LayerNear, 0x5000, 0x1800)); // runs on into a map
        CHECK(changed(picture::LayerNear, 0x5000, 0x1000));
        PPU = before;
        clear_chips(memory);
    }

    TEST_CASE("a save state carries the lens; an older one has none; Snes9x's own leaves it be")
    {
        Scene s;
        s.memory.write(Target::PICTURE, pc::ShiftX, 40);
        s.memory.write(Target::PICTURE, pc::Mode, 3);
        auto with = headless::save_state();
        clear_chips(s.memory);
        CHECK(s.memory.read(Target::PICTURE, pc::ShiftX) == 0);
        REQUIRE(headless::load_state(with));
        CHECK(s.memory.read(Target::PICTURE, pc::ShiftX) == 40);
        CHECK(s.memory.read(Target::PICTURE, pc::Mode) == 3);
        CHECK(s.memory.size(Target::PICTURE) == kPictureBytes);
        REQUIRE(s.memory.data(Target::PICTURE));
        CHECK(s.memory.data(Target::PICTURE)[pc::ShiftX] == 40);

        // The first trailer (#86), from before there was a lens: RangeTimeOver, EndY, "SXT1".
        std::vector<uint8_t> older(with.begin(), with.end() - std::ptrdiff_t(chips_in_state()));
        for (char c : { 'S', 'X', 'T', '1' })
            older.push_back(uint8_t(c));
        REQUIRE(headless::load_state(older));
        CHECK(s.memory.read(Target::PICTURE, pc::ShiftX) == 0);

        // No trailer at all (a state Snes9x saved itself): the lens stays as it is.
        s.memory.write(Target::PICTURE, pc::Lean, 7);
        std::vector<uint8_t> bare(with.begin(), with.end() - std::ptrdiff_t(3 + chips_in_state()));
        REQUIRE(headless::load_state(bare));
        CHECK(s.memory.read(Target::PICTURE, pc::Lean) == 7);

        // A state from a build with fewer settings: those it has, the rest 0.
        std::vector<uint8_t> fewer(with.begin(), with.end() - std::ptrdiff_t(chips_in_state()));
        fewer.push_back(40); // one setting: sideways
        fewer.push_back(1);
        for (char c : { 'S', 'X', 'T', '2' })
            fewer.push_back(uint8_t(c));
        REQUIRE(headless::load_state(fewer));
        CHECK(s.memory.read(Target::PICTURE, pc::ShiftX) == 40);
        CHECK(s.memory.read(Target::PICTURE, pc::Mode) == 0);
        CHECK(s.memory.read(Target::PICTURE, pc::Lean) == 0);
    }

    TEST_CASE("a recipe on the lens, guarded: it rolls picture settings and the guard never fires")
    {
        auto parsed = parse_recipe(R"({"format":1,"name":"roll","seed":7,"rules":[
            {"name":"roll","range":"Whole picture: place","op":{"type":"random","min":1,"max":255},"when":{"every_frames":5},"count":2},
            {"name":"slabs","range":"Slabs","op":{"type":"random","min":4,"max":60},"when":{"every_frames":30},"count":3}]})",
                                   {});
        REQUIRE(parsed.recipe);
        Harness h(testrom::build_picture(), *parsed.recipe, PolicyKind::Reroll);
        h.run(240);
        CHECK(h.outcomes.empty());
        CHECK(h.memory.read(Target::PICTURE, pc::ShiftX) != 0);
        CHECK(h.memory.read(Target::PICTURE, pc::SlabAmount) != 0);
        // The next run starts without the lens of this one.
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        CHECK(h.control.between_frames(h.engine, h.access, &h.rom) == RunControl::Started::Fresh);
        CHECK(h.memory.read(Target::PICTURE, pc::ShiftX) == 0);
        clear_picture_lens();
    }
}

// The sound chip as a memory (#93): Target::SOUND changes what is heard and nothing else.
namespace
{
namespace sc = corrupt::sound;

struct Band
{
    CoreMemory memory;
    std::vector<uint8_t> start;

    explicit Band(const std::vector<uint8_t> &rom = testrom::build_sound())
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(rom));
        clear_sound_changes();
        headless::hear(true);
        headless::run_frames(60);
        start = headless::save_state();
    }
    ~Band()
    {
        clear_sound_changes();
        headless::run_frames(2);
        headless::hear(false);
    }
    static std::vector<uint8_t> game_of(std::vector<uint8_t> state)
    {
        std::fill(state.end() - std::ptrdiff_t(chips_in_state()), state.end(), uint8_t(0));
        return state;
    }
    struct After
    {
        std::vector<int16_t> heard;
        std::vector<uint8_t> game;
    };
    // The start, heard from the game's own chip: two frames without settings let the last run's
    // second chip fade out first.
    void rewind()
    {
        REQUIRE(headless::load_state(start));
        headless::run_frames(2);
        REQUIRE(headless::load_state(start));
        headless::take_sound();
    }
    After after(std::initializer_list<std::pair<int, int>> set, int frames = 40)
    {
        rewind();
        for (auto [at, v] : set)
            memory.write(Target::SOUND, uint32_t(at), uint8_t(v));
        headless::run_frames(frames);
        return { headless::take_sound(), game_of(headless::save_state()) };
    }
};

double loudness(const std::vector<int16_t> &s)
{
    double sum = 0;
    for (auto v : s)
        sum += double(v) * v;
    return s.empty() ? 0 : std::sqrt(sum / double(s.size()));
}
// How often the left side crosses zero: higher for higher notes.
int crossings(const std::vector<int16_t> &s)
{
    int n = 0;
    for (size_t i = 2; i < s.size(); i += 2)
        n += (s[i] < 0) != (s[i - 2] < 0);
    return n;
}
} // namespace

TEST_SUITE("sound chip (#93)")
{
    TEST_CASE("the test ROM plays, and reads the chip back")
    {
        Band b;
        auto clean = b.after({});
        CHECK(clean.heard.size() > 40000); // 40 frames of about 533 pairs
        CHECK(loudness(clean.heard) > 500);
        CHECK(b.memory.read(Target::WRAM, testrom::sound::kSum) != 0);
        CHECK(b.after({}).heard == clean.heard); // and it replays
        auto have = instruments(S9xAPUGetRAM(), uint8_t(testrom::sound::kDirectory >> 8));
        CHECK(have == std::vector<uint8_t>{ 0, 1, 3 });
        auto now = sound_now();
        int loudest = 0;
        for (int i = 0; i < 8; i++, headless::run_frames(1)) // a note that starts is silent for a moment
            loudest = std::max(loudest, sound_now().voices[0].level);
        CHECK(instruments_loaded() == 3);
        CHECK(now.echo);
        CHECK(loudest > 50);
        CHECK(now.voices[1].instrument == 1);
        CHECK(now.voices[5].level == 0);
        CHECK_FALSE(now.changed);
    }

    TEST_CASE("the second chip with settings that change nothing plays the very same samples")
    {
        Band b;
        auto clean = b.after({});
        // Values other than 0 that do nothing here: a wobble's speed without a wobble, voice 1
        // bent by the one before it (it has none), and noise's pitch, with no voice on noise.
        auto same = b.after({ { sc::WobbleSpeed, 40 }, { sc::BentByNeighbour, 1 } }, 200);
        auto longer = b.after({}, 200);
        CHECK(same.heard.size() == longer.heard.size());
        CHECK(same.heard == longer.heard);
        CHECK(same.game == longer.game);
    }

    TEST_CASE("the notes the game starts are told, and a run ahead has its own (#99)")
    {
        Band b(testrom::build_notes());
        take_notes(); // the listening begins
        auto listen = [&](int frames) {
            REQUIRE(headless::load_state(b.start));
            take_notes();
            std::vector<std::vector<Note>> out;
            for (int f = 0; f < frames; f++)
            {
                headless::run_frames(1);
                out.push_back(take_notes());
            }
            return out;
        };
        auto first = listen(60);
        int per_voice[8] = {};
        for (auto &f : first)
            for (auto &n : f)
                per_voice[n.voice & 7]++;
        CHECK(per_voice[0] >= 7); // both notes again every 128 ms
        CHECK(per_voice[0] <= 9);
        CHECK(per_voice[1] == per_voice[0]);
        CHECK(per_voice[2] == 0);
        CHECK(listen(60) == first);

        // With the second chip playing, each note still counts once.
        b.memory.write(Target::SOUND, sc::Silenced, 1);
        CHECK(listen(60) == first);
        clear_sound_changes();

        // A run ahead from a moment with a note waiting: it hears that one and its own, the game's stay.
        REQUIRE(headless::load_state(b.start));
        take_notes();
        for (int f = 0; f < 60 && waiting_notes().empty(); f++)
            headless::run_frames(1);
        REQUIRE_FALSE(waiting_notes().empty());
        auto waiting = waiting_notes();
        auto state = headless::save_state();
        SnesCoreAccess core;
        core.begin_unseen();
        CHECK(take_notes() == waiting);
        for (int f = 0; f < 20; f++)
            core.run_unseen_frame();
        CHECK(waiting_notes().size() >= 4);
        headless::load_state(state);
        core.end_unseen();
        CHECK(take_notes() == waiting);
    }

    TEST_CASE("every kind of setting changes the sound, and the game is the same as without it")
    {
        Band b;
        auto clean = b.after({});
        struct Try
        {
            const char *what;
            std::initializer_list<std::pair<int, int>> set;
        };
        const Try tries[] = {
            { "pitch", { { sc::Pitch, 24 } } },
            { "out of tune", { { sc::OutOfTune, 20 } } },
            { "wobble", { { sc::WobbleAmount, 20 } } },
            { "quieter", { { sc::Quieter, 100 } } },
            { "sides", { { sc::Sides, 1 } } },
            { "muffled", { { sc::Muffled, 120 } } },
            { "thin", { { sc::Thin, 120 } } },
            { "steps", { { sc::CoarseSteps, 10 } } },
            { "speed", { { sc::CoarseSpeed, 8 } } },
            { "robot", { { sc::Robot, 20 } } },
            { "stutter", { { sc::Stutter, 20 } } },
            { "backwards", { { sc::Backwards, 20 } } },
            { "voice 1's pitch", { { sc::Voice1Pitch, 16 } } },
            { "voice 2's instrument", { { sc::Voice1Instrument + 1, 1 } } },
            { "voice 1 silenced", { { sc::Silenced, 1 } } },
            { "voice 1 as noise", { { sc::AsNoise, 1 } } },
            { "voice 2 bent by voice 1", { { sc::BentByNeighbour, 2 } } },
            { "slow start", { { sc::SlowStart, 8 } } },
            { "die away", { { sc::DieAway, 25 } } },
            { "echo on voice 2", { { sc::EchoVoices, 2 } } },
            { "echo's loudness", { { sc::EchoLoudness, 100 } } },
            { "echo's time", { { sc::EchoTime, 9 } } },
            { "echo comes back", { { sc::EchoComesBack, 110 } } },
            { "echo's tone", { { sc::EchoTone, 3 } } },
        };
        for (auto &t : tries)
        {
            CAPTURE(t.what);
            auto with = b.after(t.set);
            CHECK(with.heard != clean.heard);
            CHECK(with.heard.size() == clean.heard.size()); // no sample lost or made up
            CHECK(with.game == clean.game);
        }
        CHECK(crossings(b.after({ { sc::Pitch, 96 } }).heard) > crossings(clean.heard) * 3 / 2); // an octave up
        CHECK(crossings(b.after({ { sc::Pitch, 256 - 96 } }).heard) < crossings(clean.heard) * 3 / 4);
        CHECK(loudness(b.after({ { sc::Quieter, 128 } }).heard) < loudness(clean.heard) * 0.6);
        // All voices silent and no echo left: nothing at all once the fade is over.
        auto silent = b.after({ { sc::Silenced, 255 }, { sc::EchoVoices, 1 } }, 200).heard;
        CHECK(loudness({ silent.end() - 2000, silent.end() }) < 2);
    }

    TEST_CASE("300 frames with every setting re-rolled each frame: the game never notices, and it is the game's own sound after")
    {
        Band b;
        REQUIRE(headless::load_state(b.start));
        std::vector<std::vector<uint8_t>> clean;
        for (int f = 0; f < 300; f++)
        {
            headless::run_frames(1);
            clean.push_back(Band::game_of(headless::save_state()));
        }
        headless::take_sound();
        headless::run_frames(30);
        auto own = headless::take_sound();

        REQUIRE(headless::load_state(b.start));
        Rng rng(2026);
        int differ = 0;
        for (int f = 0; f < 300; f++)
        {
            for (uint32_t i = 0; i < kSoundBytes; i++)
                b.memory.write(Target::SOUND, i, rng.chance(f % 3 ? 0.3 : 1.0) ? uint8_t(rng.range(0, 255)) : 0);
            headless::run_frames(1);
            differ += Band::game_of(headless::save_state()) != clean[size_t(f)];
        }
        CHECK(differ == 0);
        headless::take_sound();
        clear_chips(b.memory);
        headless::run_frames(30);
        auto after = headless::take_sound();
        REQUIRE(after.size() == own.size());
        // Past the fade, sample for sample.
        CHECK(std::equal(after.begin() + 2000, after.end(), own.begin() + 2000));
        CHECK_FALSE(sound_now().changed);
    }

    TEST_CASE("an echo that comes back as much as it can still dies out")
    {
        Band b;
        for (int tone : { 0, 1, 2, 3, 4 })
        {
            CAPTURE(tone);
            b.after({ { sc::EchoLoudness, 127 }, { sc::EchoComesBack, 127 }, { sc::EchoTone, tone }, { sc::EchoTime, 1 } }, 60);
            b.memory.write(Target::SOUND, sc::Silenced, 255); // nothing new goes in
            headless::run_frames(200);
            headless::take_sound();
            headless::run_frames(20);
            CHECK(loudness(headless::take_sound()) < 30);
        }
    }

    TEST_CASE("a save state carries the settings, one from before has none, and frames nobody hears leave the sound alone")
    {
        Band b;
        b.memory.write(Target::SOUND, sc::Pitch, 40);
        b.memory.write(Target::PICTURE, pc::Lean, 5);
        auto with = headless::save_state();
        clear_chips(b.memory);
        REQUIRE(headless::load_state(with));
        CHECK(b.memory.read(Target::SOUND, sc::Pitch) == 40);
        CHECK(b.memory.read(Target::PICTURE, pc::Lean) == 5);
        CHECK(b.memory.data(Target::SOUND)[sc::Pitch] == 40);

        // The second trailer (#88): the picture's settings only.
        std::vector<uint8_t> older(with.begin(), with.end() - std::ptrdiff_t(kSoundBytes + 1 + 4));
        for (char c : { 'S', 'X', 'T', '2' })
            older.push_back(uint8_t(c));
        REQUIRE(headless::load_state(older));
        CHECK(b.memory.read(Target::SOUND, sc::Pitch) == 0);
        CHECK(b.memory.read(Target::PICTURE, pc::Lean) == 5);
        clear_chips(b.memory);

        // Every frame followed by three unseen ones with other settings, as a spread test does.
        auto plain = b.after({ { sc::Pitch, 12 }, { sc::EchoLoudness, 90 } }, 30);
        b.rewind();
        b.memory.write(Target::SOUND, sc::Pitch, 12);
        b.memory.write(Target::SOUND, sc::EchoLoudness, 90);
        SnesCoreAccess access;
        for (int f = 0; f < 30; f++)
        {
            headless::run_frames(1);
            auto real = access.save_state();
            access.begin_unseen();
            b.memory.write(Target::SOUND, sc::Robot, 30);
            for (int i = 0; i < 3; i++)
                access.run_unseen_frame();
            REQUIRE(access.load_state(real));
            access.end_unseen();
        }
        auto tested = headless::take_sound();
        CHECK(tested.size() == plain.heard.size());
        CHECK(tested == plain.heard);
        clear_picture_lens();
    }

    TEST_CASE("a recipe on the sound, guarded: a place by name, below 0, and the next run starts without it")
    {
        auto parsed = parse_recipe(R"({"format":1,"name":"band","seed":7,"rules":[
            {"name":"bend","range":"Whole sound: pitch","op":{"type":"random","min":-32,"max":-1},"when":{"every_frames":5}},
            {"name":"echo","range":"Echo","op":{"type":"random","min":1,"max":60},"when":{"every_frames":30},"count":4}]})",
                                   {});
        REQUIRE(parsed.recipe);
        Harness h(testrom::build_sound(), *parsed.recipe, PolicyKind::Reroll);
        h.run(240);
        CHECK(h.outcomes.empty());
        CHECK(h.memory.read(Target::SOUND, sc::Pitch) >= 256 - 32);
        CHECK(h.memory.read(Target::SOUND, sc::EchoLoudness) != 0);
        h.engine.hold_starts(true);
        h.engine.set_active(false);
        h.engine.set_active(true);
        CHECK(h.control.between_frames(h.engine, h.access, &h.rom) == RunControl::Started::Fresh);
        CHECK(h.memory.read(Target::SOUND, sc::Pitch) == 0);
        clear_sound_changes();
    }
}

TEST_SUITE("find a value (#89)")
{
    TEST_CASE("the frame counter is found among all of work RAM by what it did, and Set Now moves what the game counts from")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build(testrom::Crash::None)));
        headless::run_frames(10);
        CoreMemory memory;
        auto ram = [&] { return std::span<const uint8_t>(memory.data(Target::WRAM), memory.size(Target::WRAM)); };
        REQUIRE(ram().size() == 0x20000);
        if (Memory.RAM[testrom::kFrameCounterAddr] > 200)
            Memory.RAM[testrom::kFrameCounterAddr] = 0; // no wrap in the middle of the search

        ValueSearch search;
        search.start(ram(), 1);
        CHECK(search.left() == 0x20000);
        headless::run_frames(3);
        size_t left = search.answer(ValueTest::Up, ram());
        CHECK(left >= 1);
        CHECK(left < 100); // a test ROM keeps little
        CHECK(search.holds(testrom::kFrameCounterAddr));
        CHECK(search.answer(ValueTest::Same, ram()) >= 1); // no frame ran
        headless::run_frames(2);
        search.answer(ValueTest::Up, ram());
        uint8_t now = Memory.RAM[testrom::kFrameCounterAddr];
        left = search.answer(ValueTest::Is, ram(), now);
        CHECK(left == 1);
        auto hits = search.hits(ram(), 10);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].offset == testrom::kFrameCounterAddr);

        // Set Now: the game counts on from what was written.
        memory.write(Target::WRAM, hits[0].offset, 100);
        headless::run_frames(5);
        CHECK(Memory.RAM[testrom::kFrameCounterAddr] == 105);
        CHECK(search.hits(ram(), 1)[0].now == 105);
        CHECK(search.hits(ram(), 1)[0].was == now);
    }
}

TEST_SUITE("memory triggers and bits (#90)")
{
    TEST_CASE("a rule gated on a bit of the game's frame counter fires in exactly the frames where the bit is set")
    {
        // Bit 3 of the counter is set for 8 frames in every 16. The rule adds 1 to a byte the
        // test ROM never touches, every frame its gate is open.
        constexpr uint32_t kTally = 0x1F00;
        Recipe recipe;
        recipe.name = "gated";
        recipe.seed = 1;
        Rule rule;
        rule.name = "tally";
        rule.range = { Target::WRAM, kTally, kTally };
        rule.op = { .type = OpType::Add, .min = 1, .max = 1 };
        rule.when = { .type = TriggerType::EveryFrames, .every = 1 };
        rule.when.only_while = "Bit 3";
        recipe.rules.push_back(rule);
        Harness h(testrom::build(testrom::Crash::None), recipe, PolicyKind::Skip);
        MemoryTrigger t;
        t.where = { Target::WRAM, testrom::kFrameCounterAddr, testrom::kFrameCounterAddr };
        t.bit = 3;
        h.engine.set_memory_triggers({ { "Bit 3", t } });
        Memory.RAM[kTally] = 0;
        // Count the frames where the engine will see the bit set: sampled where it reads, at
        // the frame hook.
        static int expected;
        static Harness *harness;
        expected = 0;
        harness = &h;
        S9xCorruptFrameHook = [] {
            expected += (Memory.RAM[testrom::kFrameCounterAddr] >> 3) & 1;
            harness->engine.on_frame(harness->rom);
        };
        headless::run_frames(64);
        CHECK(expected >= 31);
        CHECK(expected <= 33);
        CHECK(Memory.RAM[kTally] == expected);
    }

    TEST_CASE("a script counts what the running game does, and its trigger fires a rule once each time (UX-41)")
    {
        // Bit 3 of the frame counter turns true every 16 frames; every third time counts.
        constexpr uint32_t kTally = 0x1F00;
        Recipe recipe;
        recipe.name = "scripted";
        recipe.seed = 1;
        recipe.script = "var n = 0\ntrigger Every third\non Bit 3\n    n++\n    if n > 2\n        n = 0\n"
                        "        fire Every third\n    end\nend\n";
        Rule rule;
        rule.name = "tally";
        rule.range = { Target::WRAM, kTally, kTally };
        rule.op = { .type = OpType::Add, .min = 1, .max = 1 };
        rule.when = { .type = TriggerType::TurnsTrue, .turns = "Every third" };
        recipe.rules.push_back(rule);
        Harness h(testrom::build(testrom::Crash::None), recipe, PolicyKind::Skip);
        MemoryTrigger t;
        t.where = { Target::WRAM, testrom::kFrameCounterAddr, testrom::kFrameCounterAddr };
        t.bit = 3;
        h.engine.set_memory_triggers({ { "Bit 3", t } });
        CHECK(h.engine.missing_triggers().empty());
        Memory.RAM[kTally] = 0;
        // Where the engine reads, at the frame hook: how often the bit turned on.
        static int turned, was;
        static Harness *harness;
        turned = 0;
        was = -1;
        harness = &h;
        S9xCorruptFrameHook = [] {
            int is = (Memory.RAM[testrom::kFrameCounterAddr] >> 3) & 1;
            turned += was == 0 && is;
            was = is;
            harness->engine.on_frame(harness->rom);
        };
        headless::run_frames(200);
        CHECK(turned >= 12);
        CHECK(Memory.RAM[kTally] == turned / 3);
        CHECK(h.engine.script_state().values == std::vector<int32_t>{ turned % 3 });
        CHECK(h.engine.script_state().times == std::vector<uint32_t>{ uint32_t(turned / 3) });
    }

    TEST_CASE("a rule on one bit of the frame counter holds that bit; the game keeps counting in the others")
    {
        Recipe recipe;
        recipe.name = "bit";
        recipe.seed = 1;
        Rule rule;
        rule.name = "hold bit 7";
        rule.range = { Target::WRAM, testrom::kFrameCounterAddr, testrom::kFrameCounterAddr };
        rule.bits = 0x80;
        rule.op = { .type = OpType::Fill, .value = 0xFF };
        rule.when = { .type = TriggerType::EveryFrames, .every = 1 };
        recipe.rules.push_back(rule);
        Harness h(testrom::build(testrom::Crash::None), recipe, PolicyKind::Skip);
        Memory.RAM[testrom::kFrameCounterAddr] = 0;
        headless::run_frames(1);
        uint8_t low = Memory.RAM[testrom::kFrameCounterAddr] & 0x7F;
        for (int i = 0; i < 40; i++)
        {
            headless::run_frames(1);
            low = uint8_t((low + 1) & 0x7F);
            CHECK((Memory.RAM[testrom::kFrameCounterAddr] & 0x7F) == low); // the game's count goes on
        }
        // The rule set bit 7 at each frame's start, and the game's increment carried on from there.
        CHECK((Memory.RAM[testrom::kFrameCounterAddr] & 0x80) != 0);
    }

    TEST_CASE("a search for one bit finds bit 0 of the frame counter among a million")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build(testrom::Crash::None)));
        headless::run_frames(10);
        CoreMemory memory;
        auto ram = [&] { return std::span<const uint8_t>(memory.data(Target::WRAM), memory.size(Target::WRAM)); };
        ValueSearch search;
        search.start(ram(), ValueSearch::kBit);
        CHECK(search.left() == 0x100000);
        // Bit 0 flips every frame: answer what it did after one frame, then after two.
        for (int round = 0; round < 6 && search.left() > 1; round++)
        {
            bool before = Memory.RAM[testrom::kFrameCounterAddr] & 1;
            headless::run_frames(1);
            search.answer(before ? ValueTest::Down : ValueTest::Up, ram());
            headless::run_frames(2);
            search.answer(ValueTest::Same, ram());
        }
        CHECK(search.left() == 1);
        CHECK(search.holds(testrom::kFrameCounterAddr, 0));
        auto hits = search.hits(ram(), 4);
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].offset == testrom::kFrameCounterAddr);
        CHECK(hits[0].bit == 0);
    }
}

TEST_SUITE("time echo (#94)")
{
    TEST_CASE("the game's frame counter goes back to what it was, and the game counts on from there")
    {
        Recipe recipe;
        recipe.name = "echo";
        recipe.seed = 1;
        Rule rule;
        rule.name = "back 20";
        rule.range = { Target::WRAM, testrom::kFrameCounterAddr, testrom::kFrameCounterAddr };
        rule.op.type = OpType::Echo;
        rule.op.frames_ago = 20;
        rule.when.type = TriggerType::EveryFrames;
        rule.when.every = 50;
        recipe.rules.push_back(rule);
        Harness h(testrom::build(testrom::Crash::None), recipe, PolicyKind::Skip);
        headless::run_frames(1);
        uint8_t last = Memory.RAM[testrom::kFrameCounterAddr];
        int jumps = 0;
        for (int i = 0; i < 160; i++)
        {
            headless::run_frames(1);
            uint8_t now = Memory.RAM[testrom::kFrameCounterAddr];
            if (now != uint8_t(last + 1))
            {
                jumps++;
                CHECK(now == uint8_t(last + 1 - 20));
            }
            last = now;
        }
        CHECK(jumps == 3); // frames 50, 100 and 150
    }

    TEST_CASE("every memory it works on can be read in one piece as it reads byte by byte")
    {
        REQUIRE(headless::init());
        REQUIRE(headless::load_rom_memory(testrom::build(testrom::Crash::None)));
        headless::run_frames(30);
        CoreMemory memory;
        for (auto t : kAllTargets)
            if (auto raw = memory.data(t))
                for (uint32_t i = 0; i < memory.size(t); i++)
                    if (raw[i] != memory.read(t, i))
                        FAIL(target_name(t) << " differs at " << i);
    }
}

TEST_SUITE("triggers in strength maps (#91)")
{
    TEST_CASE("a map on a bit of the game's frame counter: the strength goes up while it is set and down while it isn't")
    {
        // Bit 3 of the counter is set for 8 frames in every 16. Add while held 2 on it, Not held
        // Subtract while held 1: the strength climbs 8 in each 16 frames, frame for frame.
        constexpr uint32_t kTally = 0x1F00;
        Recipe recipe;
        recipe.name = "mapped";
        recipe.seed = 1;
        Rule rule;
        rule.name = "tally";
        rule.range = { Target::WRAM, kTally, kTally };
        rule.op = { .type = OpType::Add, .min = 1, .max = 1 };
        rule.when = { .type = TriggerType::EveryFrames, .every = 1 };
        rule.intensity = 0.2;
        StrengthMapEntry up, down;
        up.input.trigger = down.input.trigger = "Bit 3";
        down.input.not_held = true;
        up.change = MapChange::AddWhileHeld;
        up.value = 2;
        down.change = MapChange::SubtractWhileHeld;
        down.value = 1;
        rule.strength_map = { up, down };
        recipe.rules.push_back(rule);
        Harness h(testrom::build(testrom::Crash::None), recipe, PolicyKind::Skip);
        MemoryTrigger t;
        t.where = { Target::WRAM, testrom::kFrameCounterAddr, testrom::kFrameCounterAddr };
        t.bit = 3;
        h.engine.set_memory_triggers({ { "Bit 3", t } });
        // What the strength should be, worked out from the bit where the engine reads it.
        static double expected;
        static int wrong, frames;
        static Harness *harness;
        expected = 20;
        wrong = frames = 0;
        harness = &h;
        S9xCorruptFrameHook = [] {
            bool set = (Memory.RAM[testrom::kFrameCounterAddr] >> 3) & 1;
            expected = std::clamp(expected + (set ? 2.0 : -1.0), 0.0, 100.0);
            harness->engine.on_frame(harness->rom);
            frames++;
            wrong += std::lround(harness->engine.recipe().rules[0].intensity * 100.0) != std::lround(expected);
        };
        headless::run_frames(64);
        CHECK(frames >= 63);
        CHECK(wrong == 0);
        CHECK(expected >= 48); // 20, and about 8 a 16 frames
        CHECK(expected <= 56);
        CHECK(h.engine.missing_triggers().empty());
    }
}
