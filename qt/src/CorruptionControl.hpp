#pragma once
#include "corrupt/cause.h"
#include "corrupt/trigger_script.h"
#include "corrupt/buttons.h"
#include "corrupt/code_map.h"
#include "corrupt/engine.h"
#include "corrupt/library.h"
#include "corrupt/policy.h"
#include "corrupt/recipe_json.h"
#include "corrupt/save_backup.h"
#include "corrupt/sound_chip.h"
#include "corrupt/sound_orders.h"
#include "corrupt/cast_hold.h"
#include "corrupt/cast_rules.h"
#include "corrupt/effect_probe.h"
#include "corrupt/picture.h"
#include "corrupt/steer_probe.h"
#include "corrupt/value_search.h"

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// What the corruption panel and the Workshop (#63) see of the session, and what they can do
// to it. The app's SessionControl forwards to CorruptionSession; the widget tests use a fake.
// The recipe's script as it runs (UX-41).
struct ScriptLook
{
    std::string text;
    std::vector<std::pair<std::string, int32_t>> variables;
    struct Own
    {
        std::string name;
        bool on = false;
        uint32_t times = 0; // how often it turned true this run
    };
    std::vector<Own> triggers;
};

struct PanelStatus
{
    std::vector<corrupt::ButtonSlot> buttons; // the recipe's buttons 1-9, named (#63)
    bool game_loaded = false;
    corrupt::GameId game;
    corrupt::EngineStatus engine;
    bool has_recipe = false;
    std::vector<corrupt::Rule> rules;
    std::vector<std::string> missing_triggers; // those the recipe names and the game doesn't have (UX-26)
    std::string notes;
    uint64_t recipe_generation = 0; // bumps whenever a recipe is loaded
    uint64_t rules_generation = 0;  // bumps on every rule edit too
    uint64_t library_generation = 0; // bumps when the game's recipes change on disk (a shared library, #62)
    double intensity = 1.0;          // the recipe's (Chaos)
    bool starting = false;           // a start waits for the next frame (the game is paused)
    bool has_moment = false;         // the recipe has a saved moment on disk
    bool moment_pending = false;     // the next start jumps to that moment
    bool new_moment = false;         // the current run began somewhere Save hasn't written yet
    bool saved_moments = true;
    std::filesystem::path recipe_path; // the file it came from; empty for a new recipe
    bool edited = false;               // differs from that file (rules, seed, name...)
    bool untitled = false;             // made here, never saved: a game starts with one (#74)
    bool blank = false;                // untitled with nothing in it: as good as no recipe
    std::array<size_t, corrupt::kTargetCount> sizes{}; // the loaded game's memory sizes
    std::string message;             // last notable event, for the panel: a few words
    std::string message_detail;      // the same in full (on hover), or empty
    std::string rom_name;            // the game's file name without its extension ("Pocky & Rocky (USA)")
    std::filesystem::path rom_file;  // the game's file, for the explorer (#45)
    bool paused = false;             // the emulation is paused (the app's, not the session's)

    bool rom_at_start = false;       // the recipe changes the ROM as it starts (UX-34)...
    bool new_seed = false;           // every start rolls another seed (UX-42)
    bool reset_at_start = true;      // ...and resets the game then, to boot from it
    std::vector<std::string> script_triggers; // the triggers its script makes (UX-41)
    bool script = false;                      // it has one
    std::vector<corrupt::MapInput> reset_on; // what puts everything back while corrupting (UX-40)

    // Crash guard.
    corrupt::PolicyKind policy = corrupt::PolicyKind::Reroll;
    bool policy_overridden = false;
    bool detection_enabled = true;
    bool test_first_enabled = true;
    double test_first_seconds = corrupt::kTestFirstSeconds; // how far ahead the recipe tests ROM changes; 0: it turns testing off (#76)
    unsigned crashes = 0;
    std::string last_crash;
    std::vector<unsigned> rule_crashes;
    size_t hot_blocks = 0; // crash map: 16-byte blocks rules with avoid_hot stay out of

