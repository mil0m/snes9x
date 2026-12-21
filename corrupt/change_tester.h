#pragma once
#include "crash_detector.h"
#include "crash_guard.h"
#include "derail.h"
#include "engine.h"
#include "rom_keeper.h"

#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

// Test before applying (roadmap #52): a live ROM change only reaches the game once it has
// been played a few seconds ahead, unseen, without crashing. This is what every way of doing
// that shares: the interface the front end holds, and the rules for a verdict. The two ways:
//   InFrameTester (test_ahead.h)  plays the whole test inside one frame: no delay, but the
//                                 game freezes meanwhile (0.1-0.2 s);
//   SpreadTester (spread_test.h)  plays a few test frames per real frame and holds the change
//                                 back until it passes. The app uses this one.
// Plans: docs/corruption/2026-11-01-safety-plan.md, 2026-12-21-spread-test-plan.md.
namespace corrupt
{

struct AheadConfig
{
    uint32_t frames = uint32_t(kTestFirstSeconds * 60); // how far ahead each test plays; 0: nothing is tested
    unsigned tries = 3;    // picks tried per firing (the first, then re-rolls) before skipping it
    uint32_t settle_frames = 60; // a run stops early once every written byte was used this long ago
    bool by_default = true; // rules that don't say for themselves (Rule::test_first) are tested

    bool tests(const Rule &rule) const; // this rule's live changes are tested
    bool tests_any(const Recipe &recipe) const;
};

// What the recipe asks for: its test_first is how many seconds, and 0 leaves only the rules that
// say Always, tested for the usual time. `enabled`: the player's switch, which beats them all.
AheadConfig ahead_config(const Recipe &recipe, bool enabled = true);

struct AheadResult
{
    enum Kind
    {
        Nothing,  // no live ROM write to test
        Testing,  // a test is under way; the changes are held back until it's done (SpreadTester)
        Kept,     // tested, and the first pick goes ahead
        Rerolled, // the first pick crashed; a re-rolled one survived and goes ahead
        Skipped,  // every pick crashed: the engine skips this firing
    } kind = Nothing;

    unsigned runs = 0;    // runs ahead made, control runs included
    unsigned rerolls = 0;
    std::vector<uint32_t> written; // ROM offsets the real game will change
    std::vector<uint32_t> skipped; // ROM offsets that won't be
    std::vector<uint32_t> untried; // of `written`, those the game didn't use in the window: untested
    std::string failure;  // what the last failed pick did ("stopped the CPU (STP at $00:806B) 0.2 s in")
    std::string summary;  // in full; empty for Nothing and a plain Kept
    std::string headline; // in a few words, for the panel's message line
    double ms = 0;        // wall time spent in this call
};

// What a run ahead needs from around it, besides the core.
struct AheadHooks
{
    // The instant revert's watch (#51), taken once per frame ahead; none: landings aren't seen.
    std::function<std::optional<DerailWatch::Note>()> take_derail;
    // Around each stretch of frames ahead: for keeping learning that isn't real out of the
    // session (the tracer's jump log).
    std::function<void()> begin, end;
    // The watch behind take_derail, for a test spread over frames to swap its own in and out
    // (what the CPU just did differs between the two); none: they share it.
    DerailWatch *watch = nullptr;
};

// What one run ahead plays and looks at.
struct RunSpec
{
    // The bytes under test: their uses are seen, and a landing naming one of them is theirs.
    std::vector<uint32_t> watched;
    // The engine's ROM writes after this frame are dropped during the run (unset: none).
    std::optional<uint64_t> quiet_after;
    uint32_t frames = 180;
    uint32_t settle_frames = 60; // stops early once every watched byte was used this long ago
    bool pictures = false; // draw each frame and keep its picture (#78's freeze check); slower
};

struct RunVerdict
{
    enum Kind
    {
        Survived,
        Crashed,
        Inconclusive, // a landing blamed on other changes: not these bytes' to answer for
    } kind = Survived;
    bool guilty = false; // crashed, and a watched byte was what did it beyond doubt (a landing)
    bool used = false;   // the game ran or read a watched byte
    std::vector<uint32_t> culprits; // with a landing: the watched bytes it blamed
    std::vector<uint32_t> unused;   // watched bytes the game never ran or read in the window
    uint32_t frames = 0;            // frames played
    std::string text;
    std::vector<uint64_t> pictures; // with RunSpec::pictures: each frame's picture (an undrawn frame repeats the last)
};

// Judges one run ahead, frame by frame, however the frames are spread.
class RunJudge
{
  public:
    // The run is about to start after engine frame `start`: "used" means used from here.
    void begin(const RunSpec &spec, uint64_t start, std::span<uint8_t> flags);
    // One frame ahead ran. True: the run is over (a crash, settled, or the window's end).
    bool after_frame(const FrameSignals &sampled, const std::optional<DerailWatch::Note> &note,
                     std::span<const uint8_t> flags);
    RunVerdict finish(std::span<const uint8_t> flags);
    uint32_t frames() const { return verdict.frames; }

