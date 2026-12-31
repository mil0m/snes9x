#pragma once
#include "corrupt/calls.h"
#include "corrupt/change_risk.h"
#include "corrupt/effect_probe.h"
#include "corrupt/function_change.h"
#include "corrupt/knobs.h"
#include "corrupt/patches.h"
#include "corrupt/stand_in.h"
#include "corrupt/try_change.h"
#include "corrupt/what_if.h"
#include "corrupt/write_watch.h"
#include "TriggerChoices.hpp"

#include <cstdint>
#include <filesystem>
#include <utility>

#include <memory>
#include <set>
#include <optional>
#include <string>
#include <vector>

// A knob of the game (#126), whoever found it.
struct KnobShown
{
    corrupt::KnownKnob known;
    std::filesystem::path picture; // may not be there
};

// The last seconds of the game, written to a file, and what else a search in them needs (#126).
struct JustPlayed
{
    std::string game; // FunctionSource::gameKey()
    std::filesystem::path rom, library;
    std::string user;
};

// One function the call graph knows (#26), as the Functions window shows it (#34).
struct FunctionRow
{
    corrupt::Function f;
    std::optional<uint32_t> address;    // the CPU address it's called at, for showing
    bool off = false;                   // its entry holds the return byte now (or will at the next frame)
    bool pending = false;               // a flip is queued: `off` is what the next frame makes it (#72)
    std::optional<corrupt::Switch> kept; // the recipe's switch for it, if any
    std::string label;                  // everyone's names for it (#59), empty if nobody named it
    std::string my_name;                // yours
    size_t body_bytes = 0;              // its code (#58); 0 when the map doesn't know it yet
    bool open_ended = false;            // it leaves through a jump table: some of it may be elsewhere
    std::vector<std::pair<uint32_t, uint32_t>> runs; // its code, as ROM ranges
    bool guarded = false;               // other rules and paint leave it alone
    std::optional<corrupt::Protect> protect; // the recipe protects it
    std::vector<corrupt::Change> changes;    // the recipe's changes in it (#60)
    std::shared_ptr<const corrupt::FunctionEffect> effect; // what the game did without it (#106), once tried
    std::optional<uint32_t> stand_in;   // the function that runs in its place now (#116)
    int skips = 0;                      // a rule skips it in this share of the frames, in percent (#105)
};

// A finished try of a change (#78); ids grow, so a window can tell a new one from the last.
struct TriedChange
{
    uint64_t id = 0;
    corrupt::Change change;
    corrupt::TryResult result;
};

// How far finding out what they do has come (#106).
struct EffectsState
{
    bool looking = false;
    size_t tried = 0, of = 0;
    size_t different = 0; // of the tried ones: something was different without it
    int looks = 0;    // counts the ones that finished
    std::string news; // about the last one, when something is to be said
};

// How far trying some changes, one at a time, has come (#108).
struct TriesState
{
    bool looking = false;
    size_t of = 0;
    int looks = 0;    // counts the ones that finished
    std::string news; // about the last one, when something is to be said
    std::vector<std::shared_ptr<const corrupt::FunctionEffect>> found = {}; // in the order asked
    uint32_t ask = 0; // counts tryEach: another one now, and these answers are somebody else's
};

// Surprise Me (#109): how far it is, and what it changed.
struct SurpriseState
{
    bool looking = false;
    std::string doing;             // "trying lines: 7 of them do something"
    int looks = 0;                 // counts the ones that finished
    std::string news;              // why nothing was found; empty: it was
    std::vector<std::string> what; // "$80:99EE LDA #$04 became LDA #$0E"
    int rot = 0;                   // Slow Rot (#113): seconds from one line to the next; 0: off
    size_t rotted = 0;             // its lines, also when it stopped
    int next = 0;                  // seconds to its next one
};

// What could happen here (#117): pictures of the next seconds, each with one more thing in the code changed.
struct WhatIfPicture
{
    corrupt::WhatIf idea;
    std::shared_ptr<const corrupt::FunctionEffect> effect;
    std::string words; // "$80:A047 LDA #$04 became LDA #$01"
};
struct WhatIfState
{
    bool looking = false;
    size_t tried = 0; // since the last look() or go on
    int gallery = 0;  // counts look(): another one, and `found` started again
    std::string news; // why it stopped, when something is to be said
    std::vector<std::shared_ptr<const WhatIfPicture>> found;
    std::vector<std::string> in; // what you picked and is in the game now, the first one first
    std::string about;           // one of the characters, by name (#131); empty: whatever can happen
};

