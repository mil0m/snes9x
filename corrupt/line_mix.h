#pragma once
#include "effect_probe.h"
#include "patches.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

// Surprise Me (#109): a few lines of the game's code changed at once, that do something you can see or hear
// and let it go on. Lines are tried one at a time ahead, unseen (#108), until enough do; then a few of them
// together, for longer.
namespace corrupt
{

struct LineMixConfig
{
    size_t many = 3;         // lines changed at once
    size_t enough = 12;      // that do something: then no more are tried
    size_t hopeless = 24;    // tried without one that does anything: no more either (about half do, #108)
    size_t most = 60;        // tried at all: where little shows any more, the rest won't do better
    size_t sets = 8;         // tried together at most
    uint32_t together = 600; // frames a set is played
    double drowned = 0.6;    // more of the picture than this: only when there's nothing gentler
    bool gentle_only = false; // not even then
};

// Some frames at a time, like the probe it uses: after each step the core and the ROM are as they were.
class LineMix
{
  public:
    explicit LineMix(LineMixConfig config = {}) : cfg(config) {}

    // `lines`: the changes to choose from, best shuffled; the first ones are tried first. False: no state.
    bool start(CoreAccess &core, std::vector<Change> lines, std::span<const uint8_t> rom);
    bool step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames); // true: done
    void stop();
    bool looking() const { return phase != Phase::Idle; }
    bool together() const { return phase == Phase::Together; }
    size_t tried() const { return alone; }          // lines
    size_t doing() const { return good.size(); }    // of those, that do something and go on

    std::vector<Change> chosen; // when done; empty: nothing was found
    // The instant revert's watch: what it would take back isn't chosen then (EffectProbe::take_derail).
    std::function<std::optional<DerailWatch::Note>()> take_derail;
    // Changes a copy of the ROM the tries start from (what a rule turned off for a moment is on in it).
    std::function<void(std::span<uint8_t>)> beneath;

  private:
    enum class Phase
    {
        Idle,
        Alone,
        Together,
    };
    std::vector<uint8_t> base(std::span<const uint8_t> rom) const;
    bool begin_sets(CoreAccess &core, std::span<const uint8_t> rom);

    LineMixConfig cfg;
    Phase phase = Phase::Idle;
    EffectProbe probe;
    std::vector<Change> lines;
    std::vector<std::pair<size_t, double>> good; // the line, how much of the picture it changed
    std::vector<std::vector<size_t>> sets;       // of lines
    size_t alone = 0, looked = 0;
    std::optional<size_t> fallback; // a set that goes on, but drowns the picture
};

} // namespace corrupt