  private:
    RunSpec spec;
    uint64_t start = 0;
    CrashDetector detector;
    RunVerdict verdict;
    std::vector<bool> seen; // per watched byte
    size_t seen_count = 0;
    uint32_t last_first_use = 0;
};

// Decides what becomes of the changes under test, from its runs: go ahead, roll again, or be
// skipped. The caller plays what it asks for; the changes are engine events, named by rule index.
class ChangeTrial
{
  public:
    enum class Next
    {
        Run,     // play the changes ahead
        Control, // play the same frames without them
        Repick,  // roll() was called on the engine: work out the new picks and give them to repicked()
        Reserve, // as Repick, with the salts of a pick set aside earlier, to reserved()
        Done,    // result() says what goes ahead
    };

    // `key`: makes this trial's re-rolls its own (the frame it began).
    void begin(const AheadConfig &cfg, uint64_t key, std::vector<LoggedEvent> planned);
    Next after_run(const RunVerdict &v, Engine &engine);
    Next after_control(const RunVerdict &v, Engine &engine);
    Next repicked(std::vector<LoggedEvent> planned);
    void reserved(std::vector<LoggedEvent> planned);

    const std::vector<LoggedEvent> &planned() const { return plan; }
    std::vector<uint32_t> offsets() const; // of the planned writes
    const std::set<uint32_t> &bad_rules() const { return bad; } // whose picks crashed so far
    // Done, and Skipped: the rules whose writes don't go ahead.
    const std::set<uint32_t> &skipped_rules() const { return now_bad; }
    AheadResult result() const; // texts included

  private:
    Next decide(bool guilty, const RunVerdict &v, Engine &engine);
    Next roll(Engine &engine);

    AheadConfig cfg;
    uint64_t key = 0;
    unsigned attempt = 0;
    std::vector<LoggedEvent> plan;
    std::optional<bool> baseline_crashes; // the same window without the writes (asked once)
    RunVerdict crashed;                   // the run that asked for the control
    std::string bad_names;                // the rules whose picks crashed
    std::set<uint32_t> bad, now_bad;      // ...by index
    // A re-roll that survives only because the game never touched it proves nothing; the
    // first such is kept in reserve (its rules' salts) while a pick the game ran is sought.
    std::vector<std::pair<uint32_t, uint64_t>> reserve;
    AheadResult out;
};

// Tests live ROM changes before they land. Lives on the emulation thread; only called
// between frames.
class ChangeTester
{
  public:
    virtual ~ChangeTester() = default;

    void set_config(const AheadConfig &c) { cfg = c; }
    const AheadConfig &config() const { return cfg; }

    // Last thing between frames, before the next frame runs. The engine, the core, the ROM and
    // `flags` (the code map the tracer writes into) are left as they were, except for what the
    // verdict changes: a re-rolled rule's salt, and which changes the engine lets through.
    virtual AheadResult before_frame(Engine &engine, RomKeeper &rom, CoreAccess &core, std::span<uint8_t> flags,
                                     const AheadHooks &hooks = {}) = 0;
    // The game went elsewhere (a rollback, a state loaded): a test under way is dropped. What
    // it held stays the engine's to say (its snapshots hold it), and is tested afresh.
    virtual void cancel(RomKeeper & /*rom*/) {}
    // Nothing will be tested for now (no tracer, no live ROM rules): drops the test, and lets
    // what is held through.
    virtual void stop(Engine & /*engine*/, RomKeeper & /*rom*/) {}
    // The core's state was loaded and put back by something that changed nothing (a kept
    // moment's check, a change tried ahead): `timeline` is the game's own still.
    virtual void accept(uint64_t /*timeline*/) {}
    virtual bool testing() const { return false; } // a test is under way

    unsigned tested() const { return firings_tested; } // tests begun since reset
    unsigned rerolled() const { return firings_rerolled; }
    unsigned skipped() const { return firings_skipped; }
    void reset_counts() { firings_tested = firings_rerolled = firings_skipped = 0; }

  protected:
    void count(const AheadResult &r)
    {
        firings_rerolled += r.kind == AheadResult::Rerolled;
        firings_skipped += r.kind == AheadResult::Skipped;
    }

    AheadConfig cfg;
    unsigned firings_tested = 0, firings_rerolled = 0, firings_skipped = 0;
};

} // namespace corrupt
