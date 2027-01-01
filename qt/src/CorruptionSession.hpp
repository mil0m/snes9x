#pragma once
#include "CorruptionControl.hpp"
#include "BytesState.hpp"
#include "FrameGate.hpp"
#include "corrupt/looks.h"
#include "corrupt/button_probe.h"
#include "corrupt/core_access.h"
#include "corrupt/core_memory.h"
#include "corrupt/crash_guard.h"
#include "corrupt/crash_map_keeper.h"
#include "corrupt/engine.h"
#include "corrupt/function_audition.h"
#include "corrupt/library.h"
#include "corrupt/live_reset.h"
#include "corrupt/memory_watch.h"
#include "corrupt/moment_mix.h"
#include "corrupt/selves.h"
#include "corrupt/moment.h"
#include "corrupt/paint_history.h"
#include "corrupt/paint_store.h"
#include "corrupt/paint_watch.h"
#include "corrupt/rule_trial.h"
#include "corrupt/recipe_areas.h"
#include "corrupt/rom_keeper.h"
#include "corrupt/instant_revert.h"
#include "corrupt/spread_test.h"
#include "corrupt/test_ahead.h"
#include "corrupt/cast_probe.h"
#include "corrupt/effect_probe.h"
#include "corrupt/byte_effects.h"
#include "corrupt/line_mix.h"
#include "corrupt/rot.h"
#include "corrupt/line_tries.h"
#include "corrupt/steer_probe.h"
#include "corrupt/value_search.h"
#include "corrupt/rom_blame.h"
#include "corrupt/rom_heat.h"
#include "corrupt/survivors.h"
#include "FunctionSource.hpp"
#include "corrupt/share.h"
#include "corrupt/run_control.h"
#include "corrupt/save_backup.h"

#include <future>
#include <filesystem>
#include <functional>
#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <optional>
#include <string>
#include <vector>

// Glue between the corruption engine and the running game: owns the engine,
// installs the per-frame hook, guards against crashes (rolling back between
// frames), and keeps automatic save-RAM backups.
//
// Thread-safety: the frame hook runs on the emulation thread; the panel calls
// in from the UI thread. Every public method takes the mutex, which is
// uncontended on almost every frame.
class CorruptionSession
{
  public:
    static CorruptionSession &get();

    using Status = PanelStatus;

    // The first place of the busiest script engine found (#43), for the UI tour; none if none.
    std::optional<uint32_t> firstScriptPlace();
    // The first place of the busiest state variable (#28), for the same.
    std::optional<uint32_t> firstStatePlace();

    // Called by Snes9xController around ROM loading (emulation thread suspended).
    void gameLoaded();
    void gameClosing();
    // The front end loaded a save state: checkpoints from before belong to another timeline.
    void stateLoaded();
    // The front end moved the game elsewhere some other way (a reset, a rewind): a kept
    // moment can't reach back past it.
    void timeJumped(const std::string &why, bool reset = false); // reset: the game started over

    // Kept moments (#47). beforeFrame() runs right before each frame (emulation thread): the
    // recorder notes the pads and takes its keyframes, and a moment playing back sets its
    // pads and writes. Keep saves the last 10-20 s to the library, checked; it happens between
    // frames, or at once while paused.
    void beforeFrame();
    // Held by the emulation thread from beforeFrame() to betweenFrames(); what writes to the
    // running game from the UI thread waits for the frame to end.
    FrameGate gate;
    void keepMoment();
    void keepLeft(); // #125
    std::vector<corrupt::MomentInfo> moments(); // this game's, everyone's, newest first
    std::string playMoment(const std::filesystem::path &path); // error or empty; starts between frames
    void stopMoment();
    corrupt::SaveResult importMoment(const std::filesystem::path &file); // a moment, or a GIF with one inside (#120)
    std::string renameMoment(const std::filesystem::path &path, const std::string &name, std::filesystem::path &now);
    std::string deleteMoment(const std::filesystem::path &path);
    std::vector<corrupt::Library::ExplorationEntry> explorations(); // #45, this game's, newest first
    corrupt::SaveResult keepExplored(const std::filesystem::path &dir, const corrupt::Candidate &c, const std::string &moment);
    corrupt::SaveResult keepMomentAsRecipe(const std::filesystem::path &path); // #124
    corrupt::SaveResult keepCause(const std::filesystem::path &dir, const corrupt::CauseAnswer &a); // #98
    std::string deleteExploration(const std::filesystem::path &dir);
    std::string rateExplored(const std::filesystem::path &dir, const corrupt::Candidate &c, std::optional<bool> good); // #83
    std::string rater();

    void setLibraryRoot(const std::filesystem::path &root);
    std::filesystem::path libraryRoot();
    corrupt::Library library();

