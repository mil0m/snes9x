#pragma once
#include "change_tester.h"

// Test before applying without freezing the game. Plan: docs/corruption/2026-12-21-spread-test-plan.md.
namespace corrupt
{

// Holds every live ROM change back and tests it ahead in small steps, between the real game's
// frames. While it's on, the engine keeps rules' ROM writes instead of making them
// (CodeWrites::Hold); this takes everything held as one batch, plays it ahead unseen from the
// moment the test begins, and lets it land (as tested), roll again, or be dropped. What fires
// meanwhile waits, and is the next batch.
//
// A test has its own copy of all that moves on with a frame: the core's state, the engine's
// timeline, the ROM (the keeper's side timeline), the code map's flags and the landing watch.
// Each step swaps them in, plays kFramesPerStep frames, and swaps the game's back.
//
// The pace is a constant, never measured: the frame a change lands on follows from the test
// alone, so the same recipe and seed play out the same on every machine.
class SpreadTester : public ChangeTester
{
  public:
    static constexpr uint32_t kFramesPerStep = 3;

    AheadResult before_frame(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                             const AheadHooks &hooks = {}) override;
    void cancel(RomKeeper &rom) override;
    void stop(Engine &engine, RomKeeper &rom) override;
    void accept(uint64_t t) override { timeline = t; }
    bool testing() const override { return running; }

  private:
    // Everything a test has of its own.
    struct Moment
    {
        std::vector<uint8_t> core, flags;
        EngineTimeline engine;
        std::vector<Note> notes; // started, and not yet taken by the engine (#99)
    };

    bool begin(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags);
    void begin_run(Engine &engine, RomKeeper &rom, bool control);
    std::optional<RunVerdict> step(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                                   const AheadHooks &hooks);

    bool running = false;
    bool control = false; // this run is the one without the changes
    uint64_t through = 0; // the batch: every held firing up to this serial
    ChangeTrial trial;
    RunJudge judge;
    Moment start, now;         // where the test began (each run starts there), and where its run is
    DerailWatch watch;         // the test's own
    std::vector<uint8_t> real; // the game's state during a step

    // To notice that the game or the recipe isn't what the test started from.
    uint64_t edits = 0, last_frame = 0, timeline = 0;
};

} // namespace corrupt