    bool can_go_back = false; // a run started (its moment is there to go back to), or the ROM changed
    bool back_to_normal = false; // Back to normal was the last thing done (nothing has run since)
    bool normal_here = false;    // ...the kind that stayed where the game was (#70)
    size_t rom_size = 0;
    size_t rom_changed = 0; // ROM bytes that differ from the clean ROM
    size_t rom_used = 0;    // ...of which the game has run or read since they changed
    size_t functions = 0;     // the call graph's functions (#26)
    size_t functions_off = 0; // of them, switched off now (#34)
    size_t functions_guarded = 0; // in play, their bodies guarded (#58)
    size_t guarded_bytes = 0;
    size_t survivors = 0;   // ...of which proved themselves (see survivors())
    unsigned instant_reverts = 0; // changed bytes caught sending the CPU astray, fixed at once (#51)
    unsigned tested_first = 0;    // live ROM firings played ahead before they landed (#52)
    unsigned tested_rerolled = 0; // ...that crashed and rolled again
    unsigned tested_skipped = 0;  // ...whose every pick crashed: skipped
    size_t held_first = 0;        // firings held back now, until their test is over
    bool instant_revert = true;   // the recipe lets it
    bool instant_enabled = true;  // and the panel's switch does (#63)
    std::vector<corrupt::KeptItem> kept; // what the recipe keeps besides its rules (#63)
    size_t pins = 0;        // ROM changes the recipe keeps
    size_t patched = 0;     // painted bytes kept in the recipe
    size_t sound_set = 0;   // ...and sound settings (#93)
    corrupt::CodeCoverage code; // the code map (everyone's), updated every few seconds
    size_t jump_tables = 0;     // jump tables found (everyone's), updated with it
    size_t jump_swappable = 0;  // ...of which have another entry to swap with
    size_t script_engines = 0;  // script engines found (everyone's, #43)
    size_t script_commands = 0; // ...their commands
    size_t script_usable = 0;   // ...of which have a known length and don't branch
    size_t script_places = 0;   // places a script change may touch
    std::vector<std::pair<uint32_t, std::string>> script_choices; // each engine's site and its name, for the rule editor
    corrupt::WordsKnown words;  // the game's own text (#133)
    size_t state_variables = 0; // state variables found (everyone's, #28)
    size_t state_places = 0;    // places in work RAM that are one
    std::vector<std::pair<uint32_t, std::string>> state_choices; // each jump they pick for, and its name (#33)

    // Kept moments (#47).
    double keep_seconds = 0;  // how far back Keep reaches now
    double left_seconds = 0;  // what the last jump left behind and can still be kept (#125); 0: nothing
    std::string left_why;     // ...the jump: "you went back to normal"
    std::string left_recipe;  // ...and the recipe that ran, if any
    bool keep_pending = false; // asked for, waiting for the game to run
    uint64_t keeps = 0;        // moments kept this session
    std::string keep_news;     // what the last Keep did, in full
    bool keep_exact = false;   // ...and whether it plays back exactly
    bool moment_playing = false;
    uint64_t takeovers = 0; // how often somebody took one over with the pad
    uint64_t moments_over = 0;   // how many played to their end...
    uint64_t moments_failed = 0; // ...and how many didn't start, as their state didn't load
    double moment_at = 0, moment_seconds = 0; // played so far, of
    std::string moment_name;

    // Find a value (#89): a search is on, and how many places are left in it.
    bool finding = false;
    size_t find_left = 0;
};

// Find a value (#89), as the Find page shows it: where the search stands and the first
// places left, each with what it held at the last answer and what it holds now.
struct FindState
{
    bool started = false;
    int width = 1;      // bytes per value: 1 or 2; 0 (ValueSearch::kBit): a search for one bit (#90)
    size_t left = 0;    // places still in
    size_t answers = 0; // answers given
    std::string last;   // the last answer in words ("went up"), or empty
    std::vector<corrupt::ValueHit> hits;
    bool steering = false;  // the d-pad is being tried, unseen (#103)
    std::string steer_news; // what came of it, until the next answer
    bool steer_failed = false;
};