    // Engine control. loadRecipe validates against the loaded game and returns the problems, if any.
    std::vector<std::string> loadRecipe(const corrupt::Recipe &recipe, const std::filesystem::path &path = {});
    void newRecipe(const std::string &name); // an empty recipe for the loaded game; empty name: Untitled (#74)
    void setActive(bool active);
    bool toggleActive(); // returns the new state
    // Back to normal: corruption off, the clean ROM back, and the game back at the moment the
    // run started, so what it did to RAM is gone too. Happens between frames.
    // stay_here (#70): the same, but the game plays on from where it is; what the rules did to
    // RAM stays until the game writes over it.
    void backToNormal(bool stay_here = false);
    // The same as staying here, but the corruption goes on from normal (UX-33). One rule's
    // changes, where they can be put back safely (corrupt::revert_suits), or all of them.
    void resetRule(size_t index);
    void resetAndContinue();
    uint64_t reroll();   // returns the new seed
    void setSeed(uint64_t seed); // and keeps to it: no new one every start
    void setNewSeed(bool on);    // the recipe's, from the next start (UX-42)
    void pressHotkey(int n);
    void setRuleEnabled(size_t index, bool enabled);
    void setRuleIntensity(size_t index, double intensity);
    std::string setResetInputs(const std::vector<corrupt::MapInput> &inputs); // UX-40
    std::string setStrengthMap(size_t index, const std::vector<corrupt::StrengthMapEntry> &map, int reset); // UX-19, UX-23
    // The front end's inputs, down and up (any thread): strength maps' keys (UX-19).
    void setKeyHeld(const std::string &key, bool down);
    void setIntensity(double intensity);  // the whole recipe
    double stepIntensity(double delta);   // returns the new value
    corrupt::SaveResult saveRecipeAs(const std::string &name, const std::string &notes);
    corrupt::SaveResult save(); // over the file the recipe came from
    // Sharing: one .s9xrecipe file with the recipe, its pins and its start moment. Importing
    // saves it in this game's recipes (under a free name) and loads it. Error or empty.
    std::string shareRecipe(const std::filesystem::path &path);
    std::string importRecipe(const std::filesystem::path &path, std::string &name, corrupt::TriggerImport &triggers);

    // Live rule edits; the run goes on. Each returns an error, or empty when applied.
    std::string replaceRule(size_t index, const corrupt::Rule &rule);
    std::string addRule(const corrupt::Rule &rule);
    std::string removeRule(size_t index);

    // Crash guard. betweenFrames() runs after every emulated frame (emulation thread).
    void betweenFrames();
    void markCrash();
    void markSoftLock(); // the same way back as markCrash, said as a soft lock (UX-9)
    void setPolicyOverride(std::optional<corrupt::PolicyKind> policy); // nullopt: the recipe's choice
    void setDetectionEnabled(bool enabled);
    void setResetAtStart(bool on); // the recipe's, saved with it; from the next start (UX-34)
    void setTestFirstSeconds(double seconds); // the recipe's, saved with it
    void setTestFirstEnabled(bool enabled); // #52 for every recipe; a recipe's own "test_first" sets how far
    void setInstantEnabled(bool enabled);   // #51 for every recipe; a recipe's "instant_revert": false still turns it off
    // Takes something the recipe keeps (a switch, change, protect, the pins or the paint) out of it.
    std::string removeKept(const corrupt::KeptItem &item);
    static std::string playerName(); // whose files are ours in the library

    // Saved moments: Save writes the moment the current run started next to the recipe,
    // and loading a recipe that has one jumps back to it when the run starts.
    void setSavedMoments(bool on);

    // Memory viewer: watch one target between frames while the viewer is open.
    void watchMemory(corrupt::Target target);
    void stopWatching();
    void clearHits();
    corrupt::MemorySnapshot memorySnapshot();
    std::vector<corrupt::CopyRun> findCopies(corrupt::Target of); // copies of `of` in WRAM
    std::vector<corrupt::MapArea> memoryMap(corrupt::Target target); // fixed layout plus what the game uses now
    std::vector<uint8_t> palette();                                  // CGRAM as it is now, for the tile view

    // Named regions of the loaded game (its regions.json). Each returns an error or empty.
    corrupt::Regions regions();
    std::string saveRegion(const std::string &name, const corrupt::Region &where);
    std::string renameRegion(const std::string &from, const std::string &to); // recipes and the running one follow
    std::string deleteRegion(const std::string &name);                        // they keep the range, unnamed
    std::vector<std::string> regionUsers(const std::string &name);

    // Areas (the areas plan, UX-12 to UX-15): the places the recipe names, with the rules on
    // them and the paint inside them. Each change returns an error or empty; none restarts
    // the run.
    std::vector<corrupt::AreaRow> areaRows(corrupt::Target target); // the Memory page's Areas list
    std::string freeAreaName();                                     // "Area 3": not taken yet
    std::string saveArea(const corrupt::RecipeArea &area);          // adds it, or moves the one of that name with its rules
    std::string renameArea(const std::string &from, const std::string &to);
    std::string deleteArea(const std::string &name); // its rules keep their place
    // Names the place those rules share: an area of that name, with the rules on it.
    std::string nameRulesPlace(const std::vector<size_t> &rules, const std::string &name);
    std::string keepArea(const std::string &name); // into the game's library, for every recipe; rules follow
    // Reordering (UX-16): rules fire top to bottom. `to` is where it ends up; an area's rules
    // move with it, as one block. No restart.
    std::string moveRule(size_t from, size_t to);
    std::string moveArea(const std::string &name, size_t to);
    // Forgets the paint inside a place. Like clearPatches(): the bytes stay until the next run.
    std::string removePaintIn(const corrupt::Region &where);
    std::string removeLoosePaint(corrupt::Target target); // ...the paint no area holds
    std::vector<corrupt::RecipeArea> recipeAreas();       // every memory's, for the rule editor's Where

    // The ROM. A run always starts from the clean ROM; these act on the current one.
    void restoreCleanRom();
    std::string exportRom(const std::filesystem::path &path); // error or empty; the checksum is fixed
    std::string exportPatch(const std::filesystem::path &path); // the same as a BPS patch (#134)

