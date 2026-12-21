#pragma once
#include "change_tester.h"

// Test before applying in one go: the whole test inside one frame.
namespace corrupt
{

// One run ahead, unseen and unheard, and everything put back after it: the core's state, the
// engine (and its pressed hotkeys), the ROM, the code map's flags. Used by InFrameTester
// (#52) and by trying a change ahead (#78).
class RunAhead
{
  public:
    RunVerdict play(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                    const AheadHooks &hooks, const RunSpec &spec);

  private:
    RunJudge judge;
    std::vector<uint8_t> state, flags_before;
};

// The first way to test before applying (#52): when the engine's next frame writes to the ROM,
// plays all the runs it takes right there, then lets that frame make the change or not. The
// change lands when it fires, but the game freezes for the test (0.1-0.2 s, picture and sound),
// so the app uses SpreadTester instead. Kept as a second backend that can be injected: the
// tests run it, and corrupt-smoke --ahead measures it.
class InFrameTester : public ChangeTester
{
  public:
    AheadResult before_frame(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                             const AheadHooks &hooks = {}) override;

  private:
    RunAhead runner;
};

} // namespace corrupt