// Who is on the screen (#104), as the Characters page shows it.
struct CastLook
{
    bool you = false;
    int sprites = 0;
    corrupt::Picture picture; // cut out of the screen as it was; may be empty
    std::vector<corrupt::Mover> x, y;
};
struct CastState
{
    bool looking = false;
    double done = 0; // 0 to 1
    unsigned looks = 0; // how many times it has looked: the list is another one
    std::string news;
    std::vector<CastLook> cast;
};

// The screen as it is, and where on it each of them stands (#129). In the screen's pixels, 256 across.
struct CastScene
{
    corrupt::Picture screen;
    std::vector<corrupt::CastSpot> spots; // as many as the cast
};

// What was tried, unseen, and looks unlike the others (#130, #132).
struct FindPicture
{
    std::string caption, words;
    std::shared_ptr<const corrupt::FunctionEffect> effect;
};
struct FindsState
{
    bool looking = false;
    size_t tried = 0;
    int gallery = 0;  // counts looks: another one, and `found` started again
    std::string news; // why it stopped, when something is to be said
    std::vector<std::shared_ptr<const FindPicture>> found;
    size_t in = 0; // how many of the picked can be taken back
    std::optional<int> off; // how far off the last single sum picked is now (#141)
};

// One of the game's memory triggers and what it reads now (UX-25).
// Which chip's settings are tried, for pictures to pick from.
enum class Lens
{
    Drawn, // everything drawn as something else (#137)
    Worn,  // what the processor gets wrong (#138)
    OneSum, // a single place where it does (#140)
};

struct TriggerLook
{
    std::string name;
    corrupt::MemoryTrigger trigger;
    std::optional<uint32_t> reads; // nothing: its place isn't in this game's memory
    bool on = false;
};

// The sound chip's settings (#93), as the Sound page shows them.
struct SoundState
{
    bool game_loaded = false;
    bool muted = false;                    // the app's own sound is off
    corrupt::SoundBytes now{};             // the settings as they are, whoever set them
    std::array<bool, corrupt::kSoundBytes> kept{}; // the recipe starts with this one
    std::array<bool, corrupt::kSoundBytes> ruled{}; // a rule that's on writes to this one
    corrupt::SoundNow playing;             // each voice; the loudest it was since the last look
    int instruments = 0;                   // how many the game has loaded
    bool can_undo = false;                 // the last thing painted was one of these
    std::vector<corrupt::SoundOrder> orders; // the sounds the game has asked for since it was loaded (#136)
    std::vector<corrupt::SoundSwap> swaps;   // which play for which now
    std::vector<corrupt::SoundSwap> recipe_swaps; // those the recipe keeps
};

class ViewersControl; // crowd/ViewersControl.hpp

// Remote control from a browser (#53), as the Sharing page shows it.
struct RemoteState
{
    bool enabled = false;
    std::string status;  // "Off. Nobody can control this from a browser."
    std::string address; // the public address typed in, if any
};

class CorruptionControl
{
  public:
    virtual ~CorruptionControl() = default;
    virtual PanelStatus status() = 0;

    // Playing.
    virtual void setActive(bool on) = 0;
    virtual void backToNormal() = 0;
    virtual void normalHere() = 0; // corruption off and the ROM clean, the game playing on from where it is (#70)
    // Back to normal while corrupting (UX-33): one rule's changes, or everything as normalHere does.
    virtual void resetRule(size_t index) = 0;
    virtual void resetAndContinue() = 0;
    // The inputs that do that by themselves (UX-40), the recipe's. Live. Empty when it worked.
    virtual std::string setResetInputs(const std::vector<corrupt::MapInput> &) { return "No game loaded"; }
    virtual uint64_t reroll() = 0; // the new seed
    virtual void setSeed(uint64_t seed) = 0;
    virtual void setNewSeed(bool on) = 0;
    virtual void pressButton(int key) = 0;
    virtual void setRuleEnabled(size_t index, bool on) = 0;
    virtual void setRuleIntensity(size_t index, double intensity) = 0;
    // A rule's strength map (UX-19): live, no restart. Empty when it worked, else why not.
    virtual std::string setStrengthMap(size_t index, const std::vector<corrupt::StrengthMapEntry> &map, int reset) = 0; // reset: UX-23, -1 none
    virtual void setIntensity(double intensity) = 0;
    virtual void markCrash() = 0;
    virtual void markSoftLock() = 0; // it still draws but answers to nothing: back the way markCrash goes (UX-9)