    // Try, in the rule editor (UX-28): fires the rule once, at once while paused, else between the
    // next two frames. The run doesn't hear of it. Under paint's kind of crash watch; the next try
    // and endTry() put back what it changed. Error or empty; then tryNews() says how it went.
    std::string tryRule(const corrupt::Rule &rule);
    void endTry();
    struct TryNews
    {
        std::string text;
        bool crashed = false;
    };
    TryNews tryNews();

    // Painting (#66). A dab of the brush belongs to the stroke being drawn until endStroke().
    // ROM strokes go into a draft and into the game with applyPaint(), as one batch with a
    // restore point and a ten-second crash watch; other memories are written as they're
    // painted. Painted bytes are kept in the recipe as patches (a new recipe is made if none
    // is loaded). Error or empty.
    std::string paint(corrupt::Target t, const std::vector<uint32_t> &offsets, uint8_t value);
    // A dab of the eraser: the paint on these bytes goes. Drafted for the ROM (Apply gives the
    // clean bytes back); for the others the patch goes and the byte stays.
    std::string erasePaint(corrupt::Target t, const std::vector<uint32_t> &offsets);
    std::vector<uint32_t> paintedOffsets(corrupt::Target t); // the recipe's painted bytes there, for the eraser to aim at
    void endStroke();
    std::string applyPaint(); // at once while paused, else between the next two frames
    bool undoPaint();
    bool redoPaint();
    void goToPaint(size_t count);
    void discardDraft();
    std::vector<corrupt::PaintHistory::Row> paintRows();
    bool canUndoPaint();
    bool canRedoPaint();
    size_t draftSize();
    bool paintWatching(); // a batch is being watched for a crash
    std::string paintNews(); // what happened to the last Apply (watching, crashed, held up), until the next stroke
    // Set by the app: runs it on the emulation thread, between two frames, also when paused.
    std::function<void(std::function<void()>)> on_emulation;
    std::function<bool()> is_paused; // set by the app: the emulation thread is idle
    // A window of a memory as it is now (for the remote page, #53); empty if there's none.
    std::vector<uint8_t> readMemory(corrupt::Target t, uint32_t offset, uint32_t length);

    // The sound chip's settings (#93), for the Sound page: see CorruptionControl.
    SoundState sound();
    std::string setSoundSwaps(std::vector<corrupt::SoundSwap> swaps); // (#136) these and no others, now and in the recipe
    std::string mixSounds(); // every sound known so far plays for another
    std::string setSound(uint32_t offset, uint8_t value, bool done);
    void chipBack(corrupt::Target chip); // every setting of it to 0, and out of the recipe
    void soundUndo();

    // Find a value (#89): a search of work RAM, narrowed by what the value did. See
    // CorruptionControl. The search is forgotten when the game closes.
    FindState findState(size_t max_hits);
    std::string findStart(int width);
    std::string findAnswer(corrupt::ValueTest test, uint32_t number, int width);
    std::string findSteered(corrupt::SteerAxis axis, int width);
    CastState castState();
    std::string castLook();
    std::string castDo(size_t who, corrupt::CastDo what);
    CastScene castScene();
    std::string castGrab(size_t who);
    void castDrag(double dx, double dy);
    void castDrop(double vx, double vy);
    std::string castSelves(size_t who, bool more);
    void stopSelves();
    FindsState selves();
    std::string mixMoment(const std::filesystem::path &path, bool more); // #132
    void stopMix();
    FindsState mixes();
    std::string mixIn(size_t i);
    std::string mixOut();
    std::string findLooks(Lens lens, bool more); // everything drawn as something else (#137), a worn processor (#138)
    void stopLooks(Lens lens);
    FindsState looks(Lens lens);
    std::string lookLike(Lens lens, size_t i);
    std::string lookBack(Lens lens);
    std::string turnSum(int off, bool done);
    std::string castBecome(size_t i, bool keep);
    std::string castWasBefore();
    bool findUndo();
    void findStop();
    std::string findSet(uint32_t offset, int bit, uint32_t value);
    std::string findName(const std::string &name, uint32_t offset, int bit);
    std::string findMakeTrigger(const std::string &name, uint32_t offset, int bit, corrupt::TriggerTest test, uint32_t value);
    // The game's memory triggers (#90), read from the library again (someone may have added one).
    corrupt::MemoryTriggers triggers();
    // The Triggers page (UX-25), as CorruptionControl has them.
    ScriptLook lookAtScript(); // UX-41
    std::optional<corrupt::ScriptError> setScript(const std::string &text);
    std::vector<TriggerLook> lookAtTriggers();
    std::optional<uint32_t> triggerReads(const corrupt::MemoryTrigger &trigger);
    std::string saveTrigger(const std::string &was, const std::string &name, const corrupt::MemoryTrigger &trigger);
    std::string deleteTrigger(const std::string &name);
    std::vector<std::string> triggerUsers(const std::string &name);
    void remoteNote(const std::string &text); // the status line says what a remote did
    std::string setBytes(corrupt::Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes); // a stroke, a value each
    // The remote page's paint: a whole stroke, and for the ROM applied at once (with the watch).
    std::string setBytesNow(corrupt::Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes);
    void clearPatches(); // forgets them; the bytes stay until the next run starts