// Who sets a value (#112): one line of the game's code that writes the watched place.
struct WriterRow
{
    struct Line
    {
        uint32_t at = 0;                 // in the ROM (or a CPU address, when it isn't in it)
        std::optional<uint32_t> address; // for showing
        std::string text;                // "STA $0DBE"
        std::string means;               // the same in words
        std::string in;                  // the function it's in
        bool can_change = false;         // functionAt knows it
    };
    corrupt::Writer w;
    Line line;
    std::vector<Line> before; // run just before it last changed the value, newest first
};
struct WritesState
{
    bool watching = false;
    uint32_t first = 0, last = 0;
    uint32_t value = 0;  // now
    uint64_t frames = 0; // watched so far
    std::vector<WriterRow> writers;
};

// What the Functions window needs from the running game.
struct FunctionSource
{
    virtual std::vector<FunctionRow> functions() = 0; // busiest now first
    virtual bool running() = 0;                       // corruption is on: flips happen
    virtual std::string flip(uint32_t entry) = 0;     // off <-> on at the next frame; error or empty
    // Audition (#95): that function off until another is held or none is; error or empty.
    virtual std::string holdOff(std::optional<uint32_t> /*entry*/) { return "it can't be turned off here"; }
    virtual bool paused() { return false; } // the game stands still: nothing to see
    // Into the recipe as a switch (replacing one on the same entry); error or empty.
    // A timer (#61): off for `for_frames` of every `every` frames (0, 0: none). Or off while a trigger is true (#110).
    virtual std::string keep(uint32_t entry, int hotkey, bool start_off, const std::string &note, uint32_t every = 0,
                             uint32_t for_frames = 0, const corrupt::Gate &gate = {}) = 0;
    // What a switch or a change can follow (#110).
    virtual TriggerList triggers() { return {}; }
    // Plays the next seconds unseen once for each function that runs now, with that one off, a bit
    // between every two frames (#106). The answers come in the rows. Error or empty.
    virtual std::string findEffects() { return "it can't be found out here"; }
    virtual EffectsState effects() { return {}; }
    // The game skips it in `percent` of its frames, others each time (#105): a rule in the recipe,
    // whose strength that is. 0 takes the rule out. Error or empty.
    virtual std::string skip(uint32_t /*entry*/, int /*percent*/) { return "it can't be skipped here"; }
    virtual void forget(uint32_t entry) = 0; // out of the recipe; the ROM stays as it is
    // Guard it from other rules and paint (deep: what it calls too), or stop; error or empty.
    virtual std::string protect(uint32_t entry, bool on, bool deep) = 0;
    // Your name for it, shared through the library (empty removes it); error or empty.
    virtual std::string setName(uint32_t entry, const std::string &name) = 0;

