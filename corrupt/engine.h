#pragma once
#include "recipe.h"
#include "trigger_script.h"

#include <deque>
#include <map>
#include <span>
#include <unordered_map>
#include <utility>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace corrupt
{

struct LoggedEvent
{
    uint64_t frame;
    uint32_t rule_index;
    WriteEvent write;
};

// One firing of a rule on code memory, held back from the game until it's tested (the spread
// test, 2026-12-21-spread-test-plan.md). Everything needed to roll it again is kept.
struct HeldFiring
{
    uint64_t serial = 0;  // counts up over the engine's life
    uint64_t rule_id = 0;
    uint64_t frame = 0;   // when it fired
    uint64_t firings = 0; // the rule's count before it
    uint16_t hotkeys = 0;
    double intensity = 1, scale = 1; // the rule's and the recipe's then
    bool first_sticky = false;       // it chose a sticky rule's places
    uint64_t salt = 0;               // the rule's when it was picked: another now, and it is stale
    bool stale = false;              // to be rolled again whatever the salt
    std::vector<WriteEvent> writes;
};

// What the engine does with rules' writes to code memory. Flips, pins and a rule's own
// put-backs aren't held: they are the player's, or undo what has landed.
enum class CodeWrites : uint8_t
{
    Land, // as they fire
    Hold, // kept until land_held (rules see them as written)
    Drop, // the rules don't fire: a test ahead plays one batch, not what comes after it
};

// What the engine remembers of the frame before, beside its rules' runtimes: in every snapshot
// and timeline, so a rollback or a test ahead has it as it was.
struct FrameMemory
{
    // The memory triggers as they were, those anything named then (UX-38). One that isn't here
    // hasn't turned: the run, or whoever names it, has only just started.
    std::map<std::string, bool> triggers;
    // Recipe::reset_on (UX-40): bit j, input j counted as down; unset before the run's first frame.
    std::optional<uint32_t> reset_held;
    // Which way each switch and change that follows a trigger was last sent (#110), by its place and whether
    // it's a change: a function can have both at its entry.
    std::map<std::pair<uint32_t, bool>, bool> gated;
    ScriptState script;       // the recipe's script's (UX-41)...
    uint64_t script_edit = 0; // ...as of this edit of it; another now, and it starts over
    std::string reset_asked; // the input just pressed, in words, until take_reset()
};

// The run state a rollback restores. Decisions (salts, mutes, intensity) are
// deliberately not part of it: they are what a crash policy changes.
struct EngineSnapshot
{
    uint64_t frame = 0;
    std::vector<uint64_t> rule_ids; // which rule each runtime belongs to
    std::vector<RuleRuntime> runtimes;
    std::vector<HeldFiring> held;
    uint64_t land_through = 0;
    std::vector<RuleRuntime::PutBack> left_put_backs;
    FrameMemory before;
};

struct EngineTimeline;

struct EngineStatus
{
    bool active = false;
    uint64_t frame = 0;   // frames since activation
    uint64_t firings = 0; // across all rules since activation
    uint64_t seed = 0;
    std::string recipe_name;
};

// Runs a recipe, one frame at a time. Lives on the emulation thread only; the
// front end reads status() through its own thread hop.
class Engine
{
  public:
    static constexpr size_t kEventLogLimit = 10000;
    static constexpr size_t kBusiestFunctions = 64; // what a kill op picks from, unless it may pick any

    void set_recipe(Recipe recipe); // restarts the run
    const Recipe &recipe() const { return current; }

    // Turning on (again) restarts the run from frame 0, which is what makes
    // "recipe + seed from activation" replayable.
    // The crash guard went back from frame `reached` (#124), and the ROM with it: a change whose time had come since is
    // due again, up to three times, or one that crashes the game would do it for ever. Tests ahead go back too, and don't say so.
    void went_back(uint64_t reached);
    void took_out(const std::vector<uint32_t> &rom_bytes); // blamed for the crash: a change there isn't due again
    void forget_put_backs(); // the memory is another moment's now: nothing of a rule's is to come back on
    // Whether the change is in, also in a frame where a rule has its function off for a moment (#105).
    bool change_in(const Change &c, const MemoryAccess &mem) const;
    // In a copy of the ROM: what rules turned off for a while is on again, as it will be when its time is up.
    void undo_put_backs(std::span<uint8_t> rom) const;
    // `fresh`: the seed a start uses when the recipe wants a new one each time (UX-42). The engine
    // has no chance of its own, so whoever starts it brings the number.
    void set_active(bool on, std::optional<uint64_t> fresh = std::nullopt);
    void set_new_seed(bool on) { current.new_seed = on; } // counts from the next start
    bool active() const { return is_active; }
    uint64_t current_frame() const { return frame; }

    void reroll(uint64_t seed); // new seed, restarts the run (and resets mapped strengths, UX-23)
    void press_hotkey(int n);   // used on the next frame
    void set_rule_enabled(size_t index, bool enabled);
    void set_info(std::string name, std::string notes); // no restart
    void set_game(GameId game) { current.game = std::move(game); } // which game it's for; no restart
    void set_intensity(double intensity);               // the whole recipe, 0..1, live
    // How far ahead live ROM changes are tested (#52), in seconds: 0 to 30, 0: not. No restart;
    // whoever tests is given it separately (ahead_config).
    void set_test_first(double seconds);
    void set_reset_at_start(bool on) { current.reset_at_start = on; } // UX-34; counts from the next start
    // The recipe's script (UX-41). No restart; its variables start over. One with a mistake isn't
    // taken: false, and the one there was goes on.
    bool set_script(const std::string &text);
    const TriggerScript &trigger_script() const { return script; }
    // Its variables, and whether its own triggers are true, as of the frame that ran.
    ScriptState script_state() const { return before.script_edit == script_edit ? before.script : script.start(); }
    // The inputs that put everything back (UX-40). No restart; one held right now isn't a press.
    void set_reset_on(std::vector<MapInput> inputs);
    void set_sounds(std::vector<SoundSwap> sounds) { current.sounds = tidy_swaps(std::move(sounds)); }
    // Which of them was pressed in the frame that ran, in words; empty: none. Once: LiveReset asks,
    // between frames.
    std::string take_reset() { return std::exchange(before.reset_asked, {}); }
    void set_anchor_state(std::string file);            // the saved moment's file name; no restart
    void rename_region(const std::string &from, const std::string &to); // empty `to`: unnamed; no restart
    void rename_trigger(const std::string &from, const std::string &to); // gates and map inputs follow (UX-25)
    // The recipe's areas (UX-14). None restarts the run; a rule whose place moves starts
    // over by itself, as a replaced rule does. The caller has checked with check_area().
    void put_area(RecipeArea area);                                   // adds it, or moves the one of that name with its rules
    void rename_area(const std::string &from, const std::string &to); // its rules follow
    void remove_area(const std::string &name);                        // its rules keep their place, unnamed
    void move_region(const std::string &name, const Region &where);   // a named area of the game moved: the rules on it follow
    void set_rule_area(size_t index, const std::string &area);        // puts a rule that is at the area's place on it
    void area_to_region(const std::string &name);                     // it became a named area of the game: rules point there
    // Reordering (UX-16), live: rules fire top to bottom. `to` is where it ends up (past the end:
    // the last place). An area's rules move with it as one block, before the first rule of the
    // nearest area below it that has rules, else after the last of the nearest above.
    void move_rule(size_t from, size_t to);
    void move_area(const std::string &name, size_t to);
    // The game's memory triggers (#90), for rules gated on one (Trigger::only_while) and for
    // strength map inputs (#91). Checked once at the start of each frame, before anything is
    // written; no restart.
    void set_memory_triggers(MemoryTriggers triggers) { memory_triggers = std::move(triggers); }
    const MemoryTriggers &game_triggers() const { return memory_triggers; }
    // The triggers the rules name that the game doesn't have: those gates never open, those
    // map inputs are never down.
    std::vector<std::string> missing_triggers() const;
    void set_hot_mask(HotMask mask); // for rules with avoid_hot; no restart
    void set_locked(HotMask mask);   // bytes no rule may write (the ROM header and vectors); no restart
    // Guards (#58): the bodies of the functions in play. Rules and patches skip them; switches,
    // changes and pins (your own play) don't. No restart.
    void set_guarded(HotMask mask);
    const HotMask &guarded_mask() const { return guarded; }
    // Where aimed ROM rules learn what each byte is: the code map's flags (everyone's).
    // Called once per run, when an aimed rule first fires; the span must stay valid until
    // the next run starts.
    void set_code_flags(std::function<std::span<const uint8_t>()> flags) { code_flags = std::move(flags); }
    // Where pointer swaps learn the game's jump tables (everyone's). Called when a jump op
    // first fires in a run, and again while it returns none.
    void set_jump_tables(std::function<std::vector<JumpTable>()> tables) { jump_tables = std::move(tables); }
    // The script engines found so far (#43), which script ops pick from (#44); asked when a run
    // starts, like the jump tables.
    // The game's own words, for word ops (#133). Asked for once a run.
    void set_words(std::function<std::shared_ptr<const GameWords>()> words) { game_words = std::move(words); }
    void set_script_engines(std::function<std::vector<ScriptEngine>()> engines) { script_engines = std::move(engines); }
    // The state variables found so far (#28), which state jumps pick from (#33); asked when a run
    // starts, and again while there are none. `in_play` says whether the game is using a slot now.
    void set_state_variables(std::function<std::vector<StateVariable>()> variables, std::function<bool(uint32_t)> in_play)
    {
        state_variables = std::move(variables);
        state_in_play = std::move(in_play);
    }
    // What the game does with each byte of work RAM (#96), a RamKind each; empty while that isn't
    // known. Asked when a rule that aims by it fires, and again every 5 s: the next room has
    // other bytes in play.
    void set_ram_kinds(std::function<std::vector<uint8_t>()> kinds) { ram_kinds = std::move(kinds); }
    // Which bytes of work RAM do something you can see or hear when they're changed, and can be (#114): 1 each;
    // empty while none are known. Asked as the kinds are.
    void set_ram_showing(std::function<std::vector<uint8_t>()> showing) { ram_showing = std::move(showing); }
    // Where function ops learn the game's functions (the call graph, everyone's). Called when
    // one first fires in a run, and again while it returns none.
    void set_functions(std::function<std::vector<Function>()> functions) { learned_functions = std::move(functions); }
    // Which functions do something you can see or hear, and can be missed (#106): their entries, for the
    // rules that only pick those. Asked until there are some, and again every 5 s.
    void set_showing(std::function<std::vector<uint32_t>()> entries) { showing_functions = std::move(entries); }
    // Where rules aimed inside busy functions (#60) learn which bytes those are: the bodies of
    // the busiest functions, taken once per run when such a rule first aims.
    void set_busy_code(std::function<HotMask()> busy) { busy_code = std::move(busy); }
    // Where rules aimed at low-risk changes (#77) learn which bytes those are
    // (corrupt/change_risk.h), taken once per run like the busy code.
    void set_low_risk_code(std::function<HotMask()> low) { low_risk_code = std::move(low); }
    // How many bytes an aimed rule picks from this run, or entries a pointer swap may change
    // (0 until it first fires).
    size_t aimed_count(size_t index) const;

    void on_frame(MemoryAccess &mem);

    // The run's start, before frame 1: fires the at_load rules (those `which` accepts the
    // target of; all by default), each once per run, logged at frame 0. Returns the
    // number of bytes written.
    size_t fire_at_load(MemoryAccess &mem, const std::function<bool(Target)> &which = {});
    bool has_at_load(Target t) const; // an enabled at_load rule on that target

    // The recipe's patches (painted bytes): applied as the run starts, through `mem`,
    // skipping locked bytes and never logged as rule writes. Returns the bytes written.
    size_t apply_patches(MemoryAccess &mem, const std::function<bool(Target)> &which = {});
    bool has_patches(Target t) const;

    // The recipe's pins: applied as the run starts, through `mem`, before the rules, never
    // logged as rule writes. A pin whose `was` isn't the byte's value now (another version
    // of the ROM) is skipped. Call it right after the ROM is back to clean.
    struct PinsApplied
    {
        size_t written = 0;
        size_t mismatched = 0;
    };
    PinsApplied apply_pins(MemoryAccess &mem);
    bool has_pins() const { return !current.pins.empty(); }
    void add_pins(const std::vector<Pin> &pins);       // a pin on the same byte is replaced; no restart
    void remove_pins(const std::vector<uint32_t> &offsets); // no restart
    void add_patches(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes); // no restart
    void remove_patches(Target t, const std::vector<uint32_t> &offsets);                 // no restart

    // Kill switches (#34). A flip happens at the start of the next frame, only while the
    // run is on: the entry gets `ret` unless it holds it already, then it gets `clean`
    // back; an entry holding neither (another version of the ROM) is left alone. Through the
    // memory given to on_frame (the ROM keeper: a rollback undoes it), never logged as a
    // rule's write. The recipe's switches flip on their hotkeys the same way.
    // A flip is general (#60): bytes at `at` between `on` (changed) and `off` (clean). Toggle
    // swaps them, and leaves bytes holding neither alone; On and Off write theirs.
    struct Flip
    {
        enum class How : uint8_t
        {
            Toggle,
            On,
            Off,
        };
        uint32_t at = 0;
        std::vector<uint8_t> on;
        std::vector<uint8_t> off;
        How how = How::Toggle;
        bool ours_only = false; // On/Off only over bytes holding `on` or `off` (a timer's flips)
        // Written before `on` and left there after: a repeat's stub (#97). Only over filler (one
        // byte again and again) or itself; else the flip doesn't happen.
        uint32_t stub_at = 0;
        std::vector<uint8_t> stub;
    };
    static Flip flip_of(const Change &c, Flip::How how = Flip::How::Toggle, bool ours_only = false);
    void flip_function(uint32_t entry, uint8_t ret, uint8_t clean);
    void flip_bytes(Flip f); // a change (#60): queued like a switch's flip
    // Flips asked for and not done yet (a snapshot doesn't hold them; a run ahead must).
    std::vector<Flip> pending_flips() const { return flips; }
    void set_pending_flips(std::vector<Flip> f) { flips = std::move(f); }
    // What the flips queued at `at` leave it as after the next frame, starting from `on_now`
    // (its bytes hold `on`): nothing when none is queued there. A paused game holds its flips,
    // and a window reading the ROM would show the old state until it runs (#72).
    std::optional<bool> queued_state(uint32_t at, bool on_now, size_t bytes = 1) const; // of a flip that long: a switch's is 1
    void add_switch(const Switch &s);      // one on the same entry is replaced; no restart
    void remove_switch(uint32_t entry);    // no restart
    void add_change(const Change &c);      // one at the same offset is replaced; no restart
    void remove_change(uint32_t at);       // no restart
    // The changes that start on, as the run starts (after the switches); skipped like a pin
    // when `was` isn't what the ROM holds there.
    PinsApplied apply_changes(MemoryAccess &mem);
    void add_protect(const Protect &p);    // one on the same entry is replaced; no restart
    void remove_protect(uint32_t entry);   // no restart
    // The start-off switches, as the run starts (after the pins); skipped like a pin when
    // `was` isn't the byte there.
    PinsApplied apply_switches(MemoryAccess &mem);
    void clear_patches(Target t);                                                          // no restart

    // Held starts: with hold_starts(true), every (re)start waits at frame 0 until
    // release(), so the front end can snapshot the state (or load a saved one) at a
    // frame boundary first. Off by default.
    void hold_starts(bool on) { hold = on; }
    bool waiting() const { return is_active && hold && !released; }
    void release() { released = true; }

    // Live edits. They leave the run and the other rules alone: no restart.
    // Every rule has a run-time id (never saved); a replaced rule gets a new one,
    // so snapshots taken before the edit don't hand it the old rule's runtime.
    void replace_rule(size_t index, Rule rule);
    size_t add_rule(Rule rule); // returns its index
    void remove_rule(size_t index);
    uint64_t rule_id(size_t index) const;
    std::optional<size_t> rule_index(uint64_t id) const; // none: removed or replaced since

    // Back to normal without stopping (UX-33): what the rule changed goes back to what it was
    // before, what's held back for it never lands, and it goes on from there. Its strength, its
    // clock and the places a sticky rule chose stay. Only where revert_suits; elsewhere
    // nothing happens. Call it between frames. Returns how many bytes went back.
    size_t reset_rule(size_t index, MemoryAccess &mem);
    void forget_rom_changes() { rom_extent.clear(); } // the ROM was put back to clean by hand

    // Rollback support.
    EngineSnapshot snapshot() const;
    // Also drops log entries newer than the snapshot. Rules are matched by id:
    // a rule the snapshot doesn't know starts fresh.
    void restore(const EngineSnapshot &snap);
    void reroll_rule(size_t index, uint64_t salt);
    void mute_rule_until(size_t index, uint64_t frame); // the rule skips frames <= `frame`
    uint64_t muted_until(size_t index) const;
    void set_rule_intensity(size_t index, double intensity); // by hand: a strength map goes on from it
    // Strength maps (UX-19). What's held is used from the next frame on; a map edit doesn't
    // restart its rule.
    void set_held_inputs(HeldInputs held)
    {
        held.triggers = held_inputs.triggers; // the game's, which the engine reads itself (#91)
        last_inputs = std::move(held_inputs);
        held_inputs = std::move(held);
    }
    // The notes the game started since the last frame (#99), for a host with no keys to tell of.
    // The next frame uses them up.
    void set_notes(std::vector<Note> notes) { held_inputs.notes = std::move(notes); }
    void set_rule_strength_map(size_t index, std::vector<StrengthMapEntry> map);
    // UX-23: 0..100 or -1 (none); takes effect when the next run starts.
    void set_rule_strength_reset(size_t index, int reset);

    // Test before applying (#52). The writes the next frame will make (only those to `only`,
    // when given), worked out against memory that keeps none of them; the engine is left as
    // it was, pressed hotkeys included.
    std::vector<LoggedEvent> preview_next(MemoryAccess &mem, std::optional<Target> only = std::nullopt);
    // Hotkeys pressed for the next frame (a snapshot doesn't hold them; a run ahead must).
    uint16_t pressed_hotkeys() const { return pending_hotkeys; }
    void set_pressed_hotkeys(uint16_t bits) { pending_hotkeys = bits; }
    // Writes the engine skips (and doesn't log) whenever it runs `frame`: a change that
    // failed its test. Kept through restores and runs ahead until dropped.
    void veto(uint64_t frame, Target target, const std::vector<uint32_t> &offsets);
    void drop_vetoes_through(uint64_t frame);
    size_t vetoes() const { return vetoed.size(); }
    // While set, writes to `target` in frames after `frame` don't land (and aren't logged):
    // a run ahead tests one firing, not the ones after it.
    void quiet_after(std::optional<uint64_t> frame, Target target = Target::ROM)
    {
        quiet_from = frame;
        quiet_target = target;
    }

    // The spread test: changes held back until they're tested. Held firings are part of a
    // snapshot, so a rollback has those that were held then. Editing a rule, switching it off or
    // muting it drops its held changes; removing it too.
    // A run starts with Land: a tester says Hold before each frame it wants held.
    // `by_default`: for Hold, whether rules that don't say (Rule::test_first) are held; those
    // that aren't land as they fire.
    void set_code_writes(CodeWrites w, bool by_default = true)
    {
        code_writes = w;
        hold_by_default = by_default;
    }
    const std::vector<HeldFiring> &held() const { return held_firings; } // oldest first
    bool landing() const { return land_through > 0; } // land_held was called, the frame hasn't run
    // The held writes up to that serial, as events: logged at the frame they fired.
    std::vector<LoggedEvent> held_events(uint64_t through) const;
    // Those rules' held firings roll again, with the salts the rules have now.
    void repick_held(uint64_t through, const std::set<uint32_t> &rules, MemoryAccess &mem);
    // Rolls again what was picked before its rule was re-rolled. A rollback brings held changes
    // back as they were picked, and the crash guard has just re-rolled the rule because one of
    // them crashed the game after it landed: the same pick would do it again.
    void repick_stale(MemoryAccess &mem);
    // The rule's held changes are stale, and take its strength as it is now (the guard turned it down).
    void roll_held_again(size_t index);
    void drop_held(uint64_t through, const std::set<uint32_t> &rules);
    // The next frame writes them, before its rules run, and logs them there.
    void land_held(uint64_t through) { land_through = std::max(land_through, through); }

    // A second timeline to play ahead in: this one's copy, with an empty log. The rules
    // themselves (what they are, their salts) are shared.
    EngineTimeline fork() const;
    void swap_timeline(EngineTimeline &other);
    // Moves when the rules or the run aren't what they were: a fork from before is stale.
    uint64_t edits() const { return edit_count; }

    EngineStatus status() const;
    const std::deque<LoggedEvent> &event_log() const { return log; }

  private:
    void restart();
    // A rule's writes that landed: logged, put back when their time is up, and remembered for Revert.
    void landed(uint32_t rule_index, const std::vector<WriteEvent> &events);
    static constexpr int kTimesDue = 3;
    std::map<uint32_t, int> undone; // timed changes: how many times the crash guard went back over theirs in this run; in no snapshot
    std::vector<RuleRuntime::PutBack> left_put_backs; // of rules edited or removed before the time was up
    void leave_put_backs(const RuleRuntime &rt);
    RomExtent rom_extent; // which rule changed each ROM byte (UX-33); not in snapshots, on purpose
    void put_back_due(std::vector<RuleRuntime::PutBack> &backs, MemoryAccess &mem);
    void put_back_all(MemoryAccess &mem); // whatever their frame: corruption was turned off
    std::optional<uint32_t> index_of(uint64_t rule_id) const;
    void forget_held(uint64_t rule_id);
    void rebuild_held_bytes();
    void roll_held(MemoryAccess &mem, const std::function<bool(const HeldFiring &, uint32_t)> &which);
    std::vector<HeldFiring> held_firings;
    std::unordered_map<uint64_t, uint8_t> held_bytes; // what they'd make of the bytes, newest last
    uint64_t land_through = 0;  // the next frame lands those up to here; 0: none
    uint64_t next_serial = 1;
    uint64_t edit_count = 0;
    CodeWrites code_writes = CodeWrites::Land;
    bool hold_by_default = true;
    void reset_strengths(); // a run starts: mapped rules to their base strength (UX-23)
    void reorder_rules(const std::vector<size_t> &order); // order[new index] = old index
    const AimedBytes *aim_for(uint32_t index, MemoryAccess &mem);

    Recipe current;
    std::vector<RuleRuntime> runtimes;
    std::vector<uint64_t> ids;
    uint64_t next_id = 1;
    std::vector<uint64_t> mutes; // per rule: quiet through this frame
    std::deque<LoggedEvent> log;
    struct Veto
    {
        uint64_t frame;
        Target target;
        uint32_t offset;
    };
    std::vector<Veto> vetoed;
    std::optional<uint64_t> quiet_from;
    Target quiet_target = Target::ROM;
    HotMask hot, locked, guarded;
    HotMask hot_and_locked; // what avoiding rules skip
    HotMask rules_locked;   // what every rule skips: locked and guarded
    void merge_masks();
    bool is_active = false;
    uint64_t frame = 0;
    uint16_t pending_hotkeys = 0;
    MemoryTriggers memory_triggers;
    FrameMemory before;
    // Whether the rule's memory trigger lets it fire this frame: none, or as `now` has it (and
    // `was`, for one that fires when it turns).
    static bool gate_open(const Trigger &when, const std::map<std::string, bool> &now, const std::map<std::string, bool> &was);
    HeldInputs held_inputs;
    HeldInputs last_inputs; // the frame before's: a map that starts counts presses from them
    // At the start of a frame, with the triggers as read then (#91).
    void step_strength_maps(const std::map<std::string, bool> &triggers);
    std::vector<std::string> named_triggers() const; // by rules' When, map inputs and the reset, each once
    TriggerScript script;
    uint64_t script_edit = 1;
    void watch_reset_inputs(const std::map<std::string, bool> &triggers_were);
    bool hold = false;
    bool released = false;
    std::function<std::span<const uint8_t>()> code_flags;
    std::unordered_map<uint64_t, std::vector<uint32_t>> aimed; // by rule id, for this run
    AimedBytes aimed_now;
    std::span<const uint8_t> run_flags; // the code map this run aims with
    std::function<std::vector<JumpTable>()> jump_tables;
    std::function<std::vector<ScriptEngine>()> script_engines;
    std::function<std::shared_ptr<const GameWords>()> game_words;
    std::shared_ptr<const GameWords> run_words;
    std::unordered_map<uint64_t, WordAim> word_aims; // by rule id, for this run
    std::vector<ScriptEngine> run_scripts;                                // the engines this run's script ops pick from
    std::unordered_map<uint64_t, std::vector<ScriptSlot>> script_aims;    // by rule id, for this run
    std::function<std::vector<StateVariable>()> state_variables;
    std::function<bool(uint32_t)> state_in_play;
    std::vector<StateVariable> run_states;
    std::unordered_map<uint64_t, std::vector<StateTarget>> state_aims; // by rule id, for this run
    std::function<std::vector<uint8_t>()> ram_kinds, ram_showing;
    static constexpr uint64_t kRamKindFrames = 300;
    struct RamAim
    {
        uint64_t taken = 0; // which 5 s of the run it's from
        std::vector<uint32_t> bytes;
    };
    std::unordered_map<uint64_t, RamAim> ram_aims; // by rule id, for this run
    std::vector<uint8_t> run_kinds;                // shared by the rules that ask in the same 5 s
    uint64_t run_kinds_taken = 0;
    std::vector<uint8_t> run_showing; // the same
    uint64_t run_showing_taken = 0;
    std::function<std::vector<Function>()> learned_functions;
    std::function<std::vector<uint32_t>()> showing_functions;
    void keep_showing(std::vector<Function> &functions) const;
    std::function<HotMask()> busy_code;
    HotMask run_busy;      // the busy functions' bodies this run aims inside
    bool run_busy_taken = false;
    std::function<HotMask()> low_risk_code;
    HotMask run_low_risk; // where changes are low risk, this run
    bool run_low_risk_taken = false;
    std::vector<Function> run_functions;                           // the functions this run may turn off
    std::unordered_map<uint64_t, std::vector<Function>> kills;     // by rule id, for this run
    std::vector<Flip> flips;
    std::vector<JumpTable> run_jumps;                             // the tables this run swaps with
    std::unordered_map<uint64_t, std::vector<SwapSlot>> swaps;    // by rule id, for this run
};

// All of a run that moves on with its frames, so a test ahead can have its own beside the
// real game's (Engine::fork and swap_timeline).
struct EngineTimeline
{
    uint64_t frame = 0;
    std::vector<RuleRuntime> runtimes;
    std::vector<double> intensities; // strength maps move them
    std::deque<LoggedEvent> log;
    uint16_t hotkeys = 0;
    std::vector<Engine::Flip> flips;
    HeldInputs held_inputs, last_inputs;
    std::optional<uint64_t> quiet_from;
    Target quiet_target = Target::ROM;
    CodeWrites code_writes = CodeWrites::Land;
    std::vector<HeldFiring> held;
    std::unordered_map<uint64_t, uint8_t> held_bytes;
    uint64_t land_through = 0;
    std::vector<RuleRuntime::PutBack> left_put_backs;
    FrameMemory before;
    RomExtent rom_extent; // the test's own, from nothing: what it changes never happened
};

} // namespace corrupt