    // Survivors: changed ROM bytes the game used often with no crash after. Pinning keeps a
    // byte at its value now, in the recipe: applied as every run starts, never undone by
    // the crash guard. Error or empty.
    std::vector<corrupt::Survivor> survivors();
    std::vector<corrupt::Pin> pins();
    std::string pin(const std::vector<uint32_t> &offsets, const std::string &note);
    void unpin(const std::vector<uint32_t> &offsets);

    // Kill switches (#34): the functions the call graph knows, everyone's, busiest now
    // first, with whether each is off and the recipe's switch for it. A flip happens at the
    // next frame while corruption is on. Errors or empty.
    std::vector<FunctionRow> functions();
    bool corruptionOn();
    std::string flipFunction(uint32_t entry);
    // What the game does with each byte of work RAM (#96), a RamKind each; empty until it's known.
    std::vector<uint8_t> ramKinds();
    // What changing bytes of work RAM does (#114), as MemorySource says.
    std::vector<uint8_t> ramShowing();
    std::string findBytes(uint32_t first, uint32_t last);
    void stopFindingBytes();
    std::string tryBytes(uint32_t first, uint32_t last);
    BytesState bytesFound();
    // Function audition (#95): that function is off until another is asked for, or none. Only what
    // was on is turned off, and only that is put back. Error or empty.
    std::string holdFunctionOff(std::optional<uint32_t> entry);
    std::string keepSwitch(uint32_t entry, int hotkey, bool start_off, const std::string &note, uint32_t every = 0,
                           uint32_t for_frames = 0, const corrupt::Gate &gate = {});
    void forgetSwitch(uint32_t entry);
    std::string findEffects(); // what each function does (#106)
    EffectsState effects();
    std::string tryEach(std::vector<corrupt::FunctionToTry> patches); // what each line does (#108)
    TriesState triedEach();
    void stopTrying();
    std::string surprise(); // a few lines changed that do something (#109)
    SurpriseState surprised();
    std::string whatIf(bool more); // what could happen here (#117)
    std::string whatIfAbout(std::optional<size_t> who); // or to one of the characters (#131)
    void stopWhatIf();
    WhatIfState whatIfs();
    std::string pickWhatIf(size_t i);
    std::string gameKey();
    std::string justPlayed(const std::filesystem::path &file, JustPlayed &out); // #126
    std::vector<uint8_t> romSoon(uint32_t at, size_t n);
    std::set<uint32_t> keptChanges();
    std::string turnTo(const std::vector<corrupt::Change> &changes);
    std::vector<KnobShown> knobs(); // #127
    std::string foundKnob(const corrupt::Knob &k, const std::filesystem::path &picture);
    std::string nameKnob(const std::vector<uint32_t> &at, const std::string &name);
    std::string forgetKnob(const std::vector<uint32_t> &at);
    std::string undoWhatIf();
    std::string rot(int seconds); // one more line every so often (#113); 0: stops
    std::string mendRot(bool all);
    // Skipped in `percent` of the frames (#105): its rule's strength; 0 takes the rule out.
    std::string skipFunction(uint32_t entry, int percent);
    // Guards and names (#58, #59). Protect guards a function's body (deep: and what it
    // calls) without changing it; setName writes your name for it to the library.
    std::string protectFunction(uint32_t entry, bool on, bool deep);
    std::string setFunctionName(uint32_t entry, const std::string &name);
    // Change a function (#60): see FunctionSource. Applying needs corruption on, like a flip.
    std::vector<corrupt::ChangeOption> changeOptions(uint32_t entry);
    // Who sets a value (#112): see FunctionSource.
    std::string watchWrites(uint32_t first, uint32_t last);
    void stopWatchingWrites();
    WritesState writes();
    std::optional<FunctionRow> functionAt(uint32_t at);
    std::vector<corrupt::FeedReading> changeFeeds(uint32_t entry); // #77, in changeOptions' order
    // The change that makes the function run `times` times at each call (#97), or why it can't.
    std::optional<corrupt::Change> repeatChange(uint32_t entry, int times, std::string &why);
    int runsNow(uint32_t entry); // at each call: 1, or what a repeat change that's on makes it
    std::vector<corrupt::StandIn> standIns(uint32_t entry, uint64_t seed, size_t most, std::string &why); // #116
    std::vector<uint8_t> romBytes(uint32_t at, size_t n, bool clean);
    std::optional<std::vector<uint8_t>> redirectBytes(const corrupt::ChangeOption &o, uint32_t entry);
    std::string applyChange(const corrupt::Change &c, bool on);
    std::string keepChange(const corrupt::Change &c);
    std::string tryChange(const corrupt::Change &c); // #78: queued for between frames
    std::optional<TriedChange> lastTry();
    void forgetChange(uint32_t at);

    // Save backups.
    std::filesystem::path backupDir();
    std::vector<corrupt::BackupInfo> backups();
    std::string restoreBackup(const std::filesystem::path &path); // error or empty; caller resets the game

    Status status();