    // Change a function (#60). What in its code can change (from the clean ROM).
    virtual std::vector<corrupt::ChangeOption> changeOptions(uint32_t entry) = 0;
    // What each of those options' value feeds into (#77), in the same order; empty: unknown.
    virtual std::vector<corrupt::FeedReading> changeFeeds(uint32_t /*entry*/) { return {}; }
    // Run the whole function again at each call (#97): the change for `times` in all, or nothing, with
    // `why` it can't (empty: nothing to say). And how often it runs now, 1 when nobody changed that.
    virtual std::optional<corrupt::Change> repeatChange(uint32_t /*entry*/, int /*times*/, std::string & /*why*/) { return std::nullopt; }
    virtual int runsNow(uint32_t /*entry*/) { return 1; }
    // Other functions that could run in its place (#116), another set for another seed. None: `why`.
    virtual std::vector<corrupt::StandIn> standIns(uint32_t /*entry*/, uint64_t /*seed*/, size_t /*most*/, std::string & /*why*/) { return {}; }
    // The bytes there now, and in the clean ROM.
    virtual std::vector<uint8_t> romNow(uint32_t at, size_t n) = 0;
    virtual std::vector<uint8_t> romClean(uint32_t at, size_t n) = 0;
    // A call sent to another function: the bytes, or nothing if it can't go there.
    virtual std::optional<std::vector<uint8_t>> redirectBytes(const corrupt::ChangeOption &o, uint32_t entry) = 0;
    // Its value in (on) or the clean bytes back (off), at the next frame while corruption is on.
    virtual std::string applyChange(const corrupt::Change &c, bool on) = 0;
    virtual std::string keepChange(const corrupt::Change &c) = 0; // into the recipe (replacing one at the same place)
    virtual void forgetChange(uint32_t at) = 0;                    // out of the recipe; the ROM stays as it is
    // Try it 5 s ahead, unseen, and once without it (#78): played between frames, while the
    // game runs; the answer comes as lastTry(). Error or empty.
    virtual std::string tryChange(const corrupt::Change & /*c*/) { return "it can't be tried here"; }
    virtual std::optional<TriedChange> lastTry() { return std::nullopt; }
    // Plays the next seconds unseen once for each of these patches, as findEffects does for functions
    // (#108), or stops it. Error or empty.
    virtual std::string tryEach(std::vector<corrupt::FunctionToTry> /*patches*/) { return "they can't be tried here"; }
    virtual TriesState triedEach() { return {}; }
    virtual void stopTrying() {}
    // Finds a few lines of the running code that do something when changed and let the game go on, and changes
    // them: in the recipe and in the game, in place of the last ones (#109). Error or empty.
    virtual std::string surprise() { return "there's no game here to surprise you with"; }
    virtual SurpriseState surprised() { return {}; }
    // One more such line every so many seconds, on top of those before, until 0 stops it (#113); and the last
    // one, or all of them, back to the game's own code. Error or empty.
    virtual std::string rot(int /*seconds*/) { return "there's no game here"; }
    virtual std::string mendRot(bool /*all*/) { return "there's nothing to mend"; }
    // Tries one change after another unseen, from now on, and keeps those that look unlike all the others: a new
    // gallery, or more for the one there is; stopped after a page of them (#117). Error or empty.
    virtual std::string whatIf(bool /*more*/) { return "there's no game here"; }
    // Only what happens to that one of the characters found (#131), or anything again; the pictures go. Then whatIf(false).
    virtual std::string whatIfAbout(std::optional<size_t> /*who*/) { return "there's no game here"; }
    virtual void stopWhatIf() {}
    virtual WhatIfState whatIfs() { return {}; }
    // That picture's change goes into the game and the recipe, and a new gallery begins on top of it; or the last one goes out again.
    virtual std::string pickWhatIf(size_t /*i*/) { return "there's no game here"; }
    virtual std::string undoWhatIf() { return "there's nothing to take back"; }
    virtual std::string gameKey() { return {}; } // which game is loaded; empty: none
    virtual std::string justPlayed(const std::filesystem::path & /*file*/, JustPlayed & /*out*/) { return "there's no game here"; }
    // The knobs known for this game, everyone's (#127); one just found, with its picture; your name for one (these places
    // are one knob; empty: none); and out of your list. Errors or empty.
    virtual std::vector<KnobShown> knobs() { return {}; }
    virtual std::string foundKnob(const corrupt::Knob & /*k*/, const std::filesystem::path & /*picture*/) { return {}; }
    virtual std::string nameKnob(const std::vector<uint32_t> & /*at*/, const std::string & /*name*/) { return {}; }
    virtual std::string forgetKnob(const std::vector<uint32_t> & /*at*/) { return {}; }
    // These numbers in the game and the recipe to these values, or out of both where the value is the clean one (#126). Error or empty.
    virtual std::vector<uint8_t> romSoon(uint32_t at, size_t n) { return romNow(at, n); } // with what a paused game still has to do
    virtual std::set<uint32_t> keptChanges() { return {}; }                                // where the recipe has a change
    virtual std::string turnTo(const std::vector<corrupt::Change> & /*changes*/) { return "there's no game here"; }
    // Watches one place in work RAM (one or two bytes) while the game runs, in place of the last one (#112). Error or empty.
    virtual std::string watchWrites(uint32_t /*first*/, uint32_t /*last*/) { return "it can't be watched here"; }
    virtual void stopWatchingWrites() {}
    virtual WritesState writes() { return {}; }
    // The function a line is in, or the stretch of code around it when nobody calls it (the main program).
    virtual std::optional<FunctionRow> functionAt(uint32_t /*at*/) { return std::nullopt; }
    virtual ~FunctionSource() = default;
};