    // The recipe. Errors come back as text, empty when it worked.
    virtual std::vector<corrupt::RecipeEntry> recipes() = 0; // the game's, from the library
    virtual std::vector<std::string> loadRecipe(const corrupt::Recipe &recipe, const std::filesystem::path &path) = 0;
    virtual void newRecipe(const std::string &name) = 0;
    virtual corrupt::SaveResult save() = 0;
    virtual corrupt::SaveResult saveAs(const std::string &name, const std::string &notes) = 0;
    virtual std::string shareRecipe(const std::filesystem::path &path) = 0;
    // `triggers`: what became of those it brought (UX-26).
    virtual std::string importRecipe(const std::filesystem::path &path, std::string &name, corrupt::TriggerImport &triggers) = 0;
    virtual void setSavedMoments(bool on) = 0;
    virtual corrupt::Regions regions() = 0;
    virtual std::vector<uint8_t> ramKinds() { return {}; } // each byte's RamKind (#96); empty: not known yet
    virtual std::vector<uint8_t> ramShowing() { return {}; } // as MemorySource's (#114)
    virtual std::vector<corrupt::RecipeArea> areas() { return {}; } // the recipe's own (UX-14), for a rule's Where
    virtual std::string addRule(const corrupt::Rule &rule) = 0;
    virtual std::string replaceRule(size_t index, const corrupt::Rule &rule) = 0;
    virtual std::string removeRule(size_t index) = 0;
    virtual std::string removeKept(const corrupt::KeptItem &item) = 0;

    // The recipe's (UX-34): whether a start that changes the ROM resets the game. From the next start.
    virtual void setResetAtStart(bool on) = 0;

    // Safety.
    virtual void setDetectionEnabled(bool on) = 0;
    virtual void setTestFirstEnabled(bool on) = 0;
    virtual void setTestFirstSeconds(double seconds) = 0; // the recipe's: how far ahead; 0 turns it off
    virtual void setInstantEnabled(bool on) = 0;
    virtual void setPolicyOverride(std::optional<corrupt::PolicyKind> policy) = 0;
    virtual std::filesystem::path backupDir() = 0;
    virtual std::vector<corrupt::BackupInfo> backups() = 0;
    virtual std::string restoreBackup(const std::filesystem::path &path) = 0; // and restarts the game

    // The ROM.
    virtual void restoreCleanRom() = 0;
    virtual void clearPatches() = 0;
    virtual std::string exportRom(const std::filesystem::path &path) = 0;
    virtual std::string exportPatch(const std::filesystem::path & /*path*/) { return {}; } // only what differs (#134)

    // The library.
    virtual std::filesystem::path libraryRoot() = 0;
    virtual void setLibraryRoot(const std::filesystem::path &root) = 0;
    virtual std::filesystem::path gameFolder() = 0; // empty without a game
    virtual std::vector<corrupt::Library::Player> players() = 0;
    virtual std::vector<std::string> conflicts() = 0;
    virtual std::string me() = 0; // this player's name in the library

    // Kept moments (#47): Keep saves the last 10-20 s to the library (status().keep_news says
    // how it went); Play plays one back, and any button takes over. Errors or empty.
    virtual void keepMoment() = 0;
    virtual void keepLeft() = 0; // the seconds before the last Back to Normal, load or rewind (#125)
    virtual std::vector<corrupt::MomentInfo> moments() = 0; // this game's, newest first
    virtual std::string playMoment(const std::filesystem::path &path) = 0;
    virtual void stopMoment() = 0;
    // From a file a friend sent: a moment, or a GIF of one with the moment inside (#120). It goes into the library; `path`: where.
    virtual corrupt::SaveResult importMoment(const std::filesystem::path &file) = 0;
    // Error or empty; `now`: where its file is from now on.
    virtual std::string renameMoment(const std::filesystem::path &path, const std::string &name, std::filesystem::path &now) = 0;
    virtual std::string deleteMoment(const std::filesystem::path &path) = 0;