  private:
    // `tester`: how live ROM changes are tested before they land (get() picks it).
    explicit CorruptionSession(std::unique_ptr<corrupt::ChangeTester> tester) : ahead(std::move(tester)) {}
    void newRecipeLocked(const std::string &name); // empty: Untitled, not edited until something is in it
    bool blankLocked() const;                       // Untitled with nothing in it
    static void frameHook();
    void onFrame();
    void backupNow(const char *reason);
    void maybeBackup();
    void note(const std::string &message, const std::string &detail = {});
    std::filesystem::path backupDirLocked() const;
    void configureGuard();
    void pinChanged(); // the blame leaves the recipe's pins alone
    std::string recipeJson(corrupt::Recipe recipe) const;
    std::string changeRegion(const std::string &from, const std::string &to);
    void recipesRewritten(const corrupt::Library &library, const std::vector<std::filesystem::path> &files);
    std::string writeMoment(corrupt::Recipe &recipe, const std::filesystem::path &recipe_path); // error or empty
    bool newMoment() const;
    void writeJournal(const corrupt::JournalEntry &entry);
    void loadCrashMap();
    void saveCrashMap();
    // `same_game`: what was learned while there was no library to keep it in goes on.
    void loadCodeMap(bool same_game = false); // emulation thread or suspended: the tracer's buffer is replaced
    void saveCodeMap();
    void saveJumpLog();
    void saveScriptLog();
    void findScriptEngines();
    uint32_t romCrc() const;
    void saveCallLog();
    void findJumpTables(const corrupt::CodeMap &all); // when the log or the map grew since last time
    void findBodies(const corrupt::CodeMap &all);     // the same for function bodies (#58)
    void loadNames();
    corrupt::GameKnobs game_knobs; // #127
    std::string knobs_of;          // the game they are
    void loadKnobs();
    std::string saveKnobs();
    void moveKnobs();
    void keepPicture(corrupt::Knob &k, const std::filesystem::path &picture);
    bool knobs_unkept = false; // some were found or named without a library
    void rebuildGuard(); // the functions in play's bodies to the engine; cleans them; the overlay
    std::string guardedBy(uint32_t offset) const; // "$C0:9000 (gravity)", for messages
    void applyPaintLocked();                      // on the emulation thread, or while it's idle
    bool watchPaint();                            // between frames: the crash watch after Apply; true: rolled back
    void forgetPaint();                           // another game or recipe: the history goes
    void lookNow();                               // the viewer's snapshot, read again now
    std::string paintLocked(corrupt::Target t, const corrupt::PaintBytes &bytes, bool whole_stroke);

    std::mutex mutex;
    std::set<std::string> held_keys; // the front end's inputs that are down (UX-19)
    corrupt::Engine engine;
    corrupt::CoreMemory memory;
    // Kept moments (#47): every write below goes through the recorder.
    corrupt::MomentRecorder recorder;
    corrupt::RecordedMemory recorded{ memory, recorder };
    corrupt::RomKeeper rom{ recorded }; // what the engine writes through: journals ROM edits, guards the header
    corrupt::RomBlame rom_blame{ rom }; // which changed ROM bytes the game used, for the guard
    corrupt::SnesCoreAccess access;
    corrupt::CrashGuard guard;
    corrupt::RunControl control;
    corrupt::LiveReset live_reset; // back to normal without stopping (UX-33)
    void resetNow();
    corrupt::MemoryWatch watch;
    corrupt::ValueSearch finder; // #89
    void steer(corrupt::SteerAxis axis, int width); // on the emulation thread
    bool steering = false;    // asked, not answered yet
    // Who is on the screen (#104): looked for a little in each frame.
    void castStep(std::chrono::milliseconds time); // on the emulation thread, with the lock
    // What each function does (#106): looked for between frames, and what was found so far.
    void effectsStep(std::chrono::milliseconds time);
    std::string findEffectsLocked();
    void linesStep(std::chrono::milliseconds time); // the same for a function's lines (#108)
    // `landings`: the instant revert's watch is on meanwhile, also when nothing in the game is changed.
    bool timedStep(std::chrono::milliseconds time, const std::function<bool(std::span<uint8_t> flags, uint32_t frames)> &step, bool landings = false);
    std::function<std::optional<corrupt::DerailWatch::Note>()> takeLandings(); // for a probe; none when it can't be known
    std::vector<uint8_t> romBeneath() const;
    bool probeStep(corrupt::EffectProbe &probe, std::chrono::milliseconds time, bool landings = false); // true: done
    void probeWhilePaused(std::unique_lock<std::mutex> &lock);
    corrupt::EffectProbe line_probe;
    std::vector<corrupt::FunctionToTry> lines_asked; // until it begins
    TriesState lines_state;
    void surpriseStep(std::chrono::milliseconds time);
    bool lineIsFree(const corrupt::Change &c, std::span<const uint8_t> now) const;
    std::vector<corrupt::Change> linesThatMayShow(); // of the functions that show, in any order
    void endSurprise(const std::string &news);
    void surpriseLooked(const std::string &news);  // one look is over; Slow Rot goes on
    bool surpriseMayGoOn();                        // false: it was ended
    bool putBack(const corrupt::Change &c);        // out of the recipe, the game's own code back. True: from the next frame
    void rotStep();
    corrupt::Rot rotting; // Slow Rot (#113)
    void bytesForRules();
    void bytesStep(std::chrono::milliseconds time);
    void tryBytesStep(std::chrono::milliseconds time);
    void forgetBytes();
    std::vector<uint8_t> showingNow() const;
    corrupt::ByteProbe byte_probe;
    std::vector<corrupt::ByteEffect> byte_effects; // per byte of work RAM; empty until one is known
    BytesState bytes_state;
    uint32_t bytes_first = 0, bytes_last = 0;
    int bytes_wait = 0; // frames, before a rule's search starts again
    std::optional<std::pair<uint32_t, uint32_t>> bytes_searched; // the last one's place, done or stopped
    corrupt::EffectProbe bytes_try;
    corrupt::LineMix line_mix;
    SurpriseState surprise_state;
    std::vector<corrupt::Change> surprise_changes; // the last ones, for the next to take their place
    bool surprise_was_on = false;                  // corruption, at its last step
    uint64_t surprise_recipe = 0;                  // the recipe_generation it was asked in
    bool surprise_searched = false;                // the functions were tried for this one already
    // What could happen here (#117). The picker and what looks new are of one gallery; the copies are the game as
    // it was when the look began.
    bool happensToIt(const corrupt::FunctionEffect &e) const;
    void whatIfStep(std::chrono::milliseconds time);
    void whatIfLooked(const std::string &news);
    std::string whatIfWords(const corrupt::Change &c);
    void lookWhatIf(bool more);
    corrupt::EffectProbe what_probe;
    corrupt::WhatIfPicker what_picker;
    corrupt::WhatIfs what_seen;
    WhatIfState what_state;
    struct WhatIfAbout // one of the characters, as they were found: the page may look again meanwhile
    {
        std::vector<corrupt::CastMember> cast;
        size_t who = 0;
        std::vector<uint8_t> ram;
        std::array<uint16_t, 8> scroll{};
        std::array<int, 4> sizes{};
        corrupt::CastSpot spot{}; // where, as this look began
    };
    std::optional<WhatIfAbout> what_about;
    size_t what_page = 0; // found when this look is enough
    std::vector<corrupt::WhatIf> what_tried;
    std::vector<corrupt::Function> what_functions;
    std::vector<uint8_t> what_flags, what_rom;
    std::vector<corrupt::Change> what_in; // picked, the first one first
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> what_queued; // picked or undone, but not in the ROM before the next frame: paused
    uint64_t what_recipe = 0;             // the recipe_generation they're in
    corrupt::EffectProbe effect_probe;
    bool effects_asked = false, effects_posted = false;
    EffectsState effects_state;
    std::unordered_map<uint32_t, std::shared_ptr<const corrupt::FunctionEffect>> effects_known;
    void effectsForRules();       // a rule picks from the ones that show: look when nobody has (#107)
    uint32_t effects_wait = 0;    // frames until it may look again
    uint32_t effect_frames = 12; // played in a step: as many as fit in its time

