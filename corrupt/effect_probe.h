#pragma once
#include "crash_guard.h"
#include "derail.h"
#include "picture.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// What does each function do (#106)? From one instant, the next seconds are played unseen: once as
// they are, then once for each function with that one off, the same buttons pressed each time. The
// machine is the same to the bit, so whatever differs is that function missing.
namespace corrupt
{

struct FunctionToTry
{
    uint32_t entry = 0;                // where it starts in the ROM
    std::vector<uint8_t> bytes{ 0x60 }; // written there: the return that skips it, or a line of it changed (#108)
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> also; // more places, at the same time (#109)
    // In work RAM instead (#114): the bytes are flipped by these bits, once, just before the first of them is read.
    bool ram = false;
    bool set = false; // and there they are values, not bits to flip (#130)
    // The picture chip's settings instead (#137): on from the start, by set_setting.
    std::vector<std::pair<uint32_t, uint8_t>> settings;
    std::vector<bool> stays; // which of `bytes` aren't written at all; empty: all are
};

struct FunctionEffect
{
    enum Kind
    {
        Nothing, // nothing seen or heard in the time
        Shows,   // the picture differs, maybe the sound too
        Sound,   // only the notes differ
        Freezes, // the picture stops where it moved without it
        Crashes,
    };
    uint32_t entry = 0; // where the bytes went
    Kind kind = Nothing;
    double apart = 0;    // the largest share of the picture that differed, 0..1
    uint32_t from = 0;   // the frame it first did (or the crash)
    bool sound = false;  // the notes differ
    bool lands = false;  // it sends the CPU where no code is, though the game may go on: the instant revert takes it back
    Picture with, without; // the two where they were furthest apart; empty when they never were
};

// Whether missing it shows, or is heard, and the game goes on.
inline bool shows_and_goes_on(const FunctionEffect &e) { return e.kind == FunctionEffect::Shows || e.kind == FunctionEffect::Sound; }

struct EffectConfig
{
    uint32_t frames = 150; // played for each
    uint32_t look = 10;    // the picture is drawn and compared every so many
    uint32_t still = 4;    // looks at the end that are all one picture: it froze
    double least = 0.0005; // the share that counts as a difference: a few sprites' pixels
};

// Some frames at a time, between two of the game that plays on. After each step the core and the ROM are
// as they were before it; the engine must not run meanwhile.
class EffectProbe
{
  public:
    explicit EffectProbe(EffectConfig config = {}) : cfg(config) {}

    bool start(CoreAccess &core, std::vector<FunctionToTry> functions, std::span<const uint8_t> rom); // false: no state
    // Plays up to `frames` more. True when it is done (or was never started).
    bool step(CoreAccess &core, std::span<uint8_t> rom, std::span<uint8_t> flags, uint32_t frames);
    void stop();
    bool looking() const { return started; }
    size_t tried() const { return effects.size(); }
    size_t of() const { return functions.size(); }

    std::vector<FunctionEffect> effects; // in the order asked, as they are found
    uint32_t played = 0; // frames
    size_t unused = 0;   // of the effects: their bytes weren't used in the time, so nothing was played
    // The instant revert's watch (#51), taken after each frame; none: `lands` is never set.
    std::function<std::optional<DerailWatch::Note>()> take_derail;
    std::function<void(uint32_t, uint8_t)> set_setting; // for tries of settings; the core's states hold them
    // Work RAM, for tries that are in it; set before start. The first run then notes which bytes are read and when.
    std::span<uint8_t> ram;
    static constexpr uint8_t kNotRead = 0xFF;
    std::vector<uint8_t> first_read; // per byte of it, which `look` of the first run; until it stops
    // Whether the first run used that byte of the ROM; once it is over, until it stops.
    bool rom_used(uint32_t at) const { return at < rom_first.size() && rom_first[at] != kNotRead; }
    // The first run is over; one is found out (index: size() - 1). Both may call try_next.
    std::function<void()> on_base;
    std::function<void(FunctionEffect &)> on_effect;
    void try_next(std::vector<FunctionToTry> these); // before those still waiting
    bool all_frames = false; // for measuring: play every one from the start, used or not

  private:
    struct Run
    {
        std::vector<uint8_t> state; // where it has got to
        uint32_t frame = 0;
        std::vector<uint64_t> looks; // hashes
        std::vector<Note> notes;
        bool crashed = false;
        uint32_t crashed_at = 0;
    };
    void finish(FunctionEffect &e);
    void see_used();                      // which of the functions' bytes the run with everything on has used by now
    bool begin(const FunctionToTry &f);   // false: its bytes are never used, so there's nothing to play

    // The run with everything on, every `look` frames: until a function's bytes are first used, the run
    // without it is that one, so it starts there.
    struct Stop
    {
        std::vector<uint8_t> state;
        size_t notes = 0;
    };
    static constexpr uint32_t kNever = UINT32_MAX;
    std::vector<Stop> stops;
    std::vector<uint8_t> marks;       // of the ROM's bytes; empty when the core can't tell
    std::vector<uint8_t> rom_first;   // per byte of the ROM: the stop before its first use, or kNotRead

    EffectConfig cfg;
    std::vector<uint8_t> origin, origin_rom;
    std::vector<FunctionToTry> functions;
    std::vector<Picture> clean; // of the run with everything on
    Run base, now;
    FunctionEffect found; // the one being tried
    std::vector<uint32_t> ram_reads;
    bool started = false, have_base = false, watching = false, begun = false, poked = false;
};

// The buttons pressed for you in frame `f`: walk each way, jump, act.
Pads effect_buttons(uint32_t f);

} // namespace corrupt