    // Explorations (#45, #46): what snes9x-explore found from a kept moment, everyone's, newest
    // first. Keep as recipe saves a candidate's recipe with its moment's start as the saved
    // moment, so Corrupt starts it from the same place.
    virtual std::vector<corrupt::Library::ExplorationEntry> explorations() = 0;
    virtual corrupt::SaveResult keepExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                             const std::string &moment) = 0;
    // What did that? (#98): the recipe of an answer (CauseRunner's folder), with its moment's start.
    // A kept moment as a recipe that starts there and changes the same places at the same times (#124).
    virtual corrupt::SaveResult keepMomentAsRecipe(const std::filesystem::path &path) = 0;
    virtual corrupt::SaveResult keepCause(const std::filesystem::path &dir, const corrupt::CauseAnswer &a) = 0;
    virtual std::string deleteExploration(const std::filesystem::path &dir) = 0;
    // People's ratings (#83): rates a candidate as this person, or takes the rating back
    // (good empty). Error or empty. `rater()`: this person's name as their ratings file has it.
    virtual std::string rateExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                     std::optional<bool> good) = 0;
    virtual std::string rater() = 0;

    // Find a value (#89): a search of work RAM for where the game keeps a number. Start
    // remembers every byte; an answer keeps the places whose value did that since the last
    // one (Is with no search on starts one, `width` bytes a value). Errors or empty.
    virtual FindState findState(size_t /*max_hits*/ = 200) { return {}; }
    virtual std::string findStart(int /*width*/) { return "No game loaded"; }
    virtual std::string findAnswer(corrupt::ValueTest, uint32_t /*number*/, int /*width*/) { return "No game loaded"; }
    // Keeps the places that move with the d-pad (#103): the buttons are held for a moment ahead,
    // unseen, and everything is put back. The answer comes with findState, soon after.
    virtual std::string findSteered(corrupt::SteerAxis, int /*width*/) { return "No game loaded"; }
    // Who is on the screen and where the game keeps them (#104). Looking goes on for a second or
    // two while the game plays; castState says how far it is. castDo adds the rules that make
    // one of them do something, and says which: errors or empty.
    virtual CastState castState() { return {}; }
    virtual std::string castLook() { return "No game loaded"; }
    virtual std::string castDo(size_t /*who*/, corrupt::CastDo) { return "No game loaded"; }
    // Taking one in hand (#129): the scene to pick from; held from here on; so many pixels from where it was taken; let go,
    // in a movement of so many pixels a frame.
    virtual CastScene castScene() { return {}; }
    virtual std::string castGrab(size_t /*who*/) { return "No game loaded"; }
    virtual void castDrag(double /*dx*/, double /*dy*/) {}
    virtual void castDrop(double /*vx*/, double /*vy*/) {}
    // What else could it be (#130)? Looks between frames, on with the pictures so far when `more`; one that was found goes
    // into the game, once or, with `keep`, by a rule that holds it there; the last one taken back.
    virtual std::string castSelves(size_t /*who*/, bool /*more*/) { return "No game loaded"; }
    virtual void stopSelves() {}
    virtual FindsState selves() { return {}; }
    virtual std::string castBecome(size_t /*i*/, bool /*keep*/) { return "No game loaded"; }
    // A kept moment mixed into the running game (#132): pictures of pieces of its work RAM put in here; one goes in, the last comes out.
    virtual std::string mixMoment(const std::filesystem::path & /*path*/, bool /*more*/) { return "No game loaded"; }
    virtual void stopMix() {}
    virtual FindsState mixes() { return {}; }
    virtual std::string mixIn(size_t /*i*/) { return "No game loaded"; }
    virtual std::string mixOut() { return "There's nothing to take back"; }
    // Everything drawn as something else (#137): pictures of the game with its pictures read from other places; one goes into the recipe.
    // Or with a processor that gets things wrong (#138).
    virtual std::string findLooks(Lens /*lens*/, bool /*more*/) { return "No game loaded"; }
    virtual void stopLooks(Lens /*lens*/) {}
    virtual FindsState looks(Lens /*lens*/) { return {}; }
    virtual std::string lookLike(Lens /*lens*/, size_t /*i*/) { return "No game loaded"; }
    virtual std::string turnSum(int /*off*/, bool /*done*/) { return "No game loaded"; } // the last single sum picked, that far off (#141); done: let go of
    virtual std::string lookBack(Lens /*lens*/) { return "There's nothing to take back"; }
    virtual std::string castWasBefore() { return "There's nothing to take back"; }
    virtual bool findUndo() { return false; } // the last answer taken back
    virtual void findStop() {}
    // Writes a value to a place once, to check it is the right one. Nothing is kept. `bit`: of
    // a search for one bit (0..7, the value 0 or 1; the byte's other bits stay), else -1.
    virtual std::string findSet(uint32_t /*offset*/, int /*bit*/, uint32_t /*value*/) { return "No game loaded"; }
    // Keeps a place as a named area of the game (its regions), as long as the search's values;
    // a bit as its byte with only that bit.
    virtual std::string findName(const std::string & /*name*/, uint32_t /*offset*/, int /*bit*/) { return "No game loaded"; }
    // Keeps a condition on a place as a memory trigger of the game (#90, its triggers.json):
    // the place as the search has it, true while its value is `test` `value`.
    virtual std::string findMakeTrigger(const std::string & /*name*/, uint32_t /*offset*/, int /*bit*/,
                                        corrupt::TriggerTest /*test*/, uint32_t /*value*/)
    {
        return "No game loaded";
    }
    // The game's memory triggers (#90), for a rule's When. Read from the library again.
    virtual corrupt::MemoryTriggers triggers() { return {}; }
    // The recipe's script (UX-41): its text, and what its variables and triggers are right now.
    // Asked ten times a second while its page shows.
    virtual ScriptLook lookAtScript() { return {}; }
    // A script with a mistake isn't taken: what's wrong; the one there was goes on.
    virtual std::optional<corrupt::ScriptError> setScript(const std::string & /*text*/)
    {
        return corrupt::ScriptError{ 0, "No game loaded" };
    }
    // The Triggers page (UX-25). What each of those reads right now, without reading the
    // library again: asked ten times a second.
    virtual std::vector<TriggerLook> lookAtTriggers() { return {}; }
    virtual std::optional<uint32_t> triggerReads(const corrupt::MemoryTrigger &) { return std::nullopt; } // one not kept yet
    // Keeps a trigger: a new one (`was` empty), or `was` changed, its name too; the recipes
    // that name it follow. Error or empty.
    virtual std::string saveTrigger(const std::string & /*was*/, const std::string & /*name*/, const corrupt::MemoryTrigger &)
    {
        return "No game loaded";
    }
    virtual std::string deleteTrigger(const std::string & /*name*/) { return "No game loaded"; } // recipes keep naming it
    virtual std::vector<std::string> triggerUsers(const std::string & /*name*/) { return {}; } // recipes, the running one too

    // The sound chip's settings (#93). One is heard at once and kept in the recipe, 0 (as the
    // game set it) takes it out again. `done` ends a change (a slider let go): one Undo each.
    virtual SoundState sound() { return {}; }
    virtual std::string setSound(uint32_t /*offset*/, uint8_t /*value*/, bool /*done*/) { return "No game loaded"; }
    virtual std::string setSoundSwaps(std::vector<corrupt::SoundSwap>) { return {}; } // these and no others, kept in the recipe (#136)
    virtual std::string mixSounds() { return {}; } // each sound known so far plays for another
    virtual void soundBack() {} // every setting to 0, and out of the recipe; one Undo
    virtual void soundUndo() {}

    // Viewers (#54): its own small interface; null where there are none.
    virtual ViewersControl *viewers() { return nullptr; }

    // Remote control.
    virtual RemoteState remote() = 0;
    virtual std::string setRemote(bool on) = 0;
    virtual void setRemoteAddress(const std::string &address) = 0;
    virtual std::string remoteLink() = 0;
    virtual void newRemoteKey() = 0;
};