    corrupt::CastProbe cast_probe;
    bool cast_asked = false, cast_posted = false;
    std::vector<uint32_t> cast_you; // the places that move with the d-pad
    corrupt::Picture cast_picture;
    std::array<int, 4> cast_sizes{};
    CastState cast_state;
    std::vector<uint8_t> cast_ram; // work RAM and the backgrounds' scroll as it began to look: where they stood then
    std::array<uint16_t, 8> cast_scroll{};
    struct CastStart // the same of the look that goes on: `cast` is still the one before
    {
        std::array<int, 4> sizes{};
        std::vector<uint8_t> ram;
        std::array<uint16_t, 8> scroll{};
    } cast_start;
    struct Hand // one of them held (#129)
    {
        size_t who = 0;
        std::vector<corrupt::HeldPlace> from;
        double dx = 0, dy = 0, ox = 0, oy = 0; // moved, and by the grabs before that no frame has seen yet
        bool written = false;
        bool let_go = false; // written once more, then it flies
        bool flying = false;
        corrupt::Flight flight;
    };
    std::optional<Hand> hand, hand_before; // before the frame that ran: it may be played again (#51)
    void handStep(); // right before a frame
    FindsState selves_state; // what else one of them could be (#130)
    size_t selves_who = 0;
    bool selves_you = false;
    std::vector<corrupt::SelfTry> selves_found; // with the pictures
    corrupt::EffectProbe selves_probe;
    corrupt::SelvesPicker selves_picker;
    corrupt::WhatIfs selves_seen;
    std::vector<corrupt::SelfTry> selves_tried;
    size_t selves_page = 0;
    int selves_cast = 0; // the look at the characters `who` is from
    struct Became
    {
        corrupt::SelfTry idea;
        uint64_t rule = 0; // the id of the one that holds it; 0: it was written once
        uint64_t recipe = 0;
        bool here = true; // the game didn't jump to another time since: what it was can be put back
    };
    std::vector<Became> became;
    // A kept moment mixed in (#132).
    FindsState mix_state;
    corrupt::EffectProbe mix_probe;
    corrupt::MixPicker mix_picker;
    corrupt::WhatIfs mix_seen;
    std::filesystem::path mix_path;
    std::vector<uint8_t> mix_from; // the moment's saved state, until its work RAM is read out of it
    std::vector<uint8_t> mix_then; // that
    std::vector<corrupt::MixPiece> mix_tried, mix_found, mixed;
    size_t mix_page = 0;
    void mixStep(std::chrono::milliseconds time);
    void mixLooked(const std::string &news);
    // Everything drawn as something else (#137), and what the processor gets wrong (#138): one each.
    struct LensSearch
    {
        corrupt::Target chip;
        corrupt::EffectProbe probe;
        FindsState state{};
        corrupt::LookPicker picker{};
        corrupt::WearPicker wear{};
        corrupt::PlacePicker one{};
        corrupt::WhatIfs seen{};
        std::vector<corrupt::SettingsTry> tried{}, found{};
        struct Picked
        {
            corrupt::SettingsTry was, put;
        };
        std::vector<Picked> picked{}; // what can be taken back, the last one last
        size_t page = 0;
    };
    // The last two have the time a wrong sum may take to go wrong.
    LensSearch lenses[3]{ { corrupt::Target::PICTURE, corrupt::EffectProbe{} },
                          { corrupt::Target::CPU, corrupt::EffectProbe{ { .frames = 240 } } },
                          { corrupt::Target::CPU, corrupt::EffectProbe{ { .frames = 240 } } } };
    std::map<uint32_t, uint8_t> places_ran; // where the first run did sums (#140)
    corrupt::CpuBytes cpuSettings(); // with those of the recipe that aren't in yet, because no run started
    bool lastSumThere(); // the single place picked last is still where it was put
    std::string placeWords(const corrupt::PlacePicker::Place &p);
    bool sounds_over = false; // another recipe: the sounds the last one swapped go back, unless this one says
    void looksStep(std::chrono::milliseconds time);
    void looksLooked(Lens lens, const std::string &news);
    bool looksLooking() const;
    void looksOver(); // nothing to take back any more
    void setLook(corrupt::Target chip, const corrupt::SettingsTry &look);
    void castJumped(); // a state loaded, a rewind, back to normal, a run started, a kept moment played
    void swapSounds(std::vector<corrupt::SoundSwap> swaps); // (#136)
    void soundsAsKept(); // a run has the recipe's swaps, whatever a state brought
    void takeBacksGone(); // ...or a rollback: what Undo Last would write back belongs to another point in time
    void selvesStep(std::chrono::milliseconds time);
    void selvesLooked(const std::string &news);
    std::vector<corrupt::CastMember> cast;
    std::string steer_news;
    bool steer_failed = false;
    corrupt::SoundNow sound_seen;     // the Sound page's meters: the loudest since it last looked
    int sound_looks = 0;              // frames left to keep them for: the page asks as long as it shows
    int sound_instruments = 0;
    // What the Sound page set, and at which frame: a rollback to before it puts it back.
    std::map<uint32_t, std::pair<uint64_t, uint8_t>> sound_sets;
    bool soundUndoable() const;
    corrupt::RecipePaintStore paint_store{ rom, engine };
    corrupt::PaintHistory paint_history{ paint_store };
    corrupt::PaintWatch paint_watch;
    corrupt::RamBehaviour ram_watch; // what the game does with each byte of work RAM (#96)
    bool apply_pending = false;
    corrupt::RuleTrial trial; // Try (UX-28)
    corrupt::PaintWatch try_watch;
    std::optional<corrupt::Rule> try_pending;
    TryNews try_news;
    void fireTry(const corrupt::Rule &rule);
    bool watchTry(); // true: it crashed and the game went back
    void forgetTry();
    std::string paint_news;
    corrupt::WramAccessCounter wram_access; // counting only while the viewer watches WRAM
    corrupt::CrashMapKeeper crash_map;
    corrupt::CodeMapKeeper code_map;        // recorded into by the tracer whenever a game is loaded
    corrupt::RomTracer tracer;
    corrupt::DerailWatch derails;  // the tracer notes landings on non-code in it (#51)
    corrupt::InstantRevert instant; // and this replays such a frame without the culprits
    bool watching_derails = false;  // the watch costs 5-10% while on: only during ROM runs
    std::unique_ptr<corrupt::ChangeTester> ahead; // live ROM changes played ahead, unseen, before they land (#52)
    bool running_ahead = false;     // the frame hook runs inside betweenFrames, which holds the lock
    void testAhead();
    std::optional<corrupt::Change> pending_try; // a change to try ahead (#78), at the end of betweenFrames
    std::optional<TriedChange> last_try;
    uint64_t tries_made = 0;
    corrupt::RunAhead try_runner;
    corrupt::ButtonProbe button_probe;
    // Lets a probe play frames that never happened. `landings`: with the tracer at work, which take_derail needs.
    void aside(const std::function<void()> &play, bool landings = false);
    bool probing = false; // the frame hook leaves the engine out: only the game plays
    bool stillScreenAnswers();
    void tryPending();
    uint64_t takeovers = 0; // of a moment playing back, with the pad
    uint64_t moments_over = 0, moments_failed = 0; // played to the end, and never started
    corrupt::MomentPlayer player;  // a kept moment playing back (#47)
    corrupt::MomentPlayer checker; // a kept moment checked unseen, as it's kept
    bool checking = false;         // the frame hook plays the checker's writes, nothing else
    bool keep_pending = false;
    std::optional<corrupt::Moment> play_pending;
    std::string keep_news;
    bool keep_exact = false;
    uint64_t keeps_made = 0;
    void keepPending();
    void startPending();
    // What a jump the player asked for leaves behind (#125).
    void dressMoment(corrupt::Moment &m);
    void leaving(const std::string &why, bool still_there);
    void keepThis(corrupt::Moment &m, const corrupt::Memories *end, bool checkable);
    bool leftStands() const;
    bool keep_left = false; // asked for, waiting for the frame to end
    struct Dressed
    {
        corrupt::Moment moment; // what would be said of one kept then: recipe, seed, triggers, name
        uint64_t until = 0;     // the recorder's frame it ran until
    };
    std::vector<Dressed> dressed; // the recipes and seeds before this one, oldest first (#125)
    void dressBefore();           // another recipe or seed is about to take over
    corrupt::RomAddresses rom_where;        // for disassembly in the viewer
    std::vector<uint8_t> code_shown;        // everyone's map, copied between frames while the viewer shows the ROM
    std::shared_future<std::shared_ptr<const corrupt::GameWords>> game_words; // searched for as the game loads (#133)
    std::vector<uint8_t> code_for_aim;      // everyone's map as aimed rules saw it when this run started
    corrupt::CodeCoverage code_coverage;
    corrupt::RomHeat rom_heat;              // the viewer's Live overlay, while it shows the ROM
    corrupt::JumpLogKeeper jump_log;        // the tracer notes indirect jumps into it, kept like the code map
    corrupt::ScriptLogKeeper script_log;    // ...and the ROM reads before them, for script engines (#43)
    corrupt::StateLogKeeper state_log;      // ...and the work RAM reads before them, for state variables (#28)
    std::vector<uint8_t> state_shown;       // the viewer's marks for them
    // The state log learns only from the game's own work RAM: not once a rule, a poke, a changed
    // ROM or a playback has had a hand in it, until the game starts over or a state is loaded.
    bool ram_touched = false;
    bool touched_at_start = false; // ...as it was when the run started, for Back to Normal
    uint64_t ram_writes_seen = 0;
    void watchTouched();
    void saveStateLog();
    corrupt::CallKeeper call_log;           // ...and calls (#26): the functions kill switches turn off
    // Saves a recipe that starts from the moment in `file`, under a free name. The mutex is held.
    corrupt::SaveResult keepFromMoment(const std::filesystem::path &file, corrupt::Recipe recipe);
    // The changes there are, the recipe's and the window's; and why `c` can't go where another change
    // that's on (or, `kept`, in the recipe) has some of the same bytes. The mutex is held.
    std::vector<corrupt::Change> allChanges() const;
    std::string changeInTheWay(const corrupt::Change &c, bool kept);
    corrupt::FunctionBodies strays;         // code around a line that no function holds (#112), by where it begins
    const corrupt::FunctionBody *bodyOf(uint32_t entry) const;
    const corrupt::FunctionBody *bodyAround(uint32_t at, const std::vector<uint8_t> &flags); // the smallest function's, or a stray
    FunctionRow rowOf(const corrupt::Function &f);
    std::unique_ptr<corrupt::WriteWatch> write_watch;
    corrupt::FunctionBodies bodies;         // each function's code (#58), from everyone's map, every few seconds
    uint64_t bodies_print = ~uint64_t(0);
    corrupt::FunctionNames names;           // everyone's names for the functions (#59)
    corrupt::FunctionAudition audition;              // held off from the Functions page (#95)
    std::vector<uint32_t> window_off;       // switched off from the Functions window: in play while off
    std::vector<corrupt::Change> window_changes; // applied from Change It…, not kept: in play while on
    bool guard_dirty = false;               // rebuild the guard between frames
    // Playing together live (#62): what everyone else's files and the recipes looked like.
    std::string others_seen, recipes_seen;
    std::vector<std::string> conflicts_seen;
    uint64_t library_generation = 0;
    void checkLibrary(); // every 30 s between frames: reload when someone else's files changed
    void loadTriggers(); // the game's memory triggers (#90) from the library, to the engine
    std::vector<corrupt::InPlay> in_play;
    std::vector<uint8_t> function_shown;    // the overlay's marks, while the viewer shows the ROM
    std::vector<corrupt::ShownFunction> function_list;
    corrupt::RomOffsets rom_offsets;        // where each 4 KB of the address space is in the ROM
    std::vector<corrupt::JumpTable> jump_tables; // found from everyone's log and map, every few seconds
    std::vector<uint8_t> jump_shown;        // the viewer's marks for them
    uint64_t jumps_found_print = ~uint64_t(0);
    std::vector<corrupt::ScriptEngine> script_engines; // found from everyone's script log, every few seconds
    std::vector<uint8_t> script_shown;                 // the viewer's marks for them
    uint64_t scripts_found_print = ~uint64_t(0);
    std::filesystem::path code_map_root;    // the library the map came from (and is saved to)
    bool code_map_reload = false;           // the library changed: reload between frames
    bool back_to_normal = false;            // asked for; done between frames
    bool at_normal = false;                 // done, and no run since
    bool stay_here = false;                 // the asked-for or last Back to Normal stays where the game is
    uint64_t code_frames = 0;
    std::vector<corrupt::MapArea> live_map; // VRAM or ARAM layout, re-read between frames while watched
    bool saved_moments = true;
    bool moment_on_disk = false; // the current run's start is the recipe's saved moment
    std::optional<corrupt::PolicyKind> policy_override;
    bool detection_enabled = true;
    bool test_first_enabled = true;
    bool instant_enabled = true; // the Safety page's switch for #51, over every recipe
    std::string last_crash;
    std::filesystem::path library_root;
    bool game_loaded = false;
    bool has_recipe = false;
    bool untitled = false; // made here and never saved (#74): a game starts with one
    uint64_t recipe_generation = 0;
    uint64_t rules_generation = 0;
    std::filesystem::path recipe_path;
    std::string saved_json; // the recipe as last loaded or saved, to tell whether it was edited
    corrupt::GameId game;
    std::string message;
    std::string message_detail;
    std::string rom_name;
    std::filesystem::path rom_file;

    uint64_t frames_since_check = 0;
    std::optional<corrupt::BackupClock::time_point> last_backup_time;
    std::optional<uint64_t> last_backup_hash;
};
