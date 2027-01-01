// End-to-end check of the corruption engine inside the real emulator, no window
// needed:
//
//   corrupt-smoke <rom> <recipe.json> [frames=600] [warmup=600] [--guard | --instant [seeds] | --ahead [seeds] | --ahead-spread [seeds] | --keep [seeds] | --eyes [seeds] | --derail-fp [learn] | --learn [held=3] [from=0] | --replay | --copies | --map | --access [dir] | --codemap [file] | --jumps [file] | --calls | --bodies | --kill [seeds] [count] | --change [seeds] [count] | --risk [count] [trial] [number|branch|math|skip] | --foresee [count] [trial] [kind] | --try [count] [trial] [kind] | --dump <dir> | --clip <dir> [seeds] | --scripts | --script-swaps [seeds] [count] | --states | --state-jumps [seeds] [moments] | --state-rules [seeds] [moments] | --tables | --records [seeds] [moments] | --picture [seeds] [dir] | --sound [seeds] [dir] | --find [every] [targets]]
//
// Boots the ROM, runs `warmup` frames, saves a state, then runs `frames` twice
// from that state: once clean, once with the recipe. Reports what the recipe
// changed, and checks after every frame that each byte the engine logged really
// reads back from emulator memory (i.e. CoreMemory writes land).
//
// With --guard it instead runs the recipe once under the crash guard, wired like
// the Qt app, and reports every crash caught and rollback made. Changed ROM bytes are
// blamed by use (the code map tracer runs); `--guard noblame` blames rules only, as before.
//
// With --replay it starts the recipe at a frame boundary the way the Qt app does
// (RunControl), runs it, plays on, then starts again from the saved moment and
// checks that the second run ends with exactly the same memory and picture.
//
// With --copies it lists where WRAM holds copies of the sprite table and the palette
// after the warmup (the recipe is only read, not run), as the memory viewer finds them.
// With --map it prints the memory viewer's map of VRAM and ARAM after the warmup, with
// how many bytes in each area are nonzero (graphics and sound data actually there).
//
// With --access it counts the game's WRAM reads and writes for `frames` frames after the
// warmup (the recipe is only read, not run), as the memory viewer's Reads and Writes
// overlays do, and prints the busiest blocks and how much of WRAM is read but never written.
// With a dir it also writes wram.bin and the averages a frame as wram.reads.f32 and
// wram.writes.f32 (raw floats), which CORRUPT_DUMP_DIR turns into viewer pictures.
// CORRUPT_STATE=<file> loads an uncompressed save state after the warmup (a moment of real play).
//
// With --codemap it records the code map for `frames` frames after the warmup (the recipe
// is only read, not run), twice, alternating with plain runs of the same frames from the
// same state, and prints the speed with and without tracing (best of two; and with the
// instant revert's watch on, which on a clean ROM only counts instructions), the coverage,
// the ROM banks with the most code, and the first instructions it found. With a file it
// also writes the map there, in the library's format.
//
// With --jumps it records the code map and the indirect jumps for `frames` frames after the
// warmup (the recipe is only read, not run), alternating with plain runs and runs recording
// the map alone, and prints what noting jumps costs, the jump tables found behind them
// (direct and through RAM, seen and likely entries) and the busiest ones. With a file it
// also writes the jump log there, in the library's format.
//
// With --swaps [seeds=10] [count=3] it records the code map and jumps for `frames` frames,
// finds the jump tables, then for each seed picks `count` entries and boots the game three
// ways, unguarded, for `frames` frames each: those entries pointer-swapped, the same entries
// given random bytes (the control), and clean. It prints how often each is still running at
// the end (the CPU not stopped, no reboot, and the frame interrupt on or the picture changing
// in the last 5 s), how many of those still
// move (the picture changed in the last 5 s; a still title screen doesn't), and how many
// read a changed entry.
//
// With --derail-fp [learn=frames] it learns the code map from a boot for `learn` frames,
// then plays `frames` more with the instant revert's watch held open on the clean game, so
// every landing it notes is a false alarm, and counts them by kind (roadmap #51).
//
// With --instant [seeds=5] it learns the code map from a clean boot (or CORRUPT_CODEMAP),
// then plays the recipe guarded for `frames` frames per seed twice, the guard alone and
// with the instant revert, and compares rollbacks, frames lost, changes kept and liveness.
// CORRUPT_INSTANT_VERBOSE=1 prints every catch. --ahead [seeds=5] is the same with the
// instant revert in both arms and the second testing each live ROM firing first (#52), the
// whole test inside one frame. --ahead-spread [seeds=5] is --ahead with the test spread over
// frames, as the app does it; both print the longest a frame was held up and how long a
// change waited before it landed.
// --eyes [seeds=5] has both of those in both arms, the first blind after a landing as
// before #57. (--first-use and --prove measured #55 and #56, both removed.)
//
// --states lists the state variables found (#28); --state-jumps [seeds] [moments] measures
// writing values they have held (#33), --state-rules [seeds] [moments] the same as a rule, with
// the guard on. Explained at run_states, run_state_jumps and run_state_rules.
// --tables lists the ROM tables found (#27); --records [seeds] [moments] measures record ops (#36).
//
// With --learn [held] it plays the recipe guarded for five seeds while learning a crash
// map, then plays `held` other seeds three ways: plain, avoiding the learned hot blocks,
// and avoiding as many random blocks the rules wrote (the control). `from` skips that many
// held-out seeds, to split a long comparison over several processes.
#include "headless_core.h"
#include "pseudo_player.h"

#include "corrupt/code_map.h"
#include "corrupt/core_access.h"
#include "corrupt/core_memory.h"
#include "corrupt/byte_effects.h"
#include "corrupt/calls.h"
#include "corrupt/function_guard.h"
#include "corrupt/function_change.h"
#include "corrupt/effect_probe.h"
#include "corrupt/line_mix.h"
#include "corrupt/line_tries.h"
#include "corrupt/stand_in.h"
#include "corrupt/what_if.h"
#include "showing.h"
#include "corrupt/function_repeat.h"
#include "corrupt/change_risk.h"
#include "corrupt/try_change.h"
#include "corrupt/jump_tables.h"
#include "corrupt/pointer_swap.h"
#include "corrupt/crash_guard.h"
#include "corrupt/derail.h"
#include "corrupt/instant_revert.h"
#include "corrupt/spread_test.h"
#include "corrupt/test_ahead.h"
#include "corrupt/rom_blame.h"
#include "corrupt/survivors.h"
#include "corrupt/crash_map_keeper.h"
#include "corrupt/engine.h"
#include "corrupt/hook.h"
#include "corrupt/core_sound.h"
#include "corrupt/looks.h"
#include "corrupt/picture_chip.h"
#include "corrupt/cast_probe.h"
#include "corrupt/cast_hold.h"
#include "corrupt/steer_probe.h"
#include "corrupt/value_search.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rom_keeper.h"
#include "corrupt/run_control.h"
#include "corrupt/memory_watch.h"
#include "corrupt/memory_map.h"
#include "corrupt/moment.h"
#include "corrupt/cause.h"
#include "corrupt/explore.h"
#include "corrupt/script_engines.h"
#include "corrupt/script_swap.h"
#include "corrupt/words.h"
#include "corrupt/state_vars.h"
#include "corrupt/tables.h"
#include "corrupt/envelope.h"
#include "corrupt/exploration.h"
#include "corrupt/function_body.h"
#include "png_out.h"
#include "corrupt/button_probe.h"
#include "state_diag.h"

#include "snes9x.h"
#include "memmap.h"
#include "cpuexec.h"
#include "ppu.h"
#include "dma.h"
#include "gfx.h"
#include "getset.h"
#include "apu/bapu/snes/snes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <random>
#include <sstream>

using namespace corrupt;

namespace
{

Engine engine;
CoreMemory memory;
MomentRecorder recorder; // idle until --keep feeds it frames
RecordedMemory recorded{ memory, recorder };
RomKeeper rom{ recorded }; // what the engine writes through, as in the app
SnesCoreAccess access;
MomentPlayer player; // --keep's checks play moments back through the frame hook
size_t verified = 0;
size_t mismatched = 0;

void frame_hook()
{
    if (player.playing())
    {
        player.in_hook(memory);
        access.note_frame_start();
        return;
    }
    uint64_t frame_before = engine.status().frame;
    engine.set_notes(take_notes());
    recorder.hook_begin();
    engine.on_frame(rom);
    recorder.hook_end();
    access.note_frame_start();
    // Only this frame's events; the log is bounded, so count from the end.
    for (auto it = engine.event_log().rbegin(); it != engine.event_log().rend() && it->frame > frame_before; ++it)
    {
        if (memory.read(it->write.target, it->write.offset) == it->write.new_value)
            verified++;
        else
            mismatched++;
    }
}

// Starts the engine's run the way the app does: from the clean ROM, with the at_load
// rules applied (and a power cycle, for classic ROM recipes).
void start_run()
{
    RunControl control;
    engine.hold_starts(true);
    engine.set_active(false);
    engine.set_active(true);
    control.between_frames(engine, access, &rom);
    if (!engine.recipe().sounds.empty())
        watch_sound_orders();
    sound_orders().set_swaps(engine.recipe().sounds); // as the app does (#136)
    engine.hold_starts(false);
}

// Whether the run starts with a power cycle, as in the app.
bool classic(const Recipe &recipe)
{
    return recipe.reset_at_start && rom_at_start(recipe);
}

// With `blame` (the default), changed ROM bytes are blamed by use, as in the app: the
// code map tracer marks what the game runs and reads, and the guard reverts those.
int run_guarded(const Recipe &recipe, int frames, bool blame_by_use)
{
    CodeMap map(Memory.CalculatedSize);
    // A code map saved earlier (--codemap's file) gives aimed rules something to aim at.
    if (const char *file = getenv("CORRUPT_CODEMAP"))
    {
        std::ifstream in(file, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string error;
        auto loaded = decode_code_map(bytes, error);
        if (loaded && map.merge(*loaded))
            printf("codemap  %zu code bytes known from %s\n", map.coverage().code, file);
        else
            printf("codemap  %s not used: %s\n", file, error.empty() ? "another ROM size" : error.c_str());
    }
    std::vector<uint8_t> aim_flags;
    engine.set_code_flags([&] {
        aim_flags = map.flags();
        for (auto &f : aim_flags)
            f &= codeflag::All;
        return std::span<const uint8_t>(aim_flags);
    });
    // Rules on functions need the call graph: what 30 s of the clean game call, then back.
    std::vector<Function> functions;
    if (std::any_of(recipe.rules.begin(), recipe.rules.end(), [](const Rule &r) { return is_function_op(r.op.type); }))
    {
        auto here = headless::save_state();
        CallKeeper calls;
        RomTracer learn;
        if (learn.start(map, nullptr, &calls.mine()))
            for (int i = 0; i < 1800; i++)
            {
                headless::run_frames(1);
                calls.end_frame();
            }
        learn.stop();
        headless::load_state(here);
        functions = calls.functions();
        engine.set_functions([&] { return functions; });
        printf("learned  %zu functions\n", functions.size());
        if (picks_showing(recipe))
            engine.set_showing([entries = showing_here(access, functions)] { return entries; });
    }
    CrashMapKeeper keeper; // what rules that avoid dangerous places learn, as in the app
    RomTracer tracer;
    RomBlame blame(rom); // before the run starts, so it sees the at_load changes
    if (blame_by_use && tracer.start(map))
    {
        blame.attach(map.data(), map.size());
        blame.set_policy(recipe.rom_policy.value_or(RomPolicy::Revert), recipe.seed);
    }
    CrashGuard guard;
    if (blame.active())
        guard.set_byte_blame(&blame);
    if (!getenv("CORRUPT_OWN_OFF")) // the recipe's changes: a crash they cause goes back to before them
        blame.set_changes(recipe.changes);
    guard.set_policy(recipe.crash_policy.value_or(PolicyKind::Reroll));
    guard.set_detector_config(recipe.crash_detection.value_or(DetectorConfig{}));
    int journal_lines = 0;
    guard.on_journal = [&](const JournalEntry &) { journal_lines++; };

    engine.set_recipe(recipe);
    start_run();
    printf("rom      %zu bytes changed at the start%s\n", rom.changed(), classic(recipe) ? ", then a power cycle" : "");
    printf("blame    %s\n", blame.active() ? "by use (the code map tracer is on)" : "rules only");
    guard.between_frames(engine, access); // the run's first checkpoint, at its start, as in the app
    S9xCorruptFrameHook = &frame_hook;
    int caught = 0, gave_up = 0, played = 0;
    size_t acted = 0, survivors = 0;
    int moving = 0, nmi_on = 0; // is the game alive: a changing picture, the frame interrupt on
    uint64_t last_picture = 0;
    // CORRUPT_PRESS=<hotkey>@<frame>: press a hotkey then, as a player turning a kept change on.
    int press_key = 0, press_at = -1;
    if (const char *p = getenv("CORRUPT_PRESS"))
        sscanf(p, "%d@%d", &press_key, &press_at);
    for (int i = 0; i < frames; i++)
    {
        if (i == press_at)
            engine.press_hotkey(press_key);
        headless::run_frames(1);
        played++;
        auto signals = access.sample();
        if (signals.picture_valid && signals.picture_hash != last_picture)
            moving++;
        if (signals.picture_valid)
            last_picture = signals.picture_hash;
        nmi_on += signals.nmi_enabled;
        blame.collect(engine.current_frame());
        keeper.observe(engine.event_log(), engine.current_frame());
        auto out = guard.between_frames(engine, access);
        rom.after_guard(out);
        survivors += blame.take_survivals().size();
        if (out.kind == GuardOutcome::Nothing)
            continue;
        caught++;
        if (keeper.crashed(out))
            engine.set_hot_mask(keeper.hot_mask());
        acted += out.rom_blamed.size();
        gave_up += out.kind == GuardOutcome::GaveUp;
        printf("  call %5d  %s\n", i + 1, out.summary.c_str());
        if (out.kind == GuardOutcome::GaveUp)
            break;
    }
    S9xCorruptFrameHook = nullptr;
    printf("guard    %d crashes caught, %d gave up, engine %s, %d journal lines\n", caught, gave_up,
           engine.active() ? "still active" : "off", journal_lines);
    printf("rom      %zu bytes changed at the end, %zu of them used by the game; %zu blamed and fixed, %zu survived 15 s of use\n",
           rom.changed(), blame.used(), acted, survivors);
    printf("played   %d of %d frames before %s; the picture changed in %d, the frame interrupt was on in %d\n", played,
           frames, gave_up ? "giving up" : "the end", moving, nmi_on);
    if (tracer.tracing())
        printf("codemap  %zu code bytes seen\n", map.coverage().code);
    if (const uint8_t *now = memory.data(Target::ROM))
    {
        auto list = find_survivors(blame, rom.clean(), { now, memory.size(Target::ROM) }, map.flags(),
                                   SnesCoreAccess::rom_addresses());
        printf("survive  %zu changed bytes used in %u+ frames with no crash after\n", list.size(), kSurvivorFrames);
        for (size_t i = 0; i < list.size() && i < 8; i++)
        {
            auto &v = list[i];
            printf("  %06X  %02X -> %02X  %6u frames  %s%s%s\n", v.address.value_or(v.offset), v.was, v.now,
                   v.frames_used, v.before.c_str(), v.before.empty() ? "data" : " -> ", v.after.c_str());
        }
    }
    tracer.stop();
    engine.set_code_flags({});
    engine.set_functions({});
    printf("reboots  %u seen by the reset watch (rolled-back ones included)\n", access.sample().reboots);
    printf("writes   %zu verified in emulator memory, %zu mismatched\n", verified, mismatched);
    return mismatched == 0 ? 0 : 1;
}

std::vector<std::vector<uint8_t>> snapshot_targets();

// One guarded run that also learns a crash map. Returns crashes caught. With a fixed mask,
// the rules avoid that instead of what the keeper learns.
// With probes, it also counts the logged writes that land in each probe mask.
struct Probe
{
    const HotMask *mask = nullptr;
    size_t hits = 0;
};

int guarded_learning(const Recipe &recipe, int frames, CrashMapKeeper &keeper, bool &gave_up,
                     const HotMask *fixed = nullptr, std::vector<Probe> *probes = nullptr, size_t *writes = nullptr)
{
    CrashGuard guard;
    guard.set_policy(recipe.crash_policy.value_or(PolicyKind::Reroll));
    guard.set_detector_config(recipe.crash_detection.value_or(DetectorConfig{}));
    engine.set_recipe(recipe);
    engine.set_hot_mask(fixed ? *fixed : keeper.hot_mask());
    engine.set_active(true);
    S9xCorruptFrameHook = &frame_hook;
    int caught = 0;
    gave_up = false;
    for (int i = 0; i < frames && !gave_up; i++)
    {
        headless::run_frames(1);
        keeper.observe(engine.event_log(), engine.current_frame());
        if (writes)
            for (auto it = engine.event_log().rbegin();
                 it != engine.event_log().rend() && it->frame == engine.current_frame(); ++it)
            {
                ++*writes;
                for (auto &p : *probes)
                    if (p.mask->is_hot(it->write.target, it->write.offset))
                    {
                        p.hits++;
                        if (getenv("CORRUPT_LEARN_VERBOSE") && fixed && fixed->empty() && &p == &probes->front())
                            printf("    frame %llu: plain writes %s %s = %02X, which learned skips\n",
                                   (unsigned long long)it->frame, target_name(it->write.target),
                                   hex(it->write.offset).c_str(), it->write.new_value);
                    }
            }
        auto out = guard.between_frames(engine, access);
        if (out.kind == GuardOutcome::Nothing)
            continue;
        caught++;
        gave_up = out.kind == GuardOutcome::GaveUp;
        if (getenv("CORRUPT_LEARN_VERBOSE"))
            printf("    frame %llu: %s, back to %llu\n", (unsigned long long)engine.current_frame(),
                   out.summary.c_str(), (unsigned long long)out.restored_frame);
        if (keeper.crashed(out) && !fixed)
            engine.set_hot_mask(keeper.hot_mask());
    }
    S9xCorruptFrameHook = nullptr;
    engine.set_active(false);
    return caught;
}

// --learn: play the recipe guarded for five sessions (seeds) while learning a crash map,
// then, as a fair test, three other seeds from the same start with and without every
// rule avoiding what was learned.
int run_learning(const Recipe &recipe, int frames, int held, int from)
{
    auto start = headless::save_state();
    CrashMapKeeper first;
    bool gave_up = false;
    // Several sessions' worth, the way the map builds up over time.
    for (uint64_t seed : { recipe.seed, 101ull, 202ull, 303ull, 404ull })
    {
        headless::load_state(start);
        Recipe learning = recipe;
        learning.seed = seed;
        CrashMaps so_far;
        so_far.mine = first.mine();
        first.reset(so_far);
        int crashes = guarded_learning(learning, frames, first, gave_up);
        printf("learn    seed %-4llu %d crashes%s; %zu hot blocks so far\n", (unsigned long long)seed, crashes,
               gave_up ? " (gave up)" : "", first.hot_blocks());
    }
    for (auto t : kAllTargets)
    {
        std::vector<std::pair<uint32_t, BlockCounts>> blocks(first.combined().blocks(t).begin(),
                                                             first.combined().blocks(t).end());
        if (blocks.empty())
            continue;
        size_t crashed = 0, hot = 0, crashes = 0, survivals = 0;
        for (auto &[b, c] : blocks)
        {
            crashed += c.crashes > 0;
            hot += first.combined().hot_in(t, c);
            crashes += c.crashes;
            survivals += c.survivals;
        }
        printf("  %-5s %zu blocks seen, %zu in a crash window, %zu hot; overall crash rate %.2f\n", target_name(t),
               blocks.size(), crashed, hot, double(crashes) / double(std::max<size_t>(1, crashes + survivals)));
        std::sort(blocks.begin(), blocks.end(), [](auto &a, auto &b) {
            return CrashMap::danger_of(a.second) > CrashMap::danger_of(b.second);
        });
        for (size_t i = 0; i < blocks.size() && i < 8 && blocks[i].second.crashes; i++)
            printf("    %s  %u crashes, %u survivals, danger %.2f%s\n", hex(blocks[i].first).c_str(),
                   blocks[i].second.crashes, blocks[i].second.survivals, CrashMap::danger_of(blocks[i].second),
                   first.combined().hot_in(t, blocks[i].second) ? "  HOT" : "");
    }

    // Fair test: other seeds (so other writes than the ones learned from), each played from
    // the same start three ways: plain, avoiding the learned hot blocks, and, as a control,
    // avoiding as many blocks picked at random from the ones the rules wrote. Both masks stay
    // fixed during the test, so it measures what was learned. If random does as well as
    // learned, the map learned nothing.
    HotMask learned = first.hot_mask();
    std::vector<std::pair<Target, uint32_t>> cool;
    for (auto t : kAllTargets)
        for (auto &[b, c] : first.combined().blocks(t))
            if (!first.combined().hot_in(t, c))
                cool.push_back({ t, b });
    std::sort(cool.begin(), cool.end());
    size_t hot_count = first.hot_blocks();

    int totals[3] = {}, learned_better = 0, learned_worse = 0;
    for (int i = from; i < from + held; i++)
    {
        uint64_t seed = 11ull * (i + 1);
        std::mt19937_64 pick(seed);
        auto shuffled = cool;
        std::shuffle(shuffled.begin(), shuffled.end(), pick);
        HotMask random;
        for (size_t k = 0; k < hot_count && k < shuffled.size(); k++)
            random.add_block(shuffled[k].first, shuffled[k].second);

        Recipe plain = recipe;
        plain.seed = seed;
        Recipe avoiding = plain;
        for (auto &r : avoiding.rules)
            r.avoid_hot = true;
        int crashes[3];
        const HotMask *masks[3] = { nullptr, &learned, &random };
        std::vector<Probe> probes = { { &learned }, { &random } }; // counted in every arm; printed for plain
        size_t writes[3] = {};
        for (int arm = 0; arm < 3; arm++)
        {
            headless::load_state(start);
            CrashMapKeeper keeper;
            HotMask none;
            crashes[arm] = guarded_learning(arm ? avoiding : plain, frames, keeper, gave_up, arm ? masks[arm] : &none,
                                            &probes, &writes[arm]);
            totals[arm] += crashes[arm];
        }
        printf("seed %-3llu %2d crashes plain, %2d avoiding learned, %2d avoiding random; writes %zu / %zu / %zu\n",
               (unsigned long long)seed, crashes[0], crashes[1], crashes[2], writes[0], writes[1], writes[2]);
        learned_better += crashes[1] < crashes[0];
        learned_worse += crashes[1] > crashes[0];
    }
    printf("total    %d crashes plain, %d avoiding the %zu learned blocks, %d avoiding %zu random ones\n",
           totals[0], totals[1], hot_count, totals[2], hot_count);
    printf("         learned beat plain on %d of %d seeds, lost on %d\n", learned_better, held, learned_worse);
    return 0;
}

int run_replay(const Recipe &recipe, int frames)
{
    RunControl control;
    engine.hold_starts(true);
    engine.set_recipe(recipe);
    engine.set_active(true);
    S9xCorruptFrameHook = &frame_hook;
    auto step = [&](int n) {
        for (int i = 0; i < n; i++)
        {
            headless::run_frames(1);
            control.between_frames(engine, access);
        }
    };

    step(1);
    auto anchor = control.anchor();
    step(frames);
    auto first = snapshot_targets();
    auto first_picture = headless::frame_hash();
    auto first_firings = engine.status().firings;

    step(frames / 2 + 17); // play on, somewhere else
    control.request_start_from(anchor);
    engine.reroll(recipe.seed);
    step(1);
    bool loaded = control.anchor_is_from_saved();
    step(frames);
    auto second = snapshot_targets();
    S9xCorruptFrameHook = nullptr;

    printf("replay   moment of %zu bytes, %s\n", anchor.size(), loaded ? "loaded" : "NOT loaded");
    printf("engine   %llu firings first run, %llu second\n", (unsigned long long)first_firings,
           (unsigned long long)engine.status().firings);
    bool same = loaded && first_firings == engine.status().firings;
    for (size_t t = 0; t < kTargetCount; t++)
    {
        size_t diff = 0;
        for (size_t i = 0; i < first[t].size(); i++)
            diff += first[t][i] != second[t][i];
        same = same && diff == 0;
        printf("  %-6s %6zu bytes differ between the two runs\n", target_name(kAllTargets[t]), diff);
    }
    bool same_picture = headless::frame_hash() == first_picture;
    printf("picture  %s\n", same_picture ? "identical" : "DIFFERENT");
    printf("result   %s\n", same && same_picture ? "replayed exactly" : "did NOT replay exactly");
    return same && same_picture ? 0 : 1;
}

std::vector<std::vector<uint8_t>> snapshot_targets()
{
    std::vector<std::vector<uint8_t>> out;
    for (auto t : kAllTargets)
    {
        std::vector<uint8_t> bytes(memory.size(t));
        for (uint32_t i = 0; i < bytes.size(); i++)
            bytes[i] = memory.read(t, i);
        out.push_back(std::move(bytes));
    }
    return out;
}

int run_access(int frames, const char *dir)
{
    std::vector<uint64_t> reads(0x20000), writes(0x20000);
    {
        WramAccessCounter counter;
        MemoryWatch unused; // take() hands the counts to a watch; sum them here instead
        counter.start();
        for (int f = 0; f < frames; f++)
        {
            headless::run_frames(1);
            for (uint32_t i = 0; i < 0x20000; i++)
            {
                reads[i] += S9xWramReads[i];
                writes[i] += S9xWramWrites[i];
            }
            counter.take(unused); // starts the counts over
        }
    }
    auto all = snapshot_targets();
    auto &wram = all[size_t(Target::WRAM)];
    std::vector<std::pair<Target, CopyRun>> copies;
    for (auto t : { Target::OAM, Target::CGRAM })
        for (auto &run : find_copies(wram, all[size_t(t)], 32))
            copies.push_back({ t, run });
    auto copy_of = [&](uint32_t block) -> std::string {
        for (auto &[t, run] : copies)
            if (block + 15 >= run.haystack_offset && block < run.haystack_offset + run.length)
                return std::string("  (copy of ") + target_name(t) + ")";
        return "";
    };

    uint64_t total_reads = 0, total_writes = 0;
    size_t read_only = 0, write_only = 0, both = 0, untouched = 0;
    for (uint32_t i = 0; i < 0x20000; i++)
    {
        total_reads += reads[i];
        total_writes += writes[i];
        read_only += reads[i] && !writes[i];
        write_only += writes[i] && !reads[i];
        both += reads[i] && writes[i];
        untouched += !reads[i] && !writes[i];
    }
    printf("access   %d frames: %.0f reads and %.0f writes of WRAM a frame\n", frames, double(total_reads) / frames,
           double(total_writes) / frames);
    printf("bytes    %zu read and written, %zu only read, %zu only written, %zu untouched\n", both, read_only,
           write_only, untouched);
    for (auto [name, counts] : { std::pair{ "reads", &reads }, std::pair{ "writes", &writes } })
    {
        std::vector<std::pair<uint32_t, uint64_t>> blocks;
        for (uint32_t b = 0; b < 0x20000; b += 16)
        {
            uint64_t n = 0;
            for (uint32_t i = b; i < b + 16; i++)
                n += (*counts)[i];
            if (n)
                blocks.push_back({ b, n });
        }
        std::sort(blocks.begin(), blocks.end(), [](auto &a, auto &b) { return a.second > b.second; });
        printf("busiest  %s, per 16-byte block:\n", name);
        for (size_t i = 0; i < blocks.size() && i < 12; i++)
            printf("  %s  %9.1f a frame%s\n", hex(blocks[i].first).c_str(), double(blocks[i].second) / frames,
                   copy_of(blocks[i].first).c_str());
    }
    if (dir)
    {
        auto write = [&](const char *name, const void *data, size_t bytes) {
            std::string path = std::string(dir) + "/" + name;
            std::ofstream out(path, std::ios::binary);
            out.write(static_cast<const char *>(data), std::streamsize(bytes));
            printf("dump     %s\n", path.c_str());
        };
        std::vector<float> r(0x20000), w(0x20000);
        for (size_t i = 0; i < r.size(); i++)
        {
            r[i] = float(double(reads[i]) / frames);
            w[i] = float(double(writes[i]) / frames);
        }
        write("wram.bin", wram.data(), wram.size());
        write("wram.reads.f32", r.data(), r.size() * sizeof(float));
        write("wram.writes.f32", w.data(), w.size() * sizeof(float));
    }
    for (auto &[t, run] : copies)
    {
        uint64_t n = 0;
        for (uint32_t i = run.haystack_offset; i < run.haystack_offset + run.length; i++)
            n += reads[i];
        printf("copy     wram %s..%s of %s: read %.2f times a byte a frame\n", hex(run.haystack_offset).c_str(),
               hex(run.haystack_offset + run.length - 1).c_str(), target_name(t), double(n) / run.length / frames);
    }
    return 0;
}

int run_codemap(int frames, const char *file)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    RomTracer tracer;
    DerailWatch derails;
    auto timed = [&](bool traced, bool watched = false) {
        headless::load_state(start);
        if (traced && !tracer.start(map))
            return -1.0;
        if (watched)
            tracer.watch_derails(&derails);
        auto t0 = std::chrono::steady_clock::now();
        headless::run_frames(frames);
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        tracer.stop();
        return frames / s;
    };
    double plain = 0, traced = 0, watched = 0;
    for (int round = 0; round < 2; round++)
    {
        plain = std::max(plain, timed(false));
        traced = std::max(traced, timed(true));
        watched = std::max(watched, timed(true, true));
    }
    if (traced < 0)
    {
        fprintf(stderr, "the tracer didn't start\n");
        return 1;
    }
    printf("speed    %.0f fps plain, %.0f fps traced: tracing costs %.1f%%\n", plain, traced,
           100.0 * (plain / traced - 1.0));
    printf("         %.0f fps traced with the instant revert's watch on: %.1f%% more\n", watched,
           100.0 * (traced / watched - 1.0));

    auto c = map.coverage();
    auto pct = [&](size_t n) { return 100.0 * double(n) / double(c.size); };
    printf("coverage %zu bytes of ROM: code %zu (%.2f%%: %zu opcodes, %zu operands), data %zu (%.2f%%), dma %zu (%.2f%%)\n",
           c.size, c.code, pct(c.code), c.opcode, c.operand, c.data, pct(c.data), c.dma, pct(c.dma));
    printf("widths   %zu code bytes ran both 8- and 16-bit\n", c.both_widths);

    auto where = SnesCoreAccess::rom_addresses();
    std::vector<std::pair<uint32_t, size_t>> banks; // ROM offset of each 64 KB, code bytes in it
    for (uint32_t b = 0; b < map.size(); b += 0x10000)
    {
        size_t n = 0;
        for (uint32_t i = b; i < std::min<size_t>(map.size(), b + 0x10000); i++)
            n += (map.at(i) & codeflag::Code) != 0;
        if (n)
            banks.push_back({ b, n });
    }
    std::sort(banks.begin(), banks.end(), [](auto &a, auto &b) { return a.second > b.second; });
    printf("banks    with the most code (ROM offset, CPU address):\n");
    for (size_t i = 0; i < banks.size() && i < 8; i++)
    {
        auto at = where.cpu_address(banks[i].first);
        printf("  %s  %s  %zu code bytes\n", hex(banks[i].first).c_str(),
               at ? hex(*at).c_str() : "unmapped", banks[i].second);
    }
    std::span<const uint8_t> bytes(Memory.ROM, Memory.CalculatedSize);
    printf("sample   the first instructions found:\n");
    int shown = 0;
    for (uint32_t i = 0; i < map.size() && shown < 8; i++)
        if (map.at(i) & codeflag::Opcode)
            if (auto in = instruction_at(bytes, map, i, where))
            {
                printf("  %s  %-14s %s%s\n", in->address ? hex(*in->address).c_str() : hex(i).c_str(),
                       in->text.c_str(), class_name(in->cls), in->both_widths ? "  (both widths)" : "");
                shown++;
            }
    if (file)
    {
        auto encoded = encode_code_map(map);
        std::ofstream out(file, std::ios::binary);
        out.write(encoded.data(), std::streamsize(encoded.size()));
        printf("wrote    %s (%zu bytes)\n", file, encoded.size());
    }
    return 0;
}

// --calls: what call noting costs (the code map and jumps, then calls too), then a run of
// `frames` with the call graph (#26): functions found after 10 s, 1 min and 5 min, how they
// are called, how many run in nearly every frame, and the busiest.
int run_calls(int frames)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    JumpLog jumps;
    CallKeeper calls;
    RomTracer tracer;
    auto timed = [&](bool with_calls) {
        headless::load_state(start);
        map = CodeMap(Memory.CalculatedSize);
        jumps.clear();
        calls.reset();
        if (!tracer.start(map, &jumps, with_calls ? &calls.mine() : nullptr))
            return -1.0;
        int n = std::min(frames, 1800);
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < n; i++)
        {
            headless::run_frames(1);
            calls.end_frame();
        }
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        tracer.stop();
        return n / s;
    };
    double fps[2] = { 0, 0 };
    for (int round = 0; round < 2; round++)
        for (int how = 0; how < 2; how++)
            fps[how] = std::max(fps[how], timed(how == 1));
    if (fps[1] < 0)
    {
        fprintf(stderr, "the tracer didn't start\n");
        return 1;
    }
    printf("speed    %.0f fps with the code map and jumps, %.0f with calls too (%.1f%%)\n", fps[0], fps[1],
           100.0 * (fps[0] / fps[1] - 1.0));

    headless::load_state(start);
    map = CodeMap(Memory.CalculatedSize);
    calls.reset();
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    auto report = [&](int f) {
        auto fs = calls.functions();
        size_t types[4] = {}, every = 0;
        for (auto &fn : fs)
        {
            types[int(fn.type)]++;
            every += fn.frames * 10 >= uint64_t(f) * 9;
        }
        printf("%5.0f s  %4zu functions (%zu near, %zu long, %zu mixed), %zu called in 90%%+ of frames, %zu call sites\n",
               f / 60.0, fs.size(), types[1], types[2], types[3], every, calls.mine().size());
    };
    for (int f = 1; f <= frames; f++)
    {
        headless::run_frames(1);
        calls.end_frame();
        if (f == 600 || f == 3600 || f == 18000 || f == frames)
            report(f);
    }
    tracer.stop();
    auto where = SnesCoreAccess::rom_addresses();
    auto fs = busiest(calls.functions(), 0);
    std::sort(fs.begin(), fs.end(), [](const Function &a, const Function &b) { return a.frames > b.frames; });
    printf("busiest  (frames called in, calls, callers)\n");
    for (size_t i = 0; i < fs.size() && i < 12; i++)
        printf("         $%06X %-5s %6llu %8u %3u\n", where.cpu_address(fs[i].entry).value_or(0), fs[i].type == CallType::Near ? "near" : "long",
               (unsigned long long)fs[i].frames, fs[i].calls, fs[i].callers);
    return 0;
}

// --bodies: learn for `frames` (the code map and the call graph), then each function's body
// (#58): how many have one, their sizes, how much of the code they cover, how long finding them
// takes, and what guards would cost (the 10 busiest, shallow and deep).
int run_bodies(int frames)
{
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    RomTracer tracer;
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    for (int f = 0; f < frames; f++)
    {
        headless::run_frames(1);
        calls.end_frame();
    }
    tracer.stop();
    auto where = SnesCoreAccess::rom_addresses();
    auto fs = calls.functions();
    std::vector<uint8_t> rom(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
    auto t0 = std::chrono::steady_clock::now();
    auto bodies = function_bodies(rom, map.flags(), fs, where);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    std::vector<size_t> sizes;
    size_t empty = 0, truncated = 0, open = 0, pieces = 0;
    std::vector<bool> covered(rom.size(), false);
    for (auto &[entry, b] : bodies)
    {
        if (b.code.empty())
        {
            empty++;
            continue;
        }
        sizes.push_back(b.bytes);
        truncated += b.truncated;
        open += b.open_ended;
        auto runs = b.runs();
        pieces += runs.size();
        for (auto &[first, last] : runs)
            for (uint32_t o = first; o <= last; o++)
                covered[o] = true;
    }
    if (getenv("CORRUPT_BODIES_VERBOSE")) // a few busy ones, instruction by instruction
        for (size_t i = 0; i < fs.size() && i < 8; i++)
        {
            auto &b = bodies.at(fs[i].entry);
            printf("  $%06X %zu B:", where.cpu_address(b.entry).value_or(0), b.bytes);
            for (auto &in : b.code)
            {
                auto d = instruction_at(rom, map.flags(), in.at, where);
                printf(" [%06X %s]", in.at, d ? d->text.c_str() : "?");
            }
            uint32_t end = b.code.empty() ? b.entry : b.code.back().at + b.code.back().length;
            printf("  next %06X flags %02X\n", end, map.at(end));
        }
    std::sort(sizes.begin(), sizes.end());
    size_t code = map.coverage().code, in_bodies = 0;
    for (size_t o = 0; o < rom.size(); o++)
        in_bodies += covered[o] && (map.at(o) & codeflag::Code);
    auto pct = [&](size_t n) { return sizes.empty() ? 0 : sizes[std::min(sizes.size() - 1, sizes.size() * n / 100)]; };
    printf("bodies   %zu functions, %zu with a body (%zu not known as code), found in %.1f ms\n", fs.size(), sizes.size(),
           empty, ms);
    printf("sizes    median %zu B, 90%% %zu B, largest %zu B; %.1f pieces each; %zu truncated at 4 KB, %zu leave "
           "through a table\n",
           pct(50), pct(90), sizes.empty() ? 0 : sizes.back(), sizes.empty() ? 0.0 : double(pieces) / sizes.size(),
           truncated, open);
    printf("cover    %zu of %zu code bytes the map knows are in some function's body (%.0f%%)\n", in_bodies, code,
           code ? 100.0 * in_bodies / code : 0.0);
    auto log = calls.combined();
    auto busy = busiest(fs, 10);
    std::vector<InPlay> shallow, deep;
    for (auto &f : busy)
    {
        shallow.push_back({ f.entry, false });
        deep.push_back({ f.entry, true });
    }
    t0 = std::chrono::steady_clock::now();
    auto deep_mask = guard_mask(deep, bodies, &log);
    double guard_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    printf("guards   the 10 busiest: %zu bytes shallow, %zu with what they call (%.1f ms)\n",
           guard_mask(shallow, bodies, &log).count(Target::ROM), deep_mask.count(Target::ROM), guard_ms);
    return 0;
}

int run_jumps(int frames, const char *file)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    JumpLog log;
    RomTracer tracer;
    auto timed = [&](int how) { // 0 plain, 1 the map, 2 the map and jumps
        headless::load_state(start);
        if (how)
        {
            map = CodeMap(Memory.CalculatedSize);
            log.clear();
            if (!tracer.start(map, how == 2 ? &log : nullptr))
                return -1.0;
        }
        auto t0 = std::chrono::steady_clock::now();
        headless::run_frames(frames);
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        tracer.stop();
        return frames / s;
    };
    double fps[3] = { 0, 0, 0 };
    for (int round = 0; round < 2; round++)
        for (int how = 0; how < 3; how++)
            fps[how] = std::max(fps[how], timed(how));
    if (fps[2] < 0)
    {
        fprintf(stderr, "the tracer didn't start\n");
        return 1;
    }
    printf("speed    %.0f fps plain, %.0f with the code map (%.1f%%), %.0f with jumps too (%.1f%%)\n", fps[0], fps[1],
           100.0 * (fps[0] / fps[1] - 1.0), fps[2], 100.0 * (fps[0] / fps[2] - 1.0));

    size_t direct = 0, through = 0;
    std::vector<uint32_t> sites;
    for (auto &[key, seen] : log.all())
    {
        (key.entry != kNoEntry ? direct : through)++;
        sites.push_back(key.site);
    }
    std::sort(sites.begin(), sites.end());
    sites.erase(std::unique(sites.begin(), sites.end()), sites.end());
    printf("jumps    %zu distinct at %zu sites: %zu through a ROM pointer, %zu through RAM\n", log.size(), sites.size(),
           direct, through);

    std::span<const uint8_t> rom(Memory.ROM, Memory.CalculatedSize);
    auto offsets = SnesCoreAccess::rom_offsets();
    auto found = find_jump_tables(log, rom, map.flags(), offsets);
    size_t n[2] = {}, seen[2] = {}, likely[2] = {};
    for (auto &t : found.tables)
    {
        int k = t.kind == JumpKind::Direct ? 0 : 1;
        n[k]++;
        seen[k] += t.seen();
        likely[k] += t.likely();
    }
    printf("tables   %zu direct (%zu entries seen, %zu likely), %zu through RAM (%zu seen, %zu likely)\n", n[0], seen[0],
           likely[0], n[1], seen[1], likely[1]);
    printf("         %zu jumps through RAM no table explains, %zu ambiguous\n", found.pointer_jumps, found.ambiguous);
    size_t swappable = 0;
    for (auto &t : found.tables)
        swappable += t.swappable();
    printf("swap     %zu tables have something to swap with (2+ seen, or seen and likely)\n", swappable);

    auto where = SnesCoreAccess::rom_addresses();
    auto order = found.tables;
    auto hits = [](const JumpTable &t) {
        uint64_t h = 0;
        for (auto &e : t.entries)
            h += e.hits;
        return h;
    };
    std::sort(order.begin(), order.end(), [&](auto &a, auto &b) { return hits(a) > hits(b); });
    printf("busiest  tables (site, instruction, kind, table, entries seen + likely, targets):\n");
    for (size_t i = 0; i < order.size() && i < 15; i++)
    {
        auto &t = order[i];
        auto in = instruction_at(rom, map, t.site, where);
        auto at = where.cpu_address(t.site);
        auto table_at = where.cpu_address(t.first());
        std::string targets;
        int shown = 0;
        for (auto &e : t.entries)
            if (e.seen && shown++ < 4)
                targets += " " + hex(e.target);
        printf("  %s  %-16s %-11s %s x%d  %zu + %zu  %llu hits ->%s%s\n", at ? hex(*at).c_str() : hex(t.site).c_str(),
               in ? in->text.c_str() : "?", t.kind == JumpKind::Direct ? "direct" : "through RAM",
               table_at ? hex(*table_at).c_str() : hex(t.first()).c_str(), t.stride, t.seen(), t.likely(),
               (unsigned long long)hits(t), targets.c_str(), t.seen() > 4 ? " ..." : "");
    }
    if (file)
    {
        auto encoded = encode_jump_log(log, Memory.CalculatedSize);
        std::ofstream out(file, std::ios::binary);
        out.write(encoded.data(), std::streamsize(encoded.size()));
        printf("wrote    %s (%zu bytes)\n", file, encoded.size());
    }
    return 0;
}

struct ArmResult
{
    int running = 0;   // the CPU not stopped, no reboot, some sign of life in the last 5 s
    int alive = 0;     // ...and the picture still changing at the end
    int used = 0;      // runs where the game read a changed entry
    int differed = 0;  // runs whose last picture differs from the clean run's
};

// One unguarded run from a power cycle: is the game alive at the end, did it read `entries`.
bool run_alive(int frames, const std::vector<uint32_t> &entries, bool &used, uint64_t &last_picture, bool &running)
{
    access.reset_console();
    CodeMap seen(Memory.CalculatedSize);
    RomTracer tracer;
    tracer.start(seen);
    uint64_t picture = 0;
    int moving_late = 0, nmi_late = 0;
    uint32_t reboots = access.sample().reboots;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        auto signals = access.sample();
        if (signals.picture_valid && signals.picture_hash != picture && i >= frames - 300)
            moving_late++;
        if (signals.nmi_enabled && i >= frames - 300)
            nmi_late++;
        if (signals.picture_valid)
            picture = signals.picture_hash;
    }
    tracer.stop();
    auto end = access.sample();
    used = false;
    for (auto o : entries)
        used |= (seen.at(o) & (codeflag::Data | codeflag::Code)) != 0;
    last_picture = picture;
    // Some games (Pocky & Rocky) keep the frame interrupt off and time frames otherwise, so
    // either sign of life in the last 5 s will do.
    running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
    return running && moving_late >= 3;
}

int run_swaps(int frames, int seeds, int count)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    JumpLog log;
    RomTracer tracer;
    if (!tracer.start(map, &log))
        return 1;
    access.reset_console(); // learn from a boot, as the swapped runs will start
    headless::run_frames(frames);
    tracer.stop();
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    auto found = find_jump_tables(log, clean, map.flags(), SnesCoreAccess::rom_offsets());
    auto slots = swap_slots(found.tables, 0, uint32_t(clean.size() - 1), false);
    printf("tables   %zu found, %zu entries to swap, %d seeds of %d entries, %d frames each\n", found.tables.size(),
           slots.size(), seeds, count, frames);
    if (slots.empty())
        return 1;

    ArmResult swap, random, plain;
    for (int seed = 1; seed <= seeds; seed++)
    {
        Rng pick_rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL);
        std::vector<uint32_t> picks;
        for (int i = 0; i < count && picks.size() < slots.size(); i++)
        {
            auto p = uint32_t(pick_rng.range(0, int64_t(slots.size()) - 1));
            if (std::find(picks.begin(), picks.end(), p) == picks.end())
                picks.push_back(p);
        }
        std::vector<uint32_t> entries;
        for (auto p : picks)
            for (int i = 0; i < slots[p].stride; i++)
                entries.push_back(slots[p].offset + uint32_t(i));

        uint64_t clean_picture = 0;
        for (int arm = 2; arm >= 0; arm--) // clean first, for the picture to compare with
        {
            headless::load_state(start);
            rom.restore_clean();
            Rng rng{ uint64_t(seed) };
            if (arm == 0)
                apply_pointer_swap(slots, picks, false, rom, rng);
            else if (arm == 1)
                for (auto o : entries)
                    rom.write(Target::ROM, o, uint8_t(rng.range(0, 255)));
            bool used = false, running = false;
            uint64_t picture = 0;
            bool alive = run_alive(frames, entries, used, picture, running);
            if (arm == 2)
                clean_picture = picture;
            auto &r = arm == 0 ? swap : arm == 1 ? random : plain;
            r.alive += alive;
            r.running += running;
            r.used += used;
            r.differed += picture != clean_picture;
            if (getenv("CORRUPT_SWAPS_VERBOSE"))
                printf("  seed %2d %-6s %s%s\n", seed, arm == 0 ? "swap" : arm == 1 ? "random" : "clean",
                       alive ? "moving " : running ? "running" : "dead   ", used ? ", entries read" : "");
        }
    }
    rom.restore_clean();
    auto line = [&](const char *name, const ArmResult &r) {
        printf("%-8s %2d of %d running, %2d of them moving; %2d read a changed entry, %2d ended on another picture than clean\n",
               name, r.running, seeds, r.alive, r.used, r.differed);
    };
    line("swap", swap);
    line("random", random);
    line("clean", plain);
    return 0;
}

// --kill [seeds=10] [count=6]: learns the call graph (and the code map) from `frames` of the
// clean game, then per seed plays `frames` from the warm-up's end three ways, unguarded:
// turning one of the 64 busiest functions off every frames/(count+1) frames (#34), writing a
// random byte over one opcode the map knows at the same moments (the control), and clean; and
// "skips" (#105): `count` of them, others each frame, don't run in that frame. Is
// the game still running and moving at the end, did it run the changed byte, and does its
// last picture differ from the clean run's.
int run_kill(int frames, int seeds, int count)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    RomTracer tracer;
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        calls.end_frame();
    }
    tracer.stop();
    auto functions = busiest(calls.functions(), 64);
    std::vector<uint32_t> opcodes;
    for (uint32_t o = 0; o < map.size(); o++)
        if ((map.at(o) & codeflag::Code) == codeflag::Opcode && !rom.locked_mask().is_hot(Target::ROM, o))
            opcodes.push_back(o);
    printf("learned  %zu functions (picking from the %zu busiest), %zu opcodes; %d seeds, %d changes each, %d frames\n",
           calls.functions().size(), functions.size(), opcodes.size(), seeds, count, frames);
    if (functions.empty() || opcodes.empty())
        return 1;
    int every = frames / (count + 1);
    // Told apart (#107): of the same busiest, the ones the game shows or sounds different without, and
    // goes on (#106), found out at the start.
    std::vector<Function> telling, safe; // safe: all but the ones that stop or crash it
    {
        std::vector<FunctionToTry> asked;
        for (auto &f : functions)
            asked.push_back({ f.entry, { return_byte(f.type) } });
        EffectProbe probe;
        headless::load_state(start);
        if (probe.start(access, asked, { Memory.ROM, size_t(Memory.CalculatedSize) }))
            while (!probe.step(access, { Memory.ROM, size_t(Memory.CalculatedSize) }, {}, 1000000))
                ;
        for (auto &e : probe.effects)
            if (e.kind != FunctionEffect::Freezes && e.kind != FunctionEffect::Crashes)
                safe.push_back(*std::find_if(functions.begin(), functions.end(), [&](const Function &f) { return f.entry == e.entry; }));
        for (auto &e : probe.effects)
            if (e.kind == FunctionEffect::Shows || e.kind == FunctionEffect::Sound)
                telling.push_back(*std::find_if(functions.begin(), functions.end(), [&](const Function &f) { return f.entry == e.entry; }));
        printf("telling  %zu of the %zu busiest\n", telling.size(), functions.size());
    }
    std::vector<Picture> clean_pictures;
    double visible[7] = {};
    int both[7] = {};

    ArmResult kill, random, plain, skips, told, skips_told, skips_safe;
    for (int seed = 1; seed <= seeds; seed++)
    {
        Rng pick_rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL);
        std::vector<uint32_t> killed, bytes;
        for (int i = 0; i < count; i++)
        {
            uint32_t f;
            do
                f = uint32_t(pick_rng.range(0, int64_t(functions.size()) - 1));
            while (functions.size() > size_t(count) &&
                   std::find(killed.begin(), killed.end(), functions[f].entry) != killed.end());
            killed.push_back(functions[f].entry);
            bytes.push_back(opcodes[size_t(pick_rng.range(0, int64_t(opcodes.size()) - 1))]);
        }
        uint64_t clean_picture = 0;
        for (int arm : { 2, 3, 4, 5, 6, 1, 0 }) // clean first, for the picture to compare with
        {
            headless::load_state(start);
            rom.restore_clean();
            Rng rng{ uint64_t(seed) };
            CodeMap seen(Memory.CalculatedSize);
            RomTracer watch;
            watch.start(seen);
            uint64_t picture = 0;
            int moving_late = 0, nmi_late = 0;
            uint32_t reboots = access.sample().reboots;
            std::vector<uint32_t> changed;
            std::vector<uint32_t> skipped;
            if ((arm == 4 && telling.empty()) || (arm == 5 && telling.empty()) || (arm == 6 && safe.empty()))
                continue;
            double apart = 0;
            int looks = 0;
            if (arm == 2)
                clean_pictures.clear();
            for (int i = 0; i < frames; i++)
            {
                if (arm == 3 || arm >= 5) // skipped beats (#105): each frame `count` others don't run
                {
                    for (uint32_t e : skipped)
                        rom.write(Target::ROM, e, rom.clean()[e]);
                    skipped.clear();
                    for (int k = 0; k < count; k++)
                    {
                        auto &from = arm == 3 ? functions : arm == 5 ? telling : safe;
                        auto &f = from[size_t(rng.range(0, int64_t(from.size()) - 1))];
                        rom.write(Target::ROM, f.entry, return_byte(f.type));
                        skipped.push_back(f.entry);
                    }
                }
                else if (i && i % every == 0 && changed.size() < size_t(count))
                {
                    size_t k = changed.size();
                    if (arm == 4)
                    {
                        auto &f = telling[size_t(rng.range(0, int64_t(telling.size()) - 1))];
                        rom.write(Target::ROM, f.entry, return_byte(f.type));
                        changed.push_back(f.entry);
                    }
                    else if (arm == 0)
                    {
                        auto it = std::find_if(functions.begin(), functions.end(),
                                               [&](const Function &f) { return f.entry == killed[k]; });
                        rom.write(Target::ROM, killed[k], return_byte(it->type));
                        changed.push_back(killed[k]);
                    }
                    else if (arm == 1)
                    {
                        rom.write(Target::ROM, bytes[k], uint8_t(rng.range(0, 255)));
                        changed.push_back(bytes[k]);
                    }
                    else
                        changed.push_back(kNoEntry);
                    if (changed.back() != kNoEntry) // "ran" means since its change
                        seen.data()[changed.back()] &= uint8_t(~codeflag::Touched);
                }
                headless::run_frames(1);
                if (i % 30 == 29)
                {
                    Picture pic;
                    access.picture(pic, false);
                    if (arm == 2)
                        clean_pictures.push_back(std::move(pic));
                    else
                        apart += differing_share(clean_pictures[size_t(looks++)], pic);
                }
                auto signals = access.sample();
                if (signals.picture_valid && signals.picture_hash != picture && i >= frames - 300)
                    moving_late++;
                if (signals.nmi_enabled && i >= frames - 300)
                    nmi_late++;
                if (signals.picture_valid)
                    picture = signals.picture_hash;
            }
            watch.stop();
            auto end = access.sample();
            bool used = false;
            for (uint32_t o : changed)
                used |= o != kNoEntry && (seen.at(o) & codeflag::Touched);
            bool running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
            bool alive = running && moving_late >= 3;
            if (arm == 2)
                clean_picture = picture;
            auto &r = arm == 0 ? kill : arm == 1 ? random : arm == 3 ? skips : arm == 4 ? told : arm == 5 ? skips_told : arm == 6 ? skips_safe : plain;
            if (looks)
            {
                visible[arm] += apart / looks > kVisible;
                both[arm] += alive && apart / looks > kVisible;
            }
            r.alive += alive;
            r.running += running;
            r.used += used;
            r.differed += picture != clean_picture;
            if (getenv("CORRUPT_KILL_VERBOSE"))
                printf("  seed %2d %-6s %s%s\n", seed, arm == 0 ? "kill" : arm == 1 ? "random" : arm == 3 ? "skips" : arm == 4 ? "told" : arm >= 5 ? (arm == 5 ? "skiptold" : "skipsafe") : "clean",
                       alive ? "moving " : running ? "running" : "dead   ", used ? ", ran a changed byte" : "");
        }
    }
    rom.restore_clean();
    auto line = [&](const char *name, const ArmResult &r) {
        printf("%-8s %2d of %d running, %2d of them moving; %2d ran a changed byte, %2d ended on another picture than clean\n",
               name, r.running, seeds, r.alive, r.used, r.differed);
    };
    line("kill", kill);
    line("random", random);
    line("skips", skips);
    line("told", told);
    const char *names[] = { "kill", "random", "clean", "skips", "told", "skiptold", "skipsafe" };
    for (int arm : { 0, 4, 1, 3, 5, 6 })
        printf("seen     %-8s %2.0f of %d clearly different from clean, %d of them moving\n", names[arm], visible[arm], seeds, both[arm]);
    line("clean", plain);
    return 0;
}

// --change [seeds] [count]: like --kill, but changing how functions work (#60): every
// frames/(count+1) frames one change (a new number, the opposite branch, or the other half of
// a math pair) in the body of one of the 64 busiest functions, against the same kinds of change
// anywhere in the code the map knows, and a clean run. Unguarded.
int run_change(int frames, int seeds, int count)
{
    auto start = headless::save_state();
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    RomTracer tracer;
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        calls.end_frame();
    }
    tracer.stop();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    // CORRUPT_CHANGE_KIND=number|branch|math: only that kind, to see which keeps a game going.
    const char *only_kind = getenv("CORRUPT_CHANGE_KIND");
    auto wanted_kind = only_kind ? parse_change_kind(only_kind) : std::nullopt;
    auto changeable = [&](std::vector<ChangeOption> os) {
        std::erase_if(os, [&](const ChangeOption &o) {
            if (o.kind != ChangeKind::Number && o.kind != ChangeKind::Branch && o.kind != ChangeKind::Math)
                return true;
            if (wanted_kind && o.kind != *wanted_kind)
                return true;
            for (uint32_t i = 0; i < o.length; i++)
                if (rom.locked_mask().is_hot(Target::ROM, o.at + i))
                    return true;
            return false;
        });
        return os;
    };
    // Inside: the busiest functions' bodies. Anywhere: every instruction the map knows.
    // Low: the inside ones whose value goes somewhere low risk (#77).
    std::vector<ChangeOption> inside, anywhere, low;
    for (auto &f : busiest(calls.functions(), 64))
    {
        auto body = function_body(clean, map.flags(), f.entry, where);
        auto os = changeable(change_options(body, clean, map.flags(), where));
        inside.insert(inside.end(), os.begin(), os.end());
        for (auto &o : os)
            if (risk_of(feed_of(o, body, clean, map.flags(), where).feed) == Risk::Low)
                low.push_back(o);
    }
    std::sort(low.begin(), low.end(), [](auto &a, auto &b) { return a.at < b.at; });
    low.erase(std::unique(low.begin(), low.end(), [](auto &a, auto &b) { return a.at == b.at; }), low.end());
    std::sort(inside.begin(), inside.end(), [](auto &a, auto &b) { return a.at < b.at; });
    inside.erase(std::unique(inside.begin(), inside.end(), [](auto &a, auto &b) { return a.at == b.at; }), inside.end());
    FunctionBody all;
    for (uint32_t o = 0; o < map.size(); o++)
        if (map.at(o) & codeflag::Opcode)
            if (auto in = instruction_at(clean, map.flags(), o, where); in && in->start == o)
                all.code.push_back({ o, uint8_t(in->length), in->both_widths });
    anywhere = changeable(change_options(all, clean, map.flags(), where));
    auto kinds = [](const std::vector<ChangeOption> &os) {
        size_t n[3] = {};
        for (auto &o : os)
            n[o.kind == ChangeKind::Number ? 0 : o.kind == ChangeKind::Branch ? 1 : 2]++;
        return std::to_string(n[0]) + " numbers, " + std::to_string(n[1]) + " branches, " + std::to_string(n[2]) + " math";
    };
    printf("learned  %zu functions; inside the 64 busiest: %s; of them low risk: %s; anywhere: %s; %d seeds, %d "
           "changes each, %d frames\n",
           calls.functions().size(), kinds(inside).c_str(), kinds(low).c_str(), kinds(anywhere).c_str(), seeds, count,
           frames);
    if (inside.empty() || anywhere.empty() || low.empty())
        return 1;
    int every = frames / (count + 1);
    auto bytes_for = [](const ChangeOption &o, Rng &rng) {
        switch (o.kind)
        {
        case ChangeKind::Number: {
            uint32_t v;
            do
                v = uint32_t(rng.range(0, o.width == 2 ? 0xFFFF : 0xFF));
            while (v == o.value);
            return number_bytes(o, v);
        }
        case ChangeKind::Branch: return branch_bytes(o, BranchTo::Opposite);
        default: return math_bytes(o);
        }
    };

    ArmResult in_arm, any_arm, low_arm, plain;
    for (int seed = 1; seed <= seeds; seed++)
    {
        Rng pick_rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL);
        std::vector<ChangeOption> in_picks, any_picks, low_picks;
        for (int i = 0; i < count; i++)
        {
            in_picks.push_back(inside[size_t(pick_rng.range(0, int64_t(inside.size()) - 1))]);
            any_picks.push_back(anywhere[size_t(pick_rng.range(0, int64_t(anywhere.size()) - 1))]);
        }
        Rng low_rng(uint64_t(seed) * 0xD1B54A32D192ED03ULL); // its own draws: the other arms pick as before
        for (int i = 0; i < count; i++)
            low_picks.push_back(low[size_t(low_rng.range(0, int64_t(low.size()) - 1))]);
        uint64_t clean_picture = 0;
        for (int arm = 3; arm >= 0; arm--) // clean first, for the picture to compare with
        {
            headless::load_state(start);
            rom.restore_clean();
            Rng rng{ uint64_t(seed) };
            CodeMap seen(Memory.CalculatedSize);
            RomTracer watch;
            watch.start(seen);
            uint64_t picture = 0;
            int moving_late = 0, nmi_late = 0;
            uint32_t reboots = access.sample().reboots;
            std::vector<uint32_t> changed;
            for (int i = 0; i < frames; i++)
            {
                if (i && i % every == 0 && changed.size() < size_t(count))
                {
                    size_t k = changed.size();
                    if (arm < 3)
                    {
                        auto &o = arm == 0 ? in_picks[k] : arm == 1 ? any_picks[k] : low_picks[k];
                        auto b = bytes_for(o, rng);
                        for (size_t j = 0; j < b.size(); j++)
                            rom.write(Target::ROM, uint32_t(o.at + j), b[j]);
                        changed.push_back(o.at);
                        seen.data()[o.at] &= uint8_t(~codeflag::Touched); // "ran" means since its change
                    }
                    else
                        changed.push_back(kNoEntry);
                }
                headless::run_frames(1);
                auto signals = access.sample();
                if (signals.picture_valid && signals.picture_hash != picture && i >= frames - 300)
                    moving_late++;
                if (signals.nmi_enabled && i >= frames - 300)
                    nmi_late++;
                if (signals.picture_valid)
                    picture = signals.picture_hash;
            }
            watch.stop();
            auto end = access.sample();
            bool used = false;
            for (uint32_t o : changed)
                used |= o != kNoEntry && (seen.at(o) & codeflag::Touched);
            bool running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
            bool alive = running && moving_late >= 3;
            if (arm == 3)
                clean_picture = picture;
            auto &r = arm == 0 ? in_arm : arm == 1 ? any_arm : arm == 2 ? low_arm : plain;
            r.alive += alive;
            r.running += running;
            r.used += used;
            r.differed += picture != clean_picture;
            if (getenv("CORRUPT_KILL_VERBOSE"))
                printf("  seed %2d %-8s %s%s\n", seed, arm == 0 ? "inside" : arm == 1 ? "anywhere" : arm == 2 ? "low risk" : "clean",
                       alive ? "moving " : running ? "running" : "dead   ", used ? ", ran a changed byte" : "");
        }
    }
    rom.restore_clean();
    auto line = [&](const char *name, const ArmResult &r) {
        printf("%-8s %2d of %d running, %2d of them moving; %2d ran a changed byte, %2d ended on another picture than clean\n",
               name, r.running, seeds, r.alive, r.used, r.differed);
    };
    line("inside", in_arm);
    line("anywhere", any_arm);
    line("low risk", low_arm);
    line("clean", plain);
    return 0;
}

// --risk [count] [trial] [kind]: does what a change feeds into (corrupt/change_risk.h) say whether
// the game survives it? Learns `frames` from the warmed-up start, then from that moment tries
// `count` single changes from the 64 busiest functions' bodies (numbers, branches, math,
// skipped calls, a quarter each), one per run of `trial` frames, unguarded, and counts per
// class: still moving, frozen (running but the picture still) or dead. Numbers are tried twice:
// any new value, and nudged (±1, ×2, ÷2). CORRUPT_RISK_TSV=<file> writes one line per run.
// What a run ahead would have seen of one run, frame by frame (--foresee, #78).
struct Trace
{
    std::vector<uint64_t> picture;
    std::vector<uint8_t> nmi, stopped, reboot, runaway;
    int first_use = -1; // the frame the changed bytes first ran (1-based), -1: never
};

// Would a test of `window` frames have called this run a failure? Checks, by name:
// "definite": what #52's run ahead sees (CPU stopped, deadlock, a reboot, 30 frames running
// from I/O or open bus); "still": the picture is one picture for the window's last `hold`
// frames while the clean run's picture changed at least 3 times in them; "still-any": the
// same in any `hold` frames of the window; "nmi": NMI off for the last `hold` frames while
// the clean run's was on in some of them.
bool foresees(const std::string &check, const Trace &t, const Trace &clean, int window, int hold = 60)
{
    int n = std::min<int>(window, int(t.picture.size()));
    if (check == "definite")
    {
        int run = 0;
        for (int i = 0; i < n; i++)
        {
            if (t.stopped[i] || t.reboot[i])
                return true;
            run = t.runaway[i] ? run + 1 : 0;
            if (run >= 30)
                return true;
        }
        return false;
    }
    if (int(t.picture.size()) < window)
        return foresees("definite", t, clean, window); // it stopped early: the CPU did
    auto still_at = [&](int end) { // frames (end-hold, end]
        if (end < hold || end > int(clean.picture.size()))
            return false;
        int clean_changes = 0;
        for (int i = end - hold + 1; i < end; i++)
        {
            if (t.picture[i] != t.picture[end - hold])
                return false;
            clean_changes += clean.picture[i] != clean.picture[i - 1];
        }
        return clean_changes >= 3;
    };
    if (check == "still")
        return still_at(window);
    if (check == "still-any")
    {
        for (int end = hold; end <= window; end++)
            if (still_at(end))
                return true;
        return false;
    }
    if (check == "nmi")
    {
        bool clean_on = false;
        for (int i = window - hold; i < window; i++)
        {
            if (t.nmi[i])
                return false;
            clean_on |= i < int(clean.nmi.size()) && clean.nmi[i];
        }
        return clean_on;
    }
    return false;
}

// mode: 0 --risk, 1 --foresee (#78: what a test of 3/5/10 s would have seen), 2 --try (#78:
// try_change itself, 5 s from the same moment, against the 30 s outcome).
int run_risk(int frames, int count, int trial, int only = -1, int mode = 0)
{
    bool foresee = mode == 1;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    RomTracer tracer;
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        calls.end_frame();
    }
    tracer.stop();
    auto mid = headless::save_state();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();

    struct Pick
    {
        ChangeOption option;
        FeedReading feed;
        Function in; // the function whose body it's in
    };
    std::vector<Pick> by_kind[5]; // number, branch, math, skip, store
    std::set<std::pair<uint32_t, int>> seen_options;
    for (auto &f : busiest(calls.functions(), 64))
    {
        auto body = function_body(clean, map.flags(), f.entry, where);
        for (auto &o : change_options(body, clean, map.flags(), where))
        {
            int k = o.kind == ChangeKind::Number ? 0 : o.kind == ChangeKind::Branch ? 1 : o.kind == ChangeKind::Math ? 2
                    : o.kind == ChangeKind::Skip                                     ? 3
                    : o.kind == ChangeKind::Store                                    ? 4
                                                                                     : -1;
            if (k < 0 || !seen_options.insert({ o.at, k }).second)
                continue;
            bool locked = false;
            for (uint32_t i = 0; i < o.length; i++)
                locked |= rom.locked_mask().is_hot(Target::ROM, o.at + i);
            if (!locked)
                by_kind[k].push_back({ o, feed_of(o, body, clean, map.flags(), where), f });
        }
    }
    printf("learned  %zu functions; options in the 64 busiest: %zu numbers, %zu branches, %zu math, %zu calls, %zu stores; "
           "%d changes, %d frames each\n",
           calls.functions().size(), by_kind[0].size(), by_kind[1].size(), by_kind[2].size(), by_kind[3].size(), by_kind[4].size(), count,
           trial);

    // One run from the moment: the end picture, and whether the game is alive, frozen or dead.
    enum Outcome
    {
        Moving,
        Frozen,
        Dead
    };
    auto run_one = [&](const std::vector<std::pair<uint32_t, uint8_t>> &writes, bool &ran, uint64_t &picture,
                       Trace *trace) {
        headless::load_state(mid);
        rom.restore_clean();
        CodeMap seen(Memory.CalculatedSize);
        RomTracer watch;
        watch.start(seen);
        for (auto [at, b] : writes)
        {
            rom.write(Target::ROM, at, b);
            seen.data()[at] &= uint8_t(~codeflag::Touched);
        }
        picture = 0;
        int moving_late = 0, nmi_late = 0;
        uint32_t reboots = access.sample().reboots;
        for (int i = 0; i < trial; i++)
        {
            headless::run_frames(1);
            auto signals = access.sample();
            if (trace)
            {
                trace->picture.push_back(signals.picture_valid ? signals.picture_hash
                                         : trace->picture.empty() ? 0
                                                                  : trace->picture.back());
                trace->nmi.push_back(signals.nmi_enabled);
                trace->stopped.push_back(signals.cpu_halted || signals.emulation_stopped);
                trace->reboot.push_back(signals.reboots != reboots);
                trace->runaway.push_back(signals.pc_class != PcClass::Ok);
                if (trace->first_use < 0)
                    for (auto [at, b] : writes)
                        if (seen.at(at) & codeflag::Touched)
                            trace->first_use = i + 1;
            }
            if (signals.picture_valid && signals.picture_hash != picture && i >= trial - 300)
                moving_late++;
            if (signals.nmi_enabled && i >= trial - 300)
                nmi_late++;
            if (signals.picture_valid)
                picture = signals.picture_hash;
            if (signals.cpu_halted || signals.emulation_stopped)
                break;
        }
        watch.stop();
        auto end = access.sample();
        ran = false;
        for (auto [at, b] : writes)
            ran |= (seen.at(at) & codeflag::Touched) != 0;
        bool running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
        return !running ? Dead : moving_late >= 3 ? Moving : Frozen;
    };
    bool clean_ran = false;
    uint64_t clean_picture = 0;
    Trace clean_trace;
    auto clean_outcome = run_one({}, clean_ran, clean_picture, foresee ? &clean_trace : nullptr);
    struct Seen
    {
        Trace trace;
        bool failed;
        Risk risk;
    };
    std::vector<Seen> foreseen;
    // --try: the engine runs in the frame hook, as in the app, so try_change's flips land.
    RunAhead runner;
    std::map<std::string, std::pair<int, int>> tried; // verdict -> (failed in 30 s, kept moving)
    double try_ms = 0;
    int tries = 0;
    if (mode == 2)
    {
        Recipe none;
        none.name = "try";
        engine.set_recipe(none);
        engine.set_active(true);
        S9xCorruptFrameHook = &frame_hook;
    }
    printf("clean    %s\n", clean_outcome == Moving ? "moving" : clean_outcome == Frozen ? "frozen" : "dead");

    FILE *tsv = getenv("CORRUPT_RISK_TSV") ? fopen(getenv("CORRUPT_RISK_TSV"), "w") : nullptr;
    if (tsv)
        fprintf(tsv, "at\tkind\tarm\ttext\tfeed\twhy\tran\toutcome\tdiffers\tfunction\tcalls\tcallers\tframes\n");
    struct Tally
    {
        int n = 0, moving = 0, frozen = 0, dead = 0, differs = 0, unran = 0;
    };
    std::map<std::string, Tally> by_feed, by_kind_feed;
    Rng rng{ 0x5EED };
    const char *kind_names[5] = { "number", "branch", "math", "skip", "store" };
    for (int k = 0; k < 5; k++)
    {
        auto &list = by_kind[k];
        std::vector<size_t> order(list.size());
        for (size_t i = 0; i < order.size(); i++)
            order[i] = i;
        for (size_t i = order.size(); i > 1; i--) // a seeded shuffle
            std::swap(order[i - 1], order[size_t(rng.range(0, int64_t(i) - 1))]);
        if (only >= 0 && k != only)
            continue;
        for (size_t n = 0; n < order.size() && n < size_t(only >= 0 ? count : count / 4); n++)
        {
            auto &p = list[order[n]];
            auto &o = p.option;
            std::vector<std::pair<std::string, std::vector<uint8_t>>> arms;
            if (k == 0)
            {
                uint32_t top = o.width == 2 ? 0xFFFF : 0xFF, v;
                do
                    v = uint32_t(rng.range(0, top));
                while (v == o.value);
                arms.push_back({ "any", number_bytes(o, v) });
                uint32_t nudges[4] = { (o.value + 1) & top, (o.value - 1) & top, (o.value * 2) & top, o.value / 2 };
                uint32_t nv = nudges[rng.range(0, 3)];
                if (nv == o.value)
                    nv = (o.value + 1) & top;
                arms.push_back({ "nudged", number_bytes(o, nv) });
            }
            else if (k == 1)
                arms.push_back({ "opposite", branch_bytes(o, BranchTo::Opposite) });
            else if (k == 2)
                arms.push_back({ "swap", math_bytes(o) });
            else if (k == 3)
                arms.push_back({ "skip", skip_bytes(o) });
            else
            {
                arms.push_back({ "not written", no_write_bytes(o) });
                for (auto op : store_partners(o.opcode))
                    arms.push_back({ op_info(op).mnemonic == std::string_view("STZ") ? "zero" : "register", store_bytes(o, op) });
            }
            for (auto &[arm, bytes] : arms)
            {
                std::vector<std::pair<uint32_t, uint8_t>> writes;
                for (size_t j = 0; j < bytes.size(); j++)
                    writes.push_back({ uint32_t(o.at + j), bytes[j] });
                bool ran = false;
                uint64_t picture = 0;
                Trace trace;
                auto outcome = run_one(writes, ran, picture, foresee ? &trace : nullptr);
                if (foresee && ran)
                    foreseen.push_back({ std::move(trace), outcome != Moving, risk_of(p.feed.feed) });
                if (mode == 2 && ran)
                {
                    headless::load_state(mid);
                    rom.restore_clean();
                    CodeMap seen(Memory.CalculatedSize);
                    RomTracer watch;
                    watch.start(seen);
                    Change c;
                    c.at = o.at;
                    c.value = bytes;
                    for (size_t j = 0; j < bytes.size(); j++)
                        c.was.push_back(clean[o.at + j]);
                    auto t0 = std::chrono::steady_clock::now();
                    auto r = try_change(runner, engine, rom, access, { seen.data(), seen.size() }, {}, c, 300, true);
                    try_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    tries++;
                    watch.stop();
                    const char *names[] = { "running", "froze", "crashed", "unused", "unclear", "failed" };
                    auto &t = tried[names[r.kind]];
                    (outcome != Moving ? t.first : t.second)++;
                    if (getenv("CORRUPT_TRY_VERBOSE"))
                        printf("  %06X %-8s %-7s %s\n", o.at, outcome != Moving ? "failed" : "moving", names[r.kind],
                               r.text.c_str());
                }
                bool differs = picture != clean_picture;
                const char *out_name = outcome == Moving ? "moving" : outcome == Frozen ? "frozen" : "dead";
                if (tsv)
                    fprintf(tsv, "%06X\t%s\t%s\t%s\t%s\t%s\t%d\t%s\t%d\t%06X\t%u\t%u\t%llu\n", o.at, kind_names[k],
                            arm.c_str(), o.text.c_str(), feed_name(p.feed.feed), p.feed.why.c_str(), ran, out_name, differs,
                            p.in.entry, p.in.calls, p.in.callers, (unsigned long long)p.in.frames);
                std::string feed = feed_name(p.feed.feed);
                for (auto *t : { &by_feed[feed + (k == 0 || k == 4 ? " (" + arm + ")" : "")],
                                 &by_kind_feed[std::string(kind_names[k]) + " / " + arm] })
                {
                    if (!ran)
                    {
                        t->unran++;
                        continue;
                    }
                    t->n++;
                    t->moving += outcome == Moving;
                    t->frozen += outcome == Frozen;
                    t->dead += outcome == Dead;
                    t->differs += differs;
                }
            }
        }
    }
    if (tsv)
        fclose(tsv);
    rom.restore_clean();
    auto print = [](const char *title, const std::map<std::string, Tally> &m) {
        printf("\n%-28s %4s %7s %7s %5s %8s %6s\n", title, "ran", "moving", "frozen", "dead", "differs", "unran");
        for (auto &[name, t] : m)
            printf("%-28s %4d %7d %7d %5d %8d %6d\n", name.c_str(), t.n, t.moving, t.frozen, t.dead, t.differs, t.unran);
    };
    print("by what it feeds", by_feed);
    print("by kind", by_kind_feed);
    if (mode == 2)
    {
        S9xCorruptFrameHook = nullptr;
        engine.set_active(false);
        printf("\ntry 5 s   %d tries, %.0f ms each (both runs)\n%-10s %8s %8s\n", tries, tries ? try_ms / tries : 0.0,
               "verdict", "failed", "moving");
        for (auto &[name, t] : tried)
            printf("%-10s %8d %8d\n", name.c_str(), t.first, t.second);
    }
    if (foresee)
    {
        // Would a test of 3, 5 or 10 s have told the failures from the survivors? (#78)
        int failed = 0, survived = 0;
        for (auto &f : foreseen)
            (f.failed ? failed : survived)++;
        printf("\nforesee  %d ran in %d frames: %d failed, %d kept moving\n", failed + survived, trial, failed, survived);
        printf("%-10s %6s %8s %8s %8s %8s\n", "check", "window", "unran", "caught", "missed", "false");
        for (int window : { 180, 300, 600 })
            for (const char *check : { "definite", "still", "still-any", "nmi", "any" })
            {
                int unran = 0, caught = 0, missed = 0, false_alarms = 0;
                for (auto &f : foreseen)
                {
                    bool said = std::string(check) == "any"
                                    ? foresees("definite", f.trace, clean_trace, window) ||
                                          foresees("still-any", f.trace, clean_trace, window) ||
                                          foresees("nmi", f.trace, clean_trace, window)
                                    : foresees(check, f.trace, clean_trace, window);
                    if (f.trace.first_use < 0 || f.trace.first_use > window)
                    {
                        unran++;
                        continue;
                    }
                    if (f.failed)
                        (said ? caught : missed)++;
                    else
                        false_alarms += said;
                }
                printf("%-10s %5.0fs %8d %8d %8d %8d\n", check, window / 60.0, unran, caught, missed, false_alarms);
            }
        int risk_caught = 0, risk_false = 0;
        for (auto &f : foreseen)
            if (f.risk == Risk::Medium || f.risk == Risk::High)
                (f.failed ? risk_caught : risk_false)++;
        printf("%-10s %6s %8s %8d %8d %8d   (Medium or High in Change It)\n", "risk", "-", "-", risk_caught,
               failed - risk_caught, risk_false);
        // When the failures showed: frames from first use to the first definite or still sign.
        printf("\nfailures by when a sign showed (from first use):");
        int buckets[5] = {}; // <1 s, 1-3 s, 3-5 s, 5-10 s, later or never
        for (auto &f : foreseen)
            if (f.failed && f.trace.first_use > 0)
            {
                int at = -1;
                for (int w = f.trace.first_use; w <= int(f.trace.picture.size()) && at < 0; w += 10)
                    if (foresees("definite", f.trace, clean_trace, w) || foresees("still-any", f.trace, clean_trace, w) ||
                        foresees("nmi", f.trace, clean_trace, w))
                        at = w - f.trace.first_use;
                buckets[at < 0 ? 4 : at < 60 ? 0 : at < 180 ? 1 : at < 300 ? 2 : at < 600 ? 3 : 4]++;
            }
        printf(" <1 s %d, 1-3 s %d, 3-5 s %d, 5-10 s %d, later or never %d\n", buckets[0], buckets[1], buckets[2],
               buckets[3], buckets[4]);
    }
    return 0;
}

// A code map saved earlier (CORRUPT_CODEMAP, --codemap's file) merged into `map`.
bool load_saved_map(CodeMap &map)
{
    const char *file = getenv("CORRUPT_CODEMAP");
    if (!file)
        return false;
    std::ifstream in(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::string error;
    auto loaded = decode_code_map(bytes, error);
    if (loaded && map.merge(*loaded))
    {
        printf("codemap  %zu code bytes known from %s\n", map.coverage().code, file);
        return true;
    }
    printf("codemap  %s not used: %s\n", file, error.empty() ? "another ROM size" : error.c_str());
    return false;
}

std::string flag_text(uint8_t f)
{
    std::string out;
    if (f & codeflag::Opcode)
        out += "opcode ";
    if (f & codeflag::Operand)
        out += "operand ";
    if (f & codeflag::Data)
        out += "data ";
    if (f & codeflag::Dma)
        out += "dma ";
    return out.empty() ? "never seen" : out.substr(0, out.size() - 1);
}

// --derail-fp: on the clean game, every instruction counts as just after a changed byte,
// so every landing the watch notes is a false alarm the game's own code would raise. The
// map is learned from a boot for `learn` frames first, and keeps learning, as in play.
// --nmi: the clean game from power-on for `frames` frames, and every stretch of 30 frames
// or more with the frame interrupt (NMI) off: what the crash guard's "NMI off" threshold
// has to stay above.
// --swap-cost: what a test ahead spread over real frames would pay (the spread test plan,
// 2026-12-21): how fast the game runs unseen (undrawn), and what one swap costs: save the
// real game's state, load the test's, and back.
int run_swap_cost(int frames)
{
    using clock = std::chrono::steady_clock;
    auto ms = [](clock::duration d) { return std::chrono::duration<double, std::milli>(d).count(); };
    std::vector<uint8_t> real, test;
    access.save_state_into(test);
    headless::run_frames(60);
    auto t0 = clock::now();
    access.begin_unseen();
    for (int f = 0; f < frames; f++)
        access.run_unseen_frame(false);
    access.end_unseen();
    double run = ms(clock::now() - t0);
    const int swaps = 200;
    double save = 0, load = 0;
    for (int i = 0; i < swaps; i++)
    {
        auto a = clock::now();
        access.save_state_into(real);
        auto b = clock::now();
        access.load_state(test);
        access.load_state(real);
        auto c = clock::now();
        save += ms(b - a);
        load += ms(c - b) / 2;
    }
    printf("unseen   %d frames in %.0f ms: %.0f frames a second, %.2f ms a frame\n", frames, run, frames * 1000.0 / run,
           run / frames);
    printf("swap     save %.3f ms, load %.3f ms (%zu bytes); one swap out and back: %.2f ms\n", save / swaps,
           load / swaps, real.size(), save / swaps + 2 * load / swaps);
    return 0;
}

int run_nmi(int frames)
{
    rom.restore_clean();
    access.reset_console();
    int off_since = -1, longest = 0, longest_at = 0;
    for (int f = 1; f <= frames + 1; f++)
    {
        bool on = true;
        if (f <= frames)
        {
            headless::run_frames(1);
            on = access.sample().nmi_enabled;
        }
        if (!on && off_since < 0)
            off_since = f;
        if (on && off_since >= 0)
        {
            int len = f - off_since;
            if (len >= 30)
                printf("nmi off  frames %5d-%5d  %.1f s\n", off_since, f - 1, len / 60.0);
            if (len > longest)
            {
                longest = len;
                longest_at = off_since;
            }
            off_since = -1;
        }
    }
    printf("longest  %.1f s from frame %d (the guard's threshold: 5.0 s)\n", longest / 60.0, longest_at);
    return 0;
}

int run_derail_fp(int frames, int learn)
{
    CodeMap map(Memory.CalculatedSize);
    load_saved_map(map);
    RomTracer tracer;
    if (!tracer.start(map))
        return 1;
    access.reset_console();
    headless::run_frames(learn);
    DerailWatch watch;
    watch.hold_open(true);
    tracer.watch_derails(&watch);
    auto offsets = SnesCoreAccess::rom_offsets();
    std::map<Landing, int> kinds;
    int shown = 0;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        auto note = tracer.take_derail();
        if (!note)
            continue;
        kinds[note->kind]++;
        if (shown++ < 12)
        {
            auto o = offsets.offset(note->pc);
            uint8_t f = o ? map.at(*o) : 0;
            const uint8_t *code = o && *o < Memory.CalculatedSize ? Memory.ROM + *o : nullptr;
            printf("  frame %6d  %s  %-40s %s, byte %s\n", learn + i + 1, describe_pc(note->pc).c_str(),
                   landing_text(note->kind), o ? flag_text(f).c_str() : "not ROM",
                   code ? hex(*code).c_str() : "?");
        }
    }
    tracer.stop();
    int total = 0;
    for (auto [k, n] : kinds)
        total += n;
    printf("false    %d landings in %d frames after learning %d (%.1f an hour), map %zu code bytes\n", total, frames,
           learn, total * 216000.0 / frames, map.coverage().code);
    for (auto [k, n] : kinds)
        printf("  %-40s %5d (%.1f an hour)\n", landing_text(k), n, n * 216000.0 / frames);
    return 0;
}

struct InstantArm
{
    int caught = 0, gave_up = 0, reverts = 0, alive = 0, running = 0;
    uint64_t lost = 0;          // frames thrown away: rollbacks' distance, one per instant revert
    size_t changed = 0, used = 0, fixed = 0;
    double keep_ms = 0;
    int keeps = 0;
    std::map<Landing, int> kinds;
    // Test before applying (#52).
    int tested = 0, kept = 0, rerolled = 0, skipped = 0, runs = 0;
    size_t written = 0, untried = 0; // bytes that went ahead, and of them those not used in the window
    double ahead_ms = 0;
    double longest_ms = 0;       // the most one real frame spent testing
    int test_frames = 0;         // real frames that spent any
    uint64_t delay = 0, longest_delay = 0; // frames from a firing to its landing
    int landed = 0;              // firings
    // Eyes open after a landing (#57): changed bytes seen used only thanks to it.
    uint64_t seen_after_landing = 0;
    void add(const InstantArm &o)
    {
        seen_after_landing += o.seen_after_landing;
        caught += o.caught;
        gave_up += o.gave_up;
        reverts += o.reverts;
        alive += o.alive;
        running += o.running;
        lost += o.lost;
        changed += o.changed;
        used += o.used;
        fixed += o.fixed;
        keep_ms += o.keep_ms;
        keeps += o.keeps;
        for (auto [k, n] : o.kinds)
            kinds[k] += n;
        tested += o.tested;
        kept += o.kept;
        rerolled += o.rerolled;
        skipped += o.skipped;
        runs += o.runs;
        ahead_ms += o.ahead_ms;
        longest_ms = std::max(longest_ms, o.longest_ms);
        test_frames += o.test_frames;
        delay += o.delay;
        longest_delay = std::max(longest_delay, o.longest_delay);
        landed += o.landed;
        written += o.written;
        untried += o.untried;
    }
};

// How an arm tests live ROM changes before they land (#52).
enum class Testing
{
    None,
    InFrame,
    Spread,
};

// One guarded run of `recipe` from `start`, as the app does it, with or without the instant revert.
void instant_arm(const Recipe &recipe, int frames, const CodeMap &learned, bool on, const std::vector<uint8_t> &start,
                 InstantArm &a, Testing testing = Testing::None, bool blind = false)
{
    headless::load_state(start);
    rom.restore_clean();
    CodeMap map = learned;
    std::vector<uint8_t> aim_flags;
    engine.set_code_flags([&] {
        aim_flags = map.flags();
        for (auto &f : aim_flags)
            f &= codeflag::All;
        return std::span<const uint8_t>(aim_flags);
    });
    RomTracer tracer;
    tracer.start(map);
    tracer.set_blind_after_landing(blind);
    DerailWatch watch;
    if (on)
        tracer.watch_derails(&watch);
    RomBlame blame(rom);
    blame.attach(map.data(), map.size());
    blame.set_policy(recipe.rom_policy.value_or(RomPolicy::Revert), recipe.seed);
    CrashGuard guard;
    guard.set_byte_blame(&blame);
    guard.set_policy(recipe.crash_policy.value_or(PolicyKind::Reroll));
    guard.set_detector_config(recipe.crash_detection.value_or(DetectorConfig{}));
    InstantRevert instant;
    instant.set_enabled(on);
    InFrameTester in_frame;
    SpreadTester spread;
    ChangeTester &ahead = testing == Testing::Spread ? static_cast<ChangeTester &>(spread) : in_frame;
    ahead.set_config(ahead_config(recipe));

    engine.set_recipe(recipe);
    start_run();
    guard.between_frames(engine, access);
    instant.keep(access, engine.current_frame(), on);
    S9xCorruptFrameHook = &frame_hook;
    bool verbose = getenv("CORRUPT_INSTANT_VERBOSE");
    uint32_t reboots = access.sample().reboots;
    uint64_t picture = 0;
    int moving_late = 0, nmi_late = 0;
    uint64_t batch = 0; // the held firings under test: those up to this one
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        if (verbose)
            for (auto e = engine.event_log().rbegin(); e != engine.event_log().rend() && e->frame == engine.current_frame(); ++e)
                printf("    frame %5d  changed %s $%06X: %02X -> %02X\n", i + 1, target_name(e->write.target),
                       e->write.offset, e->write.old_value, e->write.new_value);
        if (on)
            if (auto r = instant.after_frame(tracer.take_derail(), engine.current_frame(), access, blame))
            {
                a.reverts++;
                a.lost++;
                a.fixed += r->offsets.size();
                a.kinds[r->kind]++;
                if (verbose)
                    printf("    frame %5d  %s\n", i + 1, r->summary.c_str());
            }
        auto signals = access.sample();
        bool late = i >= frames - 300;
        if (late && signals.picture_valid && signals.picture_hash != picture)
            moving_late++;
        if (late && signals.nmi_enabled)
            nmi_late++;
        if (signals.picture_valid)
            picture = signals.picture_hash;
        if (late && i == frames - 300)
            reboots = signals.reboots;
        // CORRUPT_WATCH_BYTE=<hex ROM offset>: that byte's map flags and value each frame (the first 400).
        if (static const char *w = getenv("CORRUPT_WATCH_BYTE"); w && i < 400)
        {
            uint32_t o = uint32_t(strtoul(w, nullptr, 16));
            printf("    frame %d (engine %llu): %06X flags %02X, rom %02X (clean %02X), PC %06X\n", i + 1,
                   (unsigned long long)engine.current_frame(), o, map.at(o), rom.read(Target::ROM, o), rom.clean()[o],
                   access.sample().pc);
        }
        blame.collect(engine.current_frame());
        auto out = guard.between_frames(engine, access);
        rom.after_guard(out);
        if (out.kind != GuardOutcome::Nothing)
        {
            a.caught++;
            a.lost += out.verdict.frame - out.restored_frame;
            a.fixed += out.rom_blamed.size();
            if (verbose)
                printf("    frame %5d  %s\n", i + 1, out.summary.c_str());
            if (out.kind == GuardOutcome::GaveUp)
            {
                a.gave_up++;
                break;
            }
        }
        if (on)
        {
            auto t0 = std::chrono::steady_clock::now();
            instant.keep(access, engine.current_frame(), engine.active() && tracer.tracing());
            a.keep_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            a.keeps++;
        }
        if (testing != Testing::None)
        {
            AheadHooks hooks;
            hooks.take_derail = [&] { return tracer.take_derail(); };
            hooks.watch = &watch;
            unsigned begun = ahead.tested();
            auto t = ahead.before_frame(engine, rom, access, { map.data(), map.size() }, hooks);
            if (ahead.tested() != begun && !engine.held().empty())
                batch = engine.held().back().serial;
            a.longest_ms = std::max(a.longest_ms, t.ms);
            a.test_frames += t.ms > 0;
            if (t.kind == AheadResult::Testing)
                a.ahead_ms += t.ms;
            else if (t.kind != AheadResult::Nothing)
            {
                for (auto &f : engine.held()) // the batch lands on the next frame
                    if (f.serial <= batch)
                    {
                        uint64_t waited = engine.current_frame() + 1 - f.frame;
                        a.delay += waited;
                        a.longest_delay = std::max(a.longest_delay, waited);
                        a.landed++;
                    }
                a.tested++;
                a.kept += t.kind == AheadResult::Kept;
                a.rerolled += t.kind == AheadResult::Rerolled;
                a.skipped += t.kind == AheadResult::Skipped;
                a.runs += int(t.runs);
                a.ahead_ms += t.ms;
                a.written += t.written.size();
                a.untried += t.untried.size();
                if (verbose && t.kind != AheadResult::Kept)
                    printf("    frame %5d  %s (%.0f ms)\n", i + 1, t.summary.c_str(), t.ms);
            }
        }
    }
    S9xCorruptFrameHook = nullptr;
    auto end = access.sample();
    bool running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
    a.running += running;
    a.alive += running && moving_late >= 3;
    a.changed += rom.changed();
    a.used += blame.used();
    a.seen_after_landing += tracer.seen_after_landing();
    tracer.stop();
    engine.set_active(false);
    engine.set_code_flags({});
}

// Two arms per seed over the same learned map: `arms` says, per arm, whether the instant
// revert and the test before applying are on.
struct ArmSetup
{
    bool instant = false;
    Testing ahead = Testing::None;
    bool blind = false;
};

int compare_arms(const Recipe &recipe, int frames, int seeds, const std::array<ArmSetup, 2> &arms,
                 const std::array<const char *, 2> &names)
{
    auto start = headless::save_state();
    CodeMap learned(Memory.CalculatedSize);
    std::vector<JumpTable> tables;
    if (!load_saved_map(learned))
    {
        RomTracer tracer;
        JumpLog log;
        if (!tracer.start(learned, &log))
            return 1;
        access.reset_console();
        headless::run_frames(frames);
        tracer.stop();
        std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
        tables = find_jump_tables(log, clean, learned.flags(), SnesCoreAccess::rom_offsets()).tables;
        printf("codemap  %zu code bytes and %zu jump tables learned from a clean boot of %d frames\n",
               learned.coverage().code, tables.size(), frames);
    }
    engine.set_jump_tables([&] { return tables; }); // for pointer swaps
    InstantArm totals[2];
    for (int seed = 1; seed <= seeds; seed++)
    {
        Recipe r = recipe;
        r.seed = recipe.seed + uint64_t(seed) - 1;
        for (int arm = 0; arm < 2; arm++)
        {
            InstantArm one;
            if (getenv("CORRUPT_INSTANT_VERBOSE"))
                printf("  seed %llu, %s\n", (unsigned long long)r.seed, names[arm]);
            instant_arm(r, frames, learned, arms[arm].instant, start, one, arms[arm].ahead, arms[arm].blind);
            totals[arm].add(one);
            if (getenv("CORRUPT_INSTANT_VERBOSE"))
                printf("    -> %d caught, %d instant, %d tested (%d re-rolled, %d skipped), %llu "
                       "frames lost, %zu changed at the end, %s\n",
                       one.caught, one.reverts, one.tested, one.rerolled, one.skipped,
                       (unsigned long long)one.lost,
                       one.changed, one.alive ? "moving" : one.running ? "running" : "dead");
        }
    }
    rom.restore_clean();
    engine.set_jump_tables({});
    printf("seeds    %d of %d frames each\n", seeds, frames);
    for (int arm = 0; arm < 2; arm++)
    {
        auto &a = totals[arm];
        printf("%-8s %3d guard rollbacks (%d gave up), %3d instant reverts, %6llu frames lost; at the end %4zu bytes "
               "changed (%zu used), %zu fixed; %d running, %d moving\n",
               names[arm], a.caught, a.gave_up, a.reverts, (unsigned long long)a.lost, a.changed, a.used, a.fixed,
               a.running, a.alive);
        if (a.tested)
            printf("         tested %d firings first: %d kept, %d re-rolled, %d skipped; %d runs ahead, %.0f ms each "
                   "firing on average, %.1f s in all; %zu of the %zu bytes that went ahead weren't used in the window\n",
                   a.tested, a.kept, a.rerolled, a.skipped, a.runs, a.ahead_ms / a.tested, a.ahead_ms / 1000, a.untried,
                   a.written);
        if (a.test_frames)
            printf("         the longest frame spent %.1f ms testing, %.2f ms on average over the %d that did%s\n",
                   a.longest_ms, a.ahead_ms / a.test_frames, a.test_frames,
                   a.landed ? "" : "; changes land as they fire");
        if (a.landed)
            printf("         %d firings landed after %.1f frames on average, %llu at most\n", a.landed,
                   double(a.delay) / a.landed, (unsigned long long)a.longest_delay);
        if (a.seen_after_landing)
            printf("         after a landing: %llu uses of changed bytes seen only thanks to #57\n",
                   (unsigned long long)a.seen_after_landing);
    }
    return 0;
}

// --ahead [seeds=5]: like --instant, but both arms have the instant revert, and the second
// tests each live ROM firing first (#52).
int run_ahead(const Recipe &recipe, int frames, int seeds)
{
    return compare_arms(recipe, frames, seeds, { ArmSetup{ true }, ArmSetup{ true, Testing::InFrame } },
                        { "instant", "ahead" });
}

// --ahead-spread [seeds=5]: the same with the test spread over frames, as the app does it.
int run_ahead_spread(const Recipe &recipe, int frames, int seeds)
{
    return compare_arms(recipe, frames, seeds, { ArmSetup{ true }, ArmSetup{ true, Testing::Spread } },
                        { "instant", "spread" });
}

// --eyes [seeds=5]: both arms with the guard, #51 and #52; the first is blind after a
// landing, as before #57, the second sees the changed bytes run after one.
int run_eyes(const Recipe &recipe, int frames, int seeds)
{
    return compare_arms(recipe, frames, seeds, { ArmSetup{ true, Testing::InFrame, true }, ArmSetup{ true, Testing::InFrame, false } },
                        { "blind", "eyes" });
}

// --instant [seeds=5]: the recipe played guarded for `frames` frames per seed, twice: the
// guard alone (as before #51), and the guard with the instant revert. The code map is
// learned first from a clean boot (or CORRUPT_CODEMAP), as if the game had been played.
int run_instant(const Recipe &recipe, int frames, int seeds)
{
    auto start = headless::save_state();
    CodeMap learned(Memory.CalculatedSize);
    if (!load_saved_map(learned))
    {
        RomTracer tracer;
        if (!tracer.start(learned))
            return 1;
        access.reset_console();
        headless::run_frames(frames);
        tracer.stop();
        printf("codemap  %zu code bytes learned from a clean boot of %d frames\n", learned.coverage().code, frames);
    }
    InstantArm arms[2];
    for (int seed = 1; seed <= seeds; seed++)
    {
        Recipe r = recipe;
        r.seed = recipe.seed + uint64_t(seed) - 1;
        for (int arm = 0; arm < 2; arm++)
        {
            InstantArm one;
            if (getenv("CORRUPT_INSTANT_VERBOSE"))
                printf("  seed %llu, %s\n", (unsigned long long)r.seed, arm ? "instant revert" : "guard only");
            instant_arm(r, frames, learned, arm == 1, start, one);
            auto &a = arms[arm];
            a.caught += one.caught;
            a.gave_up += one.gave_up;
            a.reverts += one.reverts;
            a.alive += one.alive;
            a.running += one.running;
            a.lost += one.lost;
            a.changed += one.changed;
            a.used += one.used;
            a.fixed += one.fixed;
            a.keep_ms += one.keep_ms;
            a.keeps += one.keeps;
            for (auto [k, n] : one.kinds)
                a.kinds[k] += n;
            if (getenv("CORRUPT_INSTANT_VERBOSE"))
                printf("    -> %d caught, %d instant, %llu frames lost, %zu changed at the end, %s\n", one.caught,
                       one.reverts, (unsigned long long)one.lost, one.changed,
                       one.alive ? "moving" : one.running ? "running" : "dead");
        }
    }
    rom.restore_clean();
    printf("seeds    %d of %d frames each\n", seeds, frames);
    for (int arm = 0; arm < 2; arm++)
    {
        auto &a = arms[arm];
        printf("%-8s %3d guard rollbacks (%d gave up), %3d instant reverts, %6llu frames lost; at the end %4zu bytes "
               "changed (%zu used), %zu fixed; %d running, %d moving\n",
               arm ? "instant" : "guard", a.caught, a.gave_up, a.reverts, (unsigned long long)a.lost, a.changed, a.used,
               a.fixed, a.running, a.alive);
    }
    for (auto [k, n] : arms[1].kinds)
        printf("  %-40s %4d\n", landing_text(k), n);
    if (arms[1].keeps)
        printf("cost     %.3f ms a frame to keep the frame-start checkpoint (%zu bytes)\n", arms[1].keep_ms / arms[1].keeps,
               access.save_state().size());
    return 0;
}

// --keep [seeds=3]: does a kept moment play back exactly (#47)? The recipe is played guarded
// for `frames` frames per seed as the app plays it (the guard, the instant revert and test
// ahead on), with buttons pressed as a player might, recording as the app does. Every 7 s a
// moment is kept and checked: played unseen from its keyframe and compared with the game,
// once drawing its frames and once not, and twice more without its buttons and without its
// writes (each should drift, or the check proves nothing). CORRUPT_KEEP_VERBOSE=1 prints every
// check. CORRUPT_KEEP_DIAG=1 finds where a moment that drifts starts to: the first frame
// whose start differs from the live game's, which blocks of the core's state differ after it,
// and which of the core's globals differed at the keyframe (how #47 found VBlankStarted).

struct KeepTotals
{
    int kept = 0, exact_drawn = 0, exact_plain = 0, short_ones = 0, none = 0;
    int pads_matter = 0, writes_matter = 0, had_writes = 0, had_pads = 0; // the controls drift
    std::map<std::string, int> starts, differ;
    double ms_drawn = 0, ms_plain = 0, seconds = 0;
    size_t raw = 0, state = 0;
    int caught = 0, reverts = 0, tested = 0;
    int kept_across = 0, across = 0, across_exact = 0; // #79
};

void keep_seed(const Recipe &recipe, int frames, const CodeMap &learned, const std::vector<uint8_t> &start,
               uint64_t input_seed, KeepTotals &k)
{
    headless::load_state(start);
    rom.restore_clean();
    CodeMap map = learned;
    std::vector<uint8_t> aim_flags;
    engine.set_code_flags([&] {
        aim_flags = map.flags();
        for (auto &f : aim_flags)
            f &= codeflag::All;
        return std::span<const uint8_t>(aim_flags);
    });
    RomTracer tracer;
    tracer.start(map);
    DerailWatch watch;
    tracer.watch_derails(&watch);
    RomBlame blame(rom);
    blame.attach(map.data(), map.size());
    blame.set_policy(recipe.rom_policy.value_or(RomPolicy::Revert), recipe.seed);
    CrashGuard guard;
    guard.set_byte_blame(&blame);
    guard.set_policy(recipe.crash_policy.value_or(PolicyKind::Reroll));
    guard.set_detector_config(recipe.crash_detection.value_or(DetectorConfig{}));
    InstantRevert instant;
    instant.set_enabled(true);
    SpreadTester ahead; // as the app
    ahead.set_config(ahead_config(recipe));
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());

    recorder.reset();
    engine.set_recipe(recipe);
    start_run();
    guard.between_frames(engine, access);
    instant.keep(access, engine.current_frame(), true);
    S9xCorruptFrameHook = &frame_hook;
    bool verbose = getenv("CORRUPT_KEEP_VERBOSE");
    bool diag = getenv("CORRUPT_KEEP_DIAG");
    std::map<uint64_t, uint64_t> live; // the game's memory at each frame's start (diagnostics)
    std::map<uint64_t, std::vector<uint8_t>> live_after; // the core's state after the first frames after a cut
    std::map<uint64_t, std::map<std::string, std::vector<uint8_t>>> live_globals; // at each keyframe after a cut
    std::map<uint64_t, bool> live_drawn;
    // #79: a rollback keeps the history before its checkpoint (CORRUPT_KEEP_CUT=1: it cuts, as #47 did).
    bool keep_across = !getenv("CORRUPT_KEEP_CUT");
    std::vector<uint64_t> rolled_back_at; // the recorder's frames the history went back to
    std::mt19937 input{ uint32_t(input_seed) };
    Pads pads{};
    int hold_for = 0;
    // A player: a few buttons held for a while, then others, sometimes none.
    static const uint16_t kButtons[] = { 0x8000, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100,
                                         0x0080, 0x0040, 0x0020, 0x0010 };
    for (int i = 0; i < frames; i++)
    {
        if (--hold_for <= 0)
        {
            pads[0] = 0;
            if (input() % 4)
                for (int b = 0, n = 1 + int(input() % 2); b < n; b++)
                    pads[0] |= kButtons[input() % 12];
            hold_for = 5 + int(input() % 40);
        }
        access.set_pads(pads);
        recorder.before_frame(access, memory, clean, access.timeline());
        if (diag)
            live[recorder.frames_begun() - 1] = headless::state_hash(memory);
        if (diag && recorder.frames_recorded() == 1)
            live_globals[recorder.frames_begun() - 1] = headless::core_globals();
        if (diag)
            live_drawn[recorder.frames_begun() - 1] = IPPU.RenderThisFrame;
        headless::run_frames(1);
        if (diag && recorder.frames_recorded() <= 3)
            live_after[recorder.frames_begun() - 1] = access.save_state();
        if (auto r = instant.after_frame(tracer.take_derail(), engine.current_frame(), access, blame))
        {
            k.reverts++;
            recorder.redo_frame(access.timeline());
            if (verbose)
                printf("    frame %5d  %s\n", i + 1, r->summary.c_str());
        }
        blame.collect(engine.current_frame());
        auto out = guard.between_frames(engine, access);
        if (guard.took_checkpoint())
            recorder.mark(engine.current_frame());
        if (out.kind != GuardOutcome::Nothing)
        {
            if (keep_across && recorder.back_to(out.restored_frame, access.timeline(), "the crash guard rolled back"))
            {
                k.kept_across++;
                while (!rolled_back_at.empty() && rolled_back_at.back() >= recorder.frames_begun())
                    rolled_back_at.pop_back();
                rolled_back_at.push_back(recorder.frames_begun());
            }
            else
                recorder.cut("the crash guard rolled back");
        }
        rom.after_guard(out);
        if (out.kind != GuardOutcome::Nothing)
        {
            k.caught++;
            if (verbose)
                printf("    frame %5d  %s\n", i + 1, out.summary.c_str());
            if (out.kind == GuardOutcome::GaveUp)
                break;
        }
        instant.keep(access, engine.current_frame(), engine.active() && tracer.tracing());
        {
            AheadHooks hooks;
            hooks.take_derail = [&] { return tracer.take_derail(); };
            hooks.watch = &watch;
            recorder.hold(true);
            auto t = ahead.before_frame(engine, rom, access, { map.data(), map.size() }, hooks);
            recorder.hold(false);
            recorder.accept(access.timeline());
            k.tested += t.kind != AheadResult::Nothing && t.kind != AheadResult::Testing;
        }
        if (i >= 600 && (i - 600) % 420 == 419)
        {
            auto m = recorder.take();
            if (!m)
            {
                k.none++;
                continue;
            }
            m->game = { clean_title(Memory.ROMName), "", "" };
            k.kept++;
            k.seconds += m->seconds();
            bool across = std::any_of(rolled_back_at.begin(), rolled_back_at.end(),
                                      [&](uint64_t r) { return r > m->from && r <= m->from + m->frames.size(); });
            k.across += across;
            if (m->frames.size() < recorder.config().lead)
            {
                k.short_ones++;
                k.starts[m->starts.empty() ? "(the run's start)" : m->starts]++;
            }
            auto bytes = encode_moment(*m);
            k.raw += bytes.size();
            k.state += m->state.size();
            recorder.hold(true);
            CheckHooks hooks;
            hooks.flags = { map.data(), map.size() };
            hooks.draw = true;
            auto drawn = check_moment(*m, player, access, memory, clean, hooks);
            hooks.draw = false;
            hooks.redraw = false; // measured as it is: not drawn
            auto plain = check_moment(*m, player, access, memory, clean, hooks);
            // The controls: the same moment without its buttons, and without its writes. Each
            // should drift, or the check proves nothing.
            Moment no_pads = *m, no_writes = *m;
            bool pressed = false, wrote = !m->after.empty();
            for (auto &f : no_pads.frames)
            {
                pressed = pressed || f.pads != Pads{};
                f.pads = {};
            }
            for (auto &f : no_writes.frames)
            {
                wrote = wrote || !f.before.empty() || !f.during.empty();
                f.before.clear();
                f.during.clear();
            }
            no_writes.after.clear();
            if (pressed)
            {
                k.had_pads++;
                k.pads_matter += !check_moment(no_pads, player, access, memory, clean, hooks).exact;
            }
            if (wrote)
            {
                k.had_writes++;
                k.writes_matter += !check_moment(no_writes, player, access, memory, clean, hooks).exact;
            }
            recorder.hold(false);
            recorder.accept(access.timeline());
            ahead.accept(access.timeline());
            tracer.take_derail(); // the playback's, which happened already
            k.exact_drawn += drawn.exact;
            k.across_exact += across && plain.exact;
            k.exact_plain += plain.exact;
            k.ms_drawn += drawn.ms;
            k.ms_plain += plain.ms;
            for (auto t : drawn.differ)
                k.differ[target_name(t)]++;
            if (diag && !drawn.exact)
            {
                // Where it starts to drift: play it again unseen, comparing each frame's start.
                auto state = access.save_state();
                auto rom_now = std::vector<uint8_t>(memory.data(Target::ROM), memory.data(Target::ROM) + memory.size(Target::ROM));
                recorder.hold(true);
                access.begin_unseen();
                player.start(*m, access, memory, clean);
                for (size_t f = 0;; f++)
                {
                    if (!player.before_frame(access, memory))
                        break;
                    uint64_t h = headless::state_hash(memory);
                    if (auto lg = live_globals.find(m->from + f); f == 0 && lg != live_globals.end())
                    {
                        printf("      globals at the keyframe, live/playback:\n");
                        headless::print_globals_diff(lg->second, headless::core_globals());
                    }
                    auto it = live.find(m->from + f);
                    if (it == live.end() || it->second != h)
                    {
                        printf("      drifts at frame %zu of %zu (live frame %llu): %s; %zu before, %zu during\n", f,
                               m->frames.size(), (unsigned long long)(m->from + f),
                               it == live.end() ? "no live hash" : "memory differs", m->frames[f].before.size(),
                               m->frames[f].during.size());
                        if (f > 0)
                            printf("      the frame before: %zu before, %zu during, pads %04X, drawn live %d\n",
                                   m->frames[f - 1].before.size(), m->frames[f - 1].during.size(), m->frames[f - 1].pads[0],
                                   int(live_drawn[m->from + f - 1]));
                        if (auto a = live_after.find(m->from + f - 1); f > 0 && a != live_after.end())
                            headless::print_state_diff(a->second, access.save_state());
                        // Is a playback consistent with itself? The keyframe, one frame, twice.
                        uint64_t hs[2];
                        for (auto &one : hs)
                        {
                            player.start(*m, access, memory, clean);
                            player.before_frame(access, memory);
                            access.run_unseen_frame(true);
                            player.before_frame(access, memory);
                            one = headless::state_hash(memory);
                        }
                        printf("      one frame from the keyframe, twice: %s (live %s)\n", hs[0] == hs[1] ? "the same" : "DIFFERENT",
                               hs[0] == live[m->from + 1] ? "matches" : "differs");
                        break;
                    }
                    access.run_unseen_frame(true);
                }
                player.stop();
                access.end_unseen();
                access.load_state(state);
                for (size_t i = 0; i < rom_now.size(); i++)
                    if (memory.read(Target::ROM, uint32_t(i)) != rom_now[i])
                        memory.write(Target::ROM, uint32_t(i), rom_now[i]);
                recorder.hold(false);
                recorder.accept(access.timeline());
            }
            if (verbose || !drawn.exact)
                printf("    frame %5d  kept %.1f s%s%s%s: drawn %s (%.0f ms), plain %s (%.0f ms)%s%s\n", i + 1,
                       m->seconds(), m->starts.empty() ? "" : ", from where ", m->starts.c_str(), across ? ", across a rollback" : "",
                       drawn.exact ? "exact" : "DRIFTS", drawn.ms, plain.exact ? "exact" : "drifts", plain.ms,
                       drawn.exact ? "" : ": ", drawn.exact ? "" : drawn.text.c_str());
        }
    }
    S9xCorruptFrameHook = nullptr;
    tracer.stop();
    engine.set_active(false);
    engine.set_code_flags({});
    recorder.reset();
}

int run_keep(const Recipe &recipe, int frames, int seeds)
{
    auto start = headless::save_state();
    CodeMap learned(Memory.CalculatedSize);
    if (!load_saved_map(learned))
    {
        RomTracer tracer;
        if (!tracer.start(learned))
            return 1;
        access.reset_console();
        headless::run_frames(frames);
        tracer.stop();
        printf("codemap  %zu code bytes learned from a clean boot of %d frames\n", learned.coverage().code, frames);
    }
    KeepTotals k;
    for (int seed = 1; seed <= seeds; seed++)
    {
        Recipe r = recipe;
        r.seed = recipe.seed + uint64_t(seed) - 1;
        if (getenv("CORRUPT_KEEP_VERBOSE"))
            printf("  seed %llu\n", (unsigned long long)r.seed);
        keep_seed(r, frames, learned, start, 1000 + seed, k);
    }
    rom.restore_clean();
    printf("seeds    %d of %d frames each; %d guard rollbacks, %d instant reverts, %d firings tested ahead\n", seeds,
           frames, k.caught, k.reverts, k.tested);
    if (!k.kept)
    {
        printf("kept     none (%d times there was nothing to keep)\n", k.none);
        return 1;
    }
    printf("kept     %d moments, %.1f s long on average; %d shorter than 10 s; %d times nothing to keep\n", k.kept,
           k.seconds / k.kept, k.short_ones, k.none);
    for (auto &[why, n] : k.starts)
        printf("  short: %-40s %d\n", why.c_str(), n);
    printf("across   %d rollbacks kept the history before them; %d moments span one, %d of those exact (not drawing)\n",
           k.kept_across, k.across, k.across_exact);
    printf("exact    %d of %d drawing the frames (%.0f ms a check), %d of %d not drawing (%.0f ms)\n", k.exact_drawn,
           k.kept, k.ms_drawn / k.kept, k.exact_plain, k.kept, k.ms_plain / k.kept);
    for (auto &[t, n] : k.differ)
        printf("  differs: %-8s %d\n", t.c_str(), n);
    printf("controls without the buttons %d of %d drift; without the writes %d of %d drift\n", k.pads_matter,
           k.had_pads, k.writes_matter, k.had_writes);
    printf("size     %.0f KB a moment's file, packed (its saved state alone is %.0f KB unpacked)\n",
           k.raw / 1024.0 / k.kept, k.state / 1024.0 / k.kept);
    return 0;
}

} // namespace

namespace
{

// --explore [variants=300] [moments=2]: the headless explorer, measured first (#45). For each
// of `moments` starting points (20 s of a pseudo-player, the second 60 s later), every
// variant plays the same 20 s with the same buttons, unseen and drawn, and is scored against
// the same 20 s without corruption. The recipe given is the moment's own (for reroll and
// nudge). Reports speed, survival and the numbers per family, and writes picture strips for
// the blind test to CORRUPT_EXPLORE_OUT (default: no strips): per moment, the control,
// then the 12 best and 12 random survivors shuffled under letters, with key.txt naming which
// is which.

struct Explored
{
    Variant v;
    RunScore s;
    uint32_t frames = 0;
    std::string ended;
};

// A survivor whose picture differs this much from the control's (in the window's second
// half) changed something you can see.
constexpr double kVisible = 0.02;

// What the explorer modes learn first: where the moments start (frames of a pseudo-player's
// play from the warmup: CORRUPT_EXPLORE_AT=3600,7200; default every `frames` frames), and the
// code map, jump tables, functions and most-read WRAM from that play, as a player's would be.
// The engine's knowledge points into it: keep it alive (and in place) while the engine runs.
struct ExploreSetup
{
    std::vector<int> at;
    std::vector<std::vector<uint8_t>> starts;
    CodeMap map{ Memory.CalculatedSize };
    JumpLog jumps;
    CallKeeper calls;
    std::vector<JumpTable> tables;
    std::vector<Function> functions;
    HotMask busy_mask;
    std::vector<uint8_t> aim_flags;
    std::vector<uint32_t> reads; // WRAM reads per byte during the play
    ExploreKnows knows;

    bool learn(const Recipe &recipe, int frames, int moments)
    {
        if (const char *list = getenv("CORRUPT_EXPLORE_AT"))
        {
            std::stringstream ss(list);
            for (std::string item; std::getline(ss, item, ',');)
                at.push_back(atoi(item.c_str()));
        }
        while (int(at.size()) < moments)
            at.push_back(frames * int(at.size() + 1));
        at.resize(size_t(moments));
        std::sort(at.begin(), at.end());
        PseudoPlayer lead_in(100);
        WramAccessCounter wram_reads; // what the ram family aims at
        {
            wram_reads.start();
            RomTracer tracer;
            if (!tracer.start(map, &jumps, &calls.mine()))
                return false;
            for (int i = 0; i <= at.back(); i++)
            {
                if (std::find(at.begin(), at.end(), i) != at.end())
                    starts.push_back(access.save_state());
                if (i == at.back())
                    break;
                access.set_pads(lead_in.next());
                headless::run_frames(1);
                calls.end_frame();
            }
            tracer.stop();
        }
        std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
        auto where = SnesCoreAccess::rom_addresses();
        tables = find_jump_tables(jumps, clean, map.flags(), SnesCoreAccess::rom_offsets()).tables;
        functions = calls.functions();
        auto bodies = function_bodies(clean, map.flags(), functions, where);
        std::vector<InPlay> busy;
        for (auto &f : busiest(functions, Engine::kBusiestFunctions))
            busy.push_back({ f.entry, false });
        busy_mask = guard_mask(busy, bodies, nullptr);
        printf("learned  %zu code bytes, %zu jump tables, %zu functions (%zu busy-code bytes) from %d frames of play\n",
               map.coverage().code, tables.size(), functions.size(), busy_mask.count(Target::ROM), at.back());
        engine.set_code_flags([&] {
            aim_flags = map.flags();
            for (auto &f : aim_flags)
                f &= codeflag::All;
            return std::span<const uint8_t>(aim_flags);
        });
        engine.set_jump_tables([&] { return tables; });
        engine.set_functions([&] { return functions; });
        engine.set_busy_code([&] { return busy_mask; });

        knows.recipe = recipe;
        knows.code_map = map.coverage().code > 0;
        knows.busy_code = busy_mask.count(Target::ROM) > 0;
        knows.jump_tables = !tables.empty();
        knows.functions = !functions.empty();
        reads = wram_reads.read_counts();
        knows.wram = busy_wram(reads);
        wram_reads.stop();
        printf("wram     %zu ranges the game reads most:", knows.wram.size());
        for (auto &r : knows.wram)
            printf(" %s-%s", hex(r.first).c_str(), hex(r.last).c_str());
        printf("\n");
        return true;
    }
};

int run_explore(const Recipe &recipe, int frames, int variants, int moments)
{
    ExploreSetup setup;
    if (!setup.learn(recipe, frames, moments))
        return 1;
    auto &at = setup.at;
    auto &starts = setup.starts;
    auto &map = setup.map;
    auto &knows = setup.knows;
    const char *out_dir = getenv("CORRUPT_EXPLORE_OUT");
    const uint32_t window = 1200;
    RomTracer tracer; // what runs as code that never did: the explorer's "new code"
    tracer.start(map);
    S9xCorruptFrameHook = &frame_hook;
    ExploreRig rig{ access, rom, engine, std::span<uint8_t>(map.data(), map.size()) };
    std::map<std::string, std::array<double, 6>> fam; // n, alive, different, score, crashed, visible
    double total_ms = 0;
    int total_runs = 0;
    for (int m = 0; m < moments; m++)
    {
        PseudoPlayer player(uint32_t(200 + m));
        player.menus = false; // a pause in the window would be the whole moment
        ExploreStart from;
        from.state = starts[size_t(m)];
        for (uint32_t i = 0; i < window; i++)
            from.pads.push_back(player.next());

        std::vector<uint32_t> strip_frames;
        for (int k = 0; k < 6; k++)
            strip_frames.push_back(window * (2 * k + 1) / 12);
        PlayOptions with_strip;
        with_strip.keep = strip_frames;
        auto t0 = std::chrono::steady_clock::now();
        PlayOptions learn = with_strip;
        learn.keep_learning = true; // what the game runs anyway isn't new
        auto control = play_variant(rig, from, nullptr, learn);
        double control_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("moment %d (at %d) control: %u frames%s%s, %.0f ms (%.0f fps drawn)\n", m + 1, at[size_t(m)], control.frames,
               control.crashed ? ", ended: " : "", control.ended.c_str(), control_ms, control.frames * 1000.0 / control_ms);
        if (out_dir)
        {
            std::string mdir = std::string(out_dir) + "/moment" + std::to_string(m + 1);
            std::filesystem::create_directories(mdir);
            headless::write_png(mdir + "/control.png", headless::strip_of(control.kept));
            // The scene as a kept moment, for snes9x-explore.
            Moment kept;
            kept.name = std::string(Memory.ROMName) + " scene " + std::to_string(m + 1);
            kept.state = from.state;
            for (auto &p : from.pads)
                kept.frames.push_back({ p, {}, {} });
            std::ofstream(mdir + "/scene.s9xmoment", std::ios::binary) << encode_moment(kept);
        }
        if (control.crashed)
            continue;

        uint64_t base = getenv("CORRUPT_EXPLORE_SEED") ? std::stoull(getenv("CORRUPT_EXPLORE_SEED")) : 0xE7E7;
        auto vs = make_variants(knows, rom, size_t(variants), base + uint64_t(m), window);
        std::vector<Explored> results;
        for (auto &v : vs)
        {
            auto t1 = std::chrono::steady_clock::now();
            auto run = play_variant(rig, from, &v.recipe);
            total_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
            total_runs++;
            Explored e{ v, score_run(run, control), run.frames, run.ended };
            if (getenv("CORRUPT_EXPLORE_VERBOSE"))
                printf("    %3u %-6s %s: %llu firings, %zu writes, %u frames%s%s; diff %.3f\n", v.id, family_name(v.family),
                       v.what.c_str(), (unsigned long long)run.firings, run.writes, run.frames, run.crashed ? ", " : "",
                       run.ended.c_str(), e.s.different);
            auto &f = fam[family_name(v.family)];
            f[0]++;
            f[1] += e.s.alive;
            f[2] += e.s.different;
            f[3] += e.s.score;
            f[4] += e.s.crashed;
            f[5] += e.s.alive && e.s.different >= kVisible;
            results.push_back(std::move(e));
        }
        std::vector<size_t> order(results.size());
        for (size_t i = 0; i < order.size(); i++)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return results[a].s.score > results[b].s.score; });
        int alive = 0, visible = 0;
        for (auto &e : results)
        {
            alive += e.s.alive;
            visible += e.s.alive && e.s.different >= kVisible;
        }
        printf("moment %d: %zu variants, %d alive, %d of them visibly changed\n", m + 1, results.size(), alive, visible);
        for (size_t r = 0; r < 12 && r < order.size(); r++)
        {
            auto &e = results[order[r]];
            printf("  #%-2zu %.3f  diff %.2f lively %.2f (motion %.2f detail %.2f) code %4u  %-6s %s\n", r + 1, e.s.score,
                   e.s.different, e.s.lively, e.s.motion, e.s.detail, e.s.new_code, family_name(e.v.family), e.v.what.c_str());
        }
        if (!out_dir)
            continue;
        // The blind test: the 12 best and 12 random other survivors, shuffled under letters.
        std::vector<std::pair<size_t, std::string>> picks; // result, group
        for (size_t r = 0; r < order.size() && picks.size() < 12; r++)
            if (results[order[r]].s.alive)
                picks.push_back({ order[r], "top" });
        // The others: survivors that visibly changed something (CORRUPT_EXPLORE_ANY=1: any survivor),
        // so the test asks whether the order means anything among changes you can see.
        bool any = getenv("CORRUPT_EXPLORE_ANY");
        std::vector<size_t> rest;
        for (size_t r = 12; r < order.size(); r++)
            if (results[order[r]].s.alive && (any || results[order[r]].s.different >= kVisible))
                rest.push_back(order[r]);
        std::mt19937 shuffle(uint32_t(7 + m));
        std::shuffle(rest.begin(), rest.end(), shuffle);
        for (size_t i = 0; i < rest.size() && i < 12; i++)
            picks.push_back({ rest[i], "random" });
        std::shuffle(picks.begin(), picks.end(), shuffle);
        std::string dir = std::string(out_dir) + "/moment" + std::to_string(m + 1);
        std::ofstream key(dir + "/key.txt");
        for (size_t i = 0; i < picks.size(); i++)
        {
            auto &e = results[picks[i].first];
            auto run = play_variant(rig, from, &e.v.recipe, with_strip);
            auto again = score_run(run, control);
            std::string label(1, char('A' + i));
            headless::write_png(dir + "/" + label + ".png", headless::strip_of(run.kept));
            size_t rank = std::find(order.begin(), order.end(), picks[i].first) - order.begin() + 1;
            key << label << " " << picks[i].second << " rank " << rank << " score " << e.s.score << " (again "
                << again.score << ") diff " << e.s.different << " lively " << e.s.lively << " motion " << e.s.motion
                << " detail " << e.s.detail << " colours " << e.s.colours_ratio << " edges " << e.s.edges_ratio
                << " enddiff " << e.s.end_different << " id " << e.v.id << " code " << e.s.new_code << " " << family_name(e.v.family) << ": "
                << e.v.what << "\n";
        }
    }
    tracer.stop();
    S9xCorruptFrameHook = nullptr;
    printf("speed    %.0f ms a variant of %u frames (%.0f fps drawn): %.0f variants an hour per process\n",
           total_runs ? total_ms / total_runs : 0.0, window, total_runs ? total_runs * window * 1000.0 / total_ms : 0.0,
           total_runs ? 3600e3 / (total_ms / total_runs) : 0.0);
    printf("%-8s %5s %6s %8s %8s %9s %8s\n", "family", "runs", "alive", "crashed", "visible", "diff avg", "score avg");
    for (auto &[name, f] : fam)
        printf("%-8s %5.0f %5.0f%% %7.0f%% %7.0f%% %9.3f %9.4f\n", name.c_str(), f[0], 100 * f[1] / f[0], 100 * f[4] / f[0],
               100 * f[5] / f[0], f[2] / f[0], f[3] / f[0]);
    return 0;
}

// --placebo [variants=300] [moments=2]: does the explorer's score see corruption, or just
// another path (#81)? Per scene: 16 natural runs (placebos: the same buttons with one press
// shifted, dropped or added; no corruption) give normal play's range; 20 more placebos set
// each signal's bar (their most); then 30 held-out placebos and the variants are measured
// against it. A signal is worth something when held-out placebos rarely pass its bar and
// corruptions do. With CORRUPT_EXPLORE_OUT, 24 strips of 12 frames per scene for raters:
// 6 placebos, 6 top by today's score, 6 top by behaviour, 6 random survivors, with key.txt.
// Plan: docs/corruption/2026-11-06-placebo-plan.md.

struct PlaceboRow
{
    int group = 0; // 0 natural, 1 bar-setting placebo, 2 held-out placebo, 3 variant
    Family family = Family::Ram;
    std::string what;
    std::vector<Pads> pads; // the placebos'
    Recipe recipe;          // the variants'
    RunScore s;
    Signals g;
    bool alive = false;
};

constexpr int kSignals = 10;
const char *kSignalNames[kSignals] = { "score", "different", "apart", "new colours", "steady broken",
                                       "out of range", "new functions", "silenced", "sprite jumps", "new code" };
constexpr int kFirstBehaviour = 4; // from "steady broken" on: acts different

double signal_of(const PlaceboRow &r, int k)
{
    switch (k)
    {
    case 0: return r.s.score;
    case 1: return r.s.different;
    case 2: return r.g.apart;
    case 3: return r.g.new_colours;
    case 4: return r.g.steady_broken;
    case 5: return r.g.out_of_range;
    case 6: return r.g.new_functions;
    case 7: return r.g.silenced;
    case 8: return r.g.sprite_jumps;
    case 9: return r.s.new_code;
    }
    return 0;
}

struct PassCount
{
    int placebos = 0, placebos_past = 0, variants = 0, variants_past = 0;
};

int run_placebo(const Recipe &recipe, int frames, int variants, int moments)
{
    ExploreSetup setup;
    if (!setup.learn(recipe, frames, moments))
        return 1;
    auto &map = setup.map;
    const char *out_dir = getenv("CORRUPT_EXPLORE_OUT");
    const uint32_t window = 1200;
    // CORRUPT_PLACEBO_BAR: how many placebos set the bars (#84 measures 120 against 20).
    const int kNatural = 16, kHeldOut = 30;
    const int kBar = getenv("CORRUPT_PLACEBO_BAR") ? std::max(1, atoi(getenv("CORRUPT_PLACEBO_BAR"))) : 20;
    CallLog calls_log;
    RomTracer tracer; // new code, and the calls each run makes
    tracer.start(map, nullptr, &calls_log);
    S9xCorruptFrameHook = &frame_hook;
    ExploreRig rig{ access, rom, engine, std::span<uint8_t>(map.data(), map.size()) };

    // Plays one run and records its trace.
    auto play = [&](const ExploreStart &from, const Recipe *r, bool learn, StateTrace &trace,
                    std::vector<uint32_t> keep = {}) {
        trace = {};
        PlayOptions o;
        o.keep = std::move(keep);
        o.keep_learning = learn;
        auto after = [&](uint32_t f) { // after frame f - 1
            if (f > 0)
                calls_log.end_frame();
            if (f % kSampleEvery == 0)
                trace.wram.emplace_back(Memory.RAM, Memory.RAM + 0x20000);
            if (f > 0)
            {
                std::vector<uint8_t> o(kOamSize);
                for (size_t i = 0; i < kOamSize; i++)
                    o[i] = memory.read(Target::OAM, uint32_t(i));
                trace.oam.push_back(std::move(o));
            }
        };
        o.before_frame = [&](uint32_t f) {
            if (f == 0)
                calls_log.clear();
            after(f);
        };
        o.after_frames = [&] { after(uint32_t(from.pads.size())); };
        auto run = play_variant(rig, from, r, o);
        for (auto &[entry, n] : calls_log.frames_run())
            trace.calls[entry] = uint32_t(n);
        return run;
    };
    std::vector<uint32_t> strip_frames;
    for (int k = 0; k < 12; k++)
        strip_frames.push_back(window * (2 * k + 1) / 24);

    std::array<PassCount, kSignals> all{};
    std::map<std::string, std::array<PassCount, kSignals>> by_family;
    PassCount keep_line, strong; // today's score at its keep line (0.3) and at 1
    PassCount beyond, beyond_looks, beyond_acts; // #82's rule: beyond normal play, by the picture, by the code
    std::map<std::string, PassCount> beyond_by_family;
    for (int m = 0; m < moments; m++)
    {
        auto t0 = std::chrono::steady_clock::now();
        PseudoPlayer player(uint32_t(200 + m));
        player.menus = false;
        ExploreStart from;
        from.state = setup.starts[size_t(m)];
        for (uint32_t i = 0; i < window; i++)
            from.pads.push_back(player.next());
        StateTrace trace;
        auto control = play(from, nullptr, true, trace, strip_frames);
        if (control.crashed)
        {
            printf("moment %d (at %d): the control crashed (%s)\n", m + 1, setup.at[size_t(m)], control.ended.c_str());
            continue;
        }
        Envelope env;
        env.add(control, trace);
        std::vector<PlaceboRow> rows;
        auto placebo = [&](int group, uint64_t seed) {
            PlaceboRow row;
            row.group = group;
            ExploreStart p = from;
            p.pads = perturb(from.pads, seed, &row.what);
            row.pads = p.pads;
            auto run = play(p, nullptr, group == 0, trace);
            row.s = score_run(run, control);
            row.alive = row.s.alive;
            if (group == 0)
                env.add(run, trace);
            else
                row.g = env.measure(run, trace);
            rows.push_back(std::move(row));
        };
        for (int i = 0; i < kNatural - 1; i++) // the control is the 16th
            placebo(0, 1000 + uint64_t(m) * 1000 + uint64_t(i));
        env.finish(setup.reads);
        for (int i = 0; i < kBar; i++)
            placebo(1, 2000 + uint64_t(m) * 1000 + uint64_t(i));
        for (int i = 0; i < kHeldOut; i++)
            placebo(2, 3000 + uint64_t(m) * 1000 + uint64_t(i));
        uint64_t base = getenv("CORRUPT_EXPLORE_SEED") ? std::stoull(getenv("CORRUPT_EXPLORE_SEED")) : 0xE7E7;
        for (auto &v : make_variants(setup.knows, rom, size_t(variants), base + uint64_t(m), window))
        {
            PlaceboRow row;
            row.group = 3;
            row.family = v.family;
            row.what = v.what;
            row.recipe = v.recipe;
            auto run = play(from, &v.recipe, false, trace);
            row.s = score_run(run, control);
            row.alive = row.s.alive;
            std::vector<AddressRange> own;
            for (auto &rule : v.recipe.rules)
                own.push_back(rule.range);
            row.g = env.measure(run, trace, own);
            rows.push_back(std::move(row));
        }
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

        // Each signal's bar: the most any bar-setting placebo reached.
        std::array<double, kSignals> bar{};
        for (auto &r : rows)
            if (r.group == 1 && r.alive)
                for (int k = 0; k < kSignals; k++)
                    bar[size_t(k)] = std::max(bar[size_t(k)], signal_of(r, k));
        // #82: normal play's best from the same bar-setting placebos, and the verdict.
        NormalBest normal;
        normal.runs = uint32_t(kNatural + kBar);
        for (auto &r : rows)
            if (r.group == 1)
                normal.add(r.s, r.g);
        auto verdict = [&](const PlaceboRow &r) { return judge(r.s, r.g, normal); };
        std::array<PassCount, kSignals> here{};
        PassCount here_keep, here_beyond;
        for (auto &r : rows)
        {
            if (!r.alive || (r.group != 2 && r.group != 3))
                continue;
            bool is_placebo = r.group == 2;
            for (int k = 0; k < kSignals; k++)
            {
                bool past = signal_of(r, k) > bar[size_t(k)];
                for (auto *c : { &here[size_t(k)], &all[size_t(k)],
                                 is_placebo ? nullptr : &by_family[family_name(r.family)][size_t(k)] })
                {
                    if (!c)
                        continue;
                    (is_placebo ? c->placebos : c->variants)++;
                    (is_placebo ? c->placebos_past : c->variants_past) += past;
                }
            }
            for (auto [c, line] : { std::pair{ &here_keep, 0.3 }, std::pair{ &keep_line, 0.3 }, std::pair{ &strong, 1.0 } })
            {
                bool past = r.s.score >= line;
                (is_placebo ? c->placebos : c->variants)++;
                (is_placebo ? c->placebos_past : c->variants_past) += past;
            }
            auto v = verdict(r);
            bool by_looks = v.kept && r.s.score >= kMinScore && r.s.score > normal.score;
            for (auto [c, past] : { std::pair{ &here_beyond, v.kept }, std::pair{ &beyond, v.kept },
                                    std::pair{ &beyond_looks, by_looks }, std::pair{ &beyond_acts, v.kept && !by_looks },
                                    std::pair{ is_placebo ? nullptr : &beyond_by_family[family_name(r.family)], v.kept } })
            {
                if (!c)
                    continue;
                (is_placebo ? c->placebos : c->variants)++;
                (is_placebo ? c->placebos_past : c->variants_past) += past;
            }
        }
        // #84: the bar from many different sets of n bar-setting placebos: how far does the share
        // of variants (and held-out placebos) kept swing? Then a percentile bar (the 95th) from
        // all of them, the robust alternative.
        if (kBar >= 40)
        {
            std::vector<size_t> pool, held_rows, variant_rows;
            for (size_t i = 0; i < rows.size(); i++)
            {
                if (rows[i].group == 1)
                    pool.push_back(i);
                if (rows[i].group == 2 && rows[i].alive)
                    held_rows.push_back(i);
                if (rows[i].group == 3 && rows[i].alive)
                    variant_rows.push_back(i);
            }
            auto shares = [&](const NormalBest &n) {
                int v = 0, p = 0;
                for (auto i : variant_rows)
                    v += judge(rows[i].s, rows[i].g, n).kept;
                for (auto i : held_rows)
                    p += judge(rows[i].s, rows[i].g, n).kept;
                return std::pair{ variant_rows.empty() ? 0.0 : 100.0 * v / double(variant_rows.size()),
                                  held_rows.empty() ? 0.0 : 100.0 * p / double(held_rows.size()) };
            };
            std::mt19937 draw(uint32_t(77 + m));
            printf("  bar from n placebos (#84), 200 draws each: variants kept (10th-90th percentile, min-max), "
                   "held-out placebos kept (mean), bars' range\n");
            for (int n : { 10, 20, 40, 60, kBar })
            {
                if (n > int(pool.size()))
                    continue;
                int draws = n == int(pool.size()) ? 1 : 200;
                std::vector<double> v_share;
                double p_sum = 0;
                double s_lo = 1e9, s_hi = 0;
                uint32_t f_lo = UINT32_MAX, f_hi = 0, c_lo = UINT32_MAX, c_hi = 0;
                for (int d = 0; d < draws; d++)
                {
                    auto pick = pool;
                    std::shuffle(pick.begin(), pick.end(), draw);
                    NormalBest nb;
                    nb.runs = uint32_t(kNatural + n);
                    for (int k = 0; k < n; k++)
                        nb.add(rows[pick[size_t(k)]].s, rows[pick[size_t(k)]].g);
                    auto [vs, ps] = shares(nb);
                    v_share.push_back(vs);
                    p_sum += ps;
                    s_lo = std::min(s_lo, nb.score), s_hi = std::max(s_hi, nb.score);
                    f_lo = std::min(f_lo, nb.new_functions), f_hi = std::max(f_hi, nb.new_functions);
                    c_lo = std::min(c_lo, nb.new_code), c_hi = std::max(c_hi, nb.new_code);
                }
                std::sort(v_share.begin(), v_share.end());
                auto at = [&](double q) { return v_share[size_t(q * double(v_share.size() - 1) + 0.5)]; };
                printf("    n=%-4d variants %5.1f%%-%5.1f%% (%5.1f%%-%5.1f%%), placebos %4.1f%%; score bar %.2f-%.2f, "
                       "new functions %u-%u, new code %u-%u\n",
                       n, at(0.1), at(0.9), v_share.front(), v_share.back(), p_sum / draws, s_lo, s_hi, f_lo, f_hi, c_lo,
                       c_hi);
            }
            // The 95th percentile of each bar over all of them.
            auto pct95 = [&](auto get) {
                std::vector<double> v;
                for (auto i : pool)
                    if (rows[i].alive)
                        v.push_back(get(rows[i]));
                if (v.empty())
                    return 0.0;
                std::sort(v.begin(), v.end());
                return v[size_t(0.95 * double(v.size() - 1) + 0.5)];
            };
            NormalBest robust;
            robust.runs = uint32_t(kNatural + kBar);
            robust.score = pct95([](const PlaceboRow &r) { return r.s.score; });
            robust.new_functions = uint32_t(pct95([](const PlaceboRow &r) { return double(r.g.new_functions); }));
            robust.silenced = uint32_t(pct95([](const PlaceboRow &r) { return double(r.g.silenced); }));
            robust.new_code = uint32_t(pct95([](const PlaceboRow &r) { return double(r.s.new_code); }));
            auto [rv, rp] = shares(robust);
            printf("    95th percentile of all %d: variants %.1f%%, placebos %.1f%%\n", kBar, rv, rp);
        }
        int alive_v = here[0].variants;
        printf("moment %d (at %d): %zu runs in %.0f s; %d of %d held-out placebos and %d of %d variants alive\n", m + 1,
               setup.at[size_t(m)], rows.size() + 1, secs, here[0].placebos, kHeldOut, alive_v, variants);
        printf("  today's keep line (score 0.3+): %d of %d placebos, %d of %d variants\n", here_keep.placebos_past,
               here_keep.placebos, here_keep.variants_past, here_keep.variants);
        printf("  beyond normal play (#82, keep line %.3f): %d of %d placebos, %d of %d variants\n", normal.keep_line(),
               here_beyond.placebos_past, here_beyond.placebos, here_beyond.variants_past, here_beyond.variants);
        printf("  %-14s %10s %18s %18s\n", "signal", "bar", "placebos past it", "variants past it");
        for (int k = 0; k < kSignals; k++)
            printf("  %-14s %10.4f %10d of %3d %10d of %3d\n", kSignalNames[k], bar[size_t(k)], here[size_t(k)].placebos_past,
                   here[size_t(k)].placebos, here[size_t(k)].variants_past, here[size_t(k)].variants);

        if (!out_dir)
            continue;
        // The strips for the raters.
        auto behaviour = [&](const PlaceboRow &r) {
            int past = 0;
            double margin = 0;
            for (int k = kFirstBehaviour; k < kSignals; k++)
            {
                double v = signal_of(r, k), b = bar[size_t(k)];
                past += v > b;
                margin += v > b ? std::log2((v + 1e-3) / (b + 1e-3)) : 0;
            }
            return past * 1000.0 + margin;
        };
        std::vector<size_t> held, alive;
        for (size_t i = 0; i < rows.size(); i++)
        {
            if (rows[i].group == 2 && rows[i].alive)
                held.push_back(i);
            if (rows[i].group == 3 && rows[i].alive)
                alive.push_back(i);
        }
        std::mt19937 shuffle(uint32_t(11 + m));
        std::set<size_t> taken;
        std::vector<std::pair<size_t, std::string>> picks;
        auto take = [&](std::vector<size_t> from_list, const std::string &group, size_t n) {
            size_t got = 0;
            for (auto i : from_list)
                if (got < n && taken.insert(i).second)
                {
                    picks.push_back({ i, group });
                    got++;
                }
        };
        std::shuffle(held.begin(), held.end(), shuffle);
        take(held, "placebo", 6);
        // Today's top 6 by score against #82's top 6 by find (kept ones only); a run in both is "both".
        auto by_score = alive;
        std::stable_sort(by_score.begin(), by_score.end(), [&](size_t a, size_t b) { return rows[a].s.score > rows[b].s.score; });
        std::vector<size_t> by_find;
        for (auto i : alive)
            if (verdict(rows[i]).kept)
                by_find.push_back(i);
        std::stable_sort(by_find.begin(), by_find.end(),
                         [&](size_t a, size_t b) { return verdict(rows[a]).find > verdict(rows[b]).find; });
        std::vector<size_t> top_score(by_score.begin(), by_score.begin() + long(std::min<size_t>(6, by_score.size())));
        std::vector<size_t> top_find(by_find.begin(), by_find.begin() + long(std::min<size_t>(6, by_find.size())));
        std::vector<size_t> both, only_score, only_find;
        for (auto i : top_score)
            (std::count(top_find.begin(), top_find.end(), i) ? both : only_score).push_back(i);
        for (auto i : top_find)
            if (!std::count(top_score.begin(), top_score.end(), i))
                only_find.push_back(i);
        take(both, "both", 6);
        take(only_score, "top-score", 6);
        take(only_find, "top-find", 6);
        auto random = alive;
        std::shuffle(random.begin(), random.end(), shuffle);
        take(random, "random", 6);
        std::shuffle(picks.begin(), picks.end(), shuffle);

        std::string dir = std::string(out_dir) + "/moment" + std::to_string(m + 1);
        std::filesystem::create_directories(dir);
        headless::write_png(dir + "/control.png", headless::grid_of(control.kept, 6));
        std::ofstream key(dir + "/key.txt");
        key << "bars:";
        for (int k = 0; k < kSignals; k++)
            key << " " << kSignalNames[k] << "=" << bar[size_t(k)];
        key << " keep line=" << normal.keep_line() << "\n";
        for (size_t i = 0; i < picks.size(); i++)
        {
            auto &r = rows[picks[i].first];
            ExploreStart p = from;
            if (r.group == 2)
                p.pads = r.pads;
            auto run = play(p, r.group == 3 ? &r.recipe : nullptr, false, trace, strip_frames);
            std::string label(1, char('A' + i));
            headless::write_png(dir + "/" + label + ".png", headless::grid_of(run.kept, 6));
            key << label << " " << picks[i].second << " behaviour " << behaviour(r) << " | find " << verdict(r).find
                << " | kept " << verdict(r).kept;
            for (int k = 0; k < kSignals; k++)
                key << " | " << kSignalNames[k] << " " << signal_of(r, k);
            key << " | " << (r.group == 3 ? family_name(r.family) : "placebo") << ": " << r.what << "\n";
        }
    }
    tracer.stop();
    S9xCorruptFrameHook = nullptr;

    auto pct = [](int a, int b) { return b ? 100.0 * a / b : 0.0; };
    printf("all scenes\n");
    printf("  today's keep line (score 0.3+): placebos %.0f%% (%d of %d), variants %.0f%% (%d of %d)\n",
           pct(keep_line.placebos_past, keep_line.placebos), keep_line.placebos_past, keep_line.placebos,
           pct(keep_line.variants_past, keep_line.variants), keep_line.variants_past, keep_line.variants);
    printf("  score 1+:                       placebos %.0f%% (%d of %d), variants %.0f%% (%d of %d)\n",
           pct(strong.placebos_past, strong.placebos), strong.placebos_past, strong.placebos,
           pct(strong.variants_past, strong.variants), strong.variants_past, strong.variants);
    for (auto [label, c] : { std::pair{ "beyond normal play (#82): ", &beyond }, std::pair{ "  of which by the picture:  ", &beyond_looks },
                             std::pair{ "  of which by code only:    ", &beyond_acts } })
        printf("  %s     placebos %.1f%% (%d of %d), variants %.1f%% (%d of %d)\n", label, pct(c->placebos_past, c->placebos),
               c->placebos_past, c->placebos, pct(c->variants_past, c->variants), c->variants_past, c->variants);
    printf("  beyond normal play by family:");
    for (auto &[name, c] : beyond_by_family)
        printf(" %s %.1f%%", name.c_str(), pct(c.variants_past, c.variants));
    printf("\n");
    printf("  %-14s %16s %16s\n", "signal", "placebos past", "variants past");
    for (int k = 0; k < kSignals; k++)
        printf("  %-14s %15.1f%% %15.1f%%\n", kSignalNames[k], pct(all[size_t(k)].placebos_past, all[size_t(k)].placebos),
               pct(all[size_t(k)].variants_past, all[size_t(k)].variants));
    printf("  variants past the bar, by family:\n  %-8s", "family");
    for (int k = 0; k < kSignals; k++)
        printf(" %8.8s", kSignalNames[k]);
    printf("\n");
    for (auto &[name, c] : by_family)
    {
        printf("  %-8s", name.c_str());
        for (int k = 0; k < kSignals; k++)
            printf(" %7.0f%%", pct(c[size_t(k)].variants_past, c[size_t(k)].variants));
        printf("\n");
    }
    return 0;
}

// --script-swaps [seeds=10] [count=2]: does a script swap (#44) beat cruder changes to the same
// script bytes? The pseudo-player plays CORRUPT_CLIP_LEAD frames (default 5000) while the tracer
// learns the script engines; then `frames` more are played clean from there, learning on, and the
// usable places the game read in them are where changes go (each arm replays the same frames
// from the same moment, so a change there runs unless an earlier one sent the game elsewhere). Per seed, `count` of those
// are changed four ways from the same moment, with the same buttons, unguarded: swapped for
// another command of the same length, one argument nudged by 1 or 2 (#44's other op), set to any
// other command of the engine (any length), set
// to a random byte, and left alone. Per arm: how often the game read a changed byte, and of those
// runs how many are still running and moving at the end, ended on another picture than clean,
// and ran code the clean run never did.
int run_script_swaps(int frames, int seeds, int count)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 5000;
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    ScriptLog log;
    {
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        if (!tracer.start(map))
            return 1;
        tracer.note_scripts(&log, clean);
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < lead * 7 / 10;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
        tracer.stop();
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
            pads.push_back(p.next());
    }
    struct Run
    {
        bool read = false, running = false, moving = false;
        uint64_t last_picture = 0;
        std::vector<uint8_t> code; // codeflag per ROM byte, as run
    };
    auto play = [&](const std::vector<uint32_t> &changed, ScriptLog *learn) {
        Run r;
        CodeMap seen(Memory.CalculatedSize);
        RomTracer tracer;
        tracer.start(seen);
        if (learn)
            tracer.note_scripts(learn, clean);
        int moving_late = 0, nmi_late = 0;
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            auto signals = access.sample();
            if (signals.picture_valid && signals.picture_hash != picture && i >= frames - 300)
                moving_late++;
            if (signals.nmi_enabled && i >= frames - 300)
                nmi_late++;
            if (signals.picture_valid)
                picture = signals.picture_hash;
        }
        tracer.stop();
        auto end = access.sample();
        for (auto o : changed)
            r.read |= (seen.at(o) & codeflag::Data) != 0;
        r.running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
        r.moving = r.running && moving_late >= 3;
        r.last_picture = picture;
        r.code = seen.flags();
        return r;
    };
    // The clean window teaches the log too: the places it runs, which every arm replays up to the
    // change (as on a kept moment, or a script that runs again).
    headless::load_state(start);
    Run base = play({}, &log);
    auto engines = find_script_engines(log);
    auto slots = script_slots(engines, 0, uint32_t(clean.size() - 1), std::nullopt, false);
    std::vector<size_t> upcoming; // slots the clean game reads in the window
    for (size_t i = 0; i < slots.size(); i++)
        if (base.code[slots[i].offset] & codeflag::Data)
            upcoming.push_back(i);
    printf("scripts  %zu engines after %d + %d frames of pseudo-play; %zu places to swap, %zu of them read in the last %d\n",
           engines.size(), lead, frames, slots.size(), upcoming.size(), frames);
    if (upcoming.empty())
        return 1;
    auto new_code = [&](const Run &r) {
        size_t n = 0;
        for (size_t o = 0; o < r.code.size(); o++)
            n += (r.code[o] & codeflag::Opcode) && !(base.code[o] & codeflag::Opcode);
        return n;
    };
    struct Arm
    {
        const char *name;
        int runs = 0, read = 0, running = 0, moving = 0, differed = 0, new_code = 0, lively = 0, acting = 0;
    };
    Arm arms[5] = { { "swap" }, { "nudge" }, { "any-cmd" }, { "random" }, { "clean" } };
    for (int seed = 1; seed <= seeds; seed++)
    {
        Rng pick_rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL);
        std::vector<size_t> picks;
        for (int i = 0; i < count && picks.size() < upcoming.size(); i++)
        {
            size_t p = upcoming[size_t(pick_rng.range(0, int64_t(upcoming.size()) - 1))];
            if (std::find(picks.begin(), picks.end(), p) == picks.end())
                picks.push_back(p);
        }
        for (int a = 0; a < 5; a++)
        {
            std::vector<uint32_t> changed;
            headless::load_state(start);
            rom.restore_clean();
            Rng rng{ uint64_t(seed) * 31 + uint64_t(a) };
            for (auto p : picks)
            {
                auto &sl = slots[p];
                if (a == 1)
                {
                    // One argument a little off (a 1-byte command has none: nothing changes).
                    if (sl.length < 2)
                        continue;
                    uint32_t at = sl.offset + uint32_t(rng.range(1, sl.length - 1));
                    int delta = int(rng.range(1, 2)) * (rng.range(0, 1) ? 1 : -1);
                    rom.write(Target::ROM, at, uint8_t(clean[at] + delta));
                    changed.push_back(at);
                    continue;
                }
                changed.push_back(sl.offset);
                uint8_t now = sl.value;
                if (a == 0)
                    now = sl.others[size_t(rng.range(0, int64_t(sl.others.size()) - 1))];
                else if (a == 2)
                {
                    // Any other command of the engine whose place this is, whatever its length.
                    std::vector<uint8_t> any;
                    for (auto &e : engines)
                        for (auto &pl : e.places)
                            if (pl.offset == sl.offset)
                                for (auto &[v, c] : e.commands)
                                    if (v != sl.value)
                                        any.push_back(v);
                    if (!any.empty())
                        now = any[size_t(rng.range(0, int64_t(any.size()) - 1))];
                }
                else if (a == 3)
                    do
                        now = uint8_t(rng.range(0, 255));
                    while (now == sl.value);
                if (now != sl.value)
                    rom.write(Target::ROM, sl.offset, now);
            }
            Run r = play(changed, nullptr);
            auto &arm = arms[a];
            arm.runs++;
            bool counted = a == 4 || r.read;
            arm.read += r.read;
            if (!counted)
                continue;
            arm.running += r.running;
            arm.moving += r.moving;
            arm.differed += r.last_picture != base.last_picture;
            arm.new_code += new_code(r) > 0;
            arm.lively += r.moving && r.last_picture != base.last_picture; // kept going, and it shows
            arm.acting += r.moving && new_code(r) > 0; // kept going, and the game acted otherwise (#81's clean signal)
            if (getenv("CORRUPT_SCRIPT_VERBOSE"))
                printf("  seed %2d %-7s %s%s, %zu new code bytes\n", seed, arm.name,
                       r.moving ? "moving " : r.running ? "running" : "stopped", r.read ? ", read" : "", new_code(r));
        }
    }
    rom.restore_clean();
    for (auto &a : arms)
    {
        int n = std::string(a.name) == "clean" ? a.runs : a.read;
        printf("%-8s read a changed byte in %2d of %d runs; of those %2d running, %2d moving, %2d ended on another "
               "picture than clean, %2d ran new code, %2d moving and on another picture, %2d moving and ran new code\n",
               a.name, a.read, a.runs, a.running, a.moving, a.differed, a.new_code, a.lively, a.acting);
        (void)n;
    }
    return 0;
}

// --scripts: script engines (#43). The pseudo-player plays `frames` frames after the warmup
// (Start and Select in the first half only) while the tracer notes every indexed jump with
// the ROM data reads just before it; then prints the engines found: the jump, which read held
// the command and the bias (X = 2 x command + bias), how many dispatches the rule explains,
// the commands, how many script bytes and where, and each command's length where it shows.
// CORRUPT_SCRIPTS_OUT=<file> also writes the log in the library's format (scripts.<user>.json).
int run_scripts(int frames)
{
    CodeMap map(Memory.CalculatedSize);
    JumpLog jumps;
    ScriptLog log;
    RomTracer tracer;
    if (!tracer.start(map, &jumps))
        return 1;
    tracer.note_scripts(&log, std::span<const uint8_t>(rom.clean().data(), rom.clean().size()));
    auto start = headless::save_state();
    auto play = [&] {
        PseudoPlayer p(100);
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; i++)
        {
            p.menus = i < frames / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    double with_s = play();
    tracer.stop();
    // What noting scripts costs: the same frames from the same start, the tracer without it.
    headless::load_state(start);
    {
        CodeMap again(Memory.CalculatedSize);
        JumpLog jumps_again;
        RomTracer plain;
        plain.start(again, &jumps_again);
        double without_s = play();
        plain.stop();
        printf("time     %.2f s with the script log, %.2f s without (the tracer and jumps both times)\n", with_s, without_s);
    }
    auto where = SnesCoreAccess::rom_addresses();
    auto addr = [&](uint32_t o) { return hex_address(o, Target::ROM) + " ($" + hex(where.cpu_address(o).value_or(0)) + ")"; };
    size_t total = 0;
    for (auto &[site, s] : log.all())
        total += s.dispatches;
    printf("scripts  %zu indirect-jump sites, %zu dispatches noted in %d frames\n", log.size(), total, frames);
    {
        std::map<std::pair<uint32_t, uint8_t>, std::pair<uint32_t, size_t>> by_site; // hits, targets
        for (auto &[k, seen] : jumps.all())
        {
            auto &b = by_site[{ k.site, seen.opcode }];
            b.first += seen.hits;
            b.second++;
        }
        std::vector<std::pair<uint32_t, std::pair<uint32_t, uint8_t>>> top;
        for (auto &[k, b] : by_site)
            top.push_back({ b.first, k });
        std::sort(top.rbegin(), top.rend());
        printf("jumps    %zu indirect-jump sites; busiest:\n", by_site.size());
        for (size_t i = 0; i < top.size() && i < 25; i++)
        {
            auto [site, op] = top[i].second;
            printf("         %s op %02X: %u hits, %zu targets\n", addr(site).c_str(), op, top[i].first,
                   by_site[{ site, op }].second);
        }
    }
    auto engines = find_script_engines(log);
    for (auto &e : engines)
    {
        int known = 0, usable = 0;
        for (auto &[v, c] : e.commands)
            known += c.length > 0, usable += c.usable();
        printf("ENGINE site %s%s: index = %d x command + %X fits %u of %u dispatches; %zu commands (%d with a length, %d usable), %zu places (%zu usable), %.0f%% sequential\n",
               addr(e.site).c_str(), e.through_pointer ? " (through RAM)" : "", e.stride, e.bias, e.dispatches,
               e.site_dispatches, e.commands.size(), known, usable, e.places.size(), e.usable_places().size(),
               100 * e.sequential);
        printf("         places %s .. %s\n", addr(e.first).c_str(), addr(e.last).c_str());
        printf("        ");
        int shown = 0;
        for (auto &[v, c] : e.commands)
            if (shown++ < 64)
                printf(" %02X:%s%s", v, c.length ? std::to_string(c.length).c_str() : "?", c.branchy ? "b" : "");
        printf("\n");
    }
    if (const char *out = getenv("CORRUPT_SCRIPTS_OUT"))
    {
        std::ofstream(out, std::ios::binary) << encode_script_log(log, Memory.CalculatedSize, Memory.ROMCRC32);
        printf("file     %s\n", out);
    }
    size_t candidates = 0;
    for (auto &[site, s] : log.all())
        candidates += s.candidates.size();
    printf("log      %zu sites, %zu candidate rules kept\n", log.size(), candidates);
    return 0;
}

// --states: state variables (#28). The pseudo-player plays `frames` frames after the warmup
// (Start and Select in the first half only) while the tracer notes every indirect jump with the
// work RAM reads just before it; then prints the variables found: the jump, the rule, the slots
// and every value held, and what noting costs over the tracer alone. CORRUPT_STATES_OUT=<file> also
// writes the log in the library's format (states.<user>.json).
int run_states(int frames)
{
    S9xCorruptFrameHook = [] { access.note_frame_start(); }; // what the frame began with
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    auto start = headless::save_state();
    StateLog log;
    JumpLog jumps;
    auto play = [&](StateLog *states, JumpLog &into) {
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        tracer.start(map, &into);
        tracer.note_states(states, clean);
        PseudoPlayer p(100);
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; i++)
        {
            p.menus = i < frames / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
        tracer.stop();
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    double with_s = play(&log, jumps);
    headless::load_state(start);
    JumpLog again;
    double without_s = play(nullptr, again);
    printf("time     %.2f s with the state log, %.2f s without (the tracer and jumps both times)\n", with_s, without_s);

    std::set<uint32_t> jump_sites;
    size_t jump_hits = 0, noted = 0, pairs = 0;
    for (auto &[k, seen] : jumps.all())
        jump_sites.insert(k.site), jump_hits += seen.hits;
    for (auto &[site, s] : log.all())
    {
        pairs += s.seen.size();
        for (auto &[index, seen] : s.indexes)
            noted += seen.count;
    }
    auto t0 = std::chrono::steady_clock::now();
    auto vars = find_state_variables(log);
    auto took = [](auto from) { return 1000 * std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count(); };
    double find_ms = took(t0), worst_ms = 0; // the app looks at one jump a frame
    for (auto &[site, seen] : log.all())
    {
        t0 = std::chrono::steady_clock::now();
        find_site_variables(site, &seen, nullptr);
        worst_ms = std::max(worst_ms, took(t0));
    }
    auto file = encode_state_log(log, Memory.CalculatedSize, Memory.ROMCRC32);
    std::string error;
    auto back = decode_state_log(file, Memory.CalculatedSize, Memory.ROMCRC32, error);
    printf("file     %zu KB; finding took %.1f ms, %.1f at most for one jump; read back, %zu variables %s\n", file.size() / 1024, find_ms, worst_ms,
           back ? find_state_variables(*back).size() : 0, error.c_str());
    std::set<uint32_t> sites, slots;
    for (auto &v : vars)
    {
        sites.insert(v.site);
        for (auto &s : v.places)
            slots.insert(s.address);
    }
    printf("states   %zu jump sites (%zu jumps), %zu with an index (%zu jumps); %zu variables at %zu sites, %zu places, "
           "%zu pairs kept\n", jump_sites.size(), jump_hits, log.all().size(), noted, vars.size(), sites.size(), slots.size(), pairs);
    auto where = SnesCoreAccess::rom_addresses();
    for (auto &v : vars)
    {
        printf("STATE $%s%s index = %d x value + %X: %u jumps, %zu slots, %zu values\n        ",
               hex(where.cpu_address(v.site).value_or(0)).c_str(), v.through_pointer ? " (through RAM)" : "", v.stride, v.bias, v.runs,
               v.places.size(), v.values.size());
        for (size_t i = 0; i < v.places.size() && i < 12; i++)
            printf(" $%s%s", hex(0x7E0000 + v.places[i].address).c_str(), v.places[i].wide ? "w" : "");
        printf("%s\n        ", v.places.size() > 12 ? " ..." : "");
        size_t shown = 0;
        for (auto &[value, held] : v.values)
            if (shown++ < 24)
                printf(" %X:%u", value, held.runs);
        printf("\n");
    }
    if (const char *out = getenv("CORRUPT_STATES_OUT"))
    {
        std::ofstream(out, std::ios::binary) << file;
        printf("file     %s\n", out);
    }
    return 0;
}

// --sounds: what the game tells the sound chip while it plays (#136). Per port, the bytes it wrote in
// frames without a transfer (at most 12 writes), and how often it read one back.
int run_sounds(int frames)
{
    struct Port
    {
        std::map<int, int> values;
        int writes = 0, reads = 0, changes = 0, last = -1;
    };
    static Port ports[4];
    static std::vector<std::pair<int, uint8_t>> now;
    static int read_now[4];
    static std::array<int, 4> script_reads;
    S9xSoundPortHook = [](int p, uint8 b, bool8 write) -> uint8 {
        if (write)
            now.push_back({ p, b });
        else
            read_now[p]++;
        return b;
    };
    PseudoPlayer p(100);
    int transfers = 0;
    for (int i = 0; i < frames; i++)
    {
        p.menus = i < frames / 3;
        access.set_pads(p.next());
        now.clear();
        std::fill(read_now, read_now + 4, 0);
        headless::run_frames(1);
        if (now.size() > 12)
        {
            transfers++;
            continue;
        }
        if (getenv("CORRUPT_SOUNDS_LOG") && !now.empty())
        {
            printf("%5d:", i);
            for (auto [port, b] : now)
                printf(" %d<%02X", port, b);
            printf("  reads %d %d %d %d\n", read_now[0], read_now[1], read_now[2], read_now[3]);
        }
        for (auto [port, b] : now)
        {
            auto &q = ports[port];
            q.writes++;
            q.changes += b != q.last;
            q.last = b;
            q.values[b]++;
        }
        for (int q = 0; q < 4; q++)
            ports[q].reads += read_now[q];
    }
    S9xSoundPortHook = nullptr;
    printf("transfers in %d of %d frames\n", transfers, frames);
    for (int q = 0; q < 4; q++)
    {
        printf("port %d  %d writes, %d changes, %d reads, %zu values:", q, ports[q].writes, ports[q].changes, ports[q].reads, ports[q].values.size());
        int n = 0;
        for (auto [v, c] : ports[q].values)
            if (n++ < 40)
                printf(" %02X:%d", v, c);
        printf("\n");
    }
    return 0;
}

// --pictures: what the game sends to video memory (#137), by size: how many different sources, from the ROM or work RAM, and how often.
int run_pictures(int frames)
{
    struct Size
    {
        std::map<uint32_t, int> from;
        int times = 0, frames = 0, last = -1, odd = 0;
    };
    static std::map<int, Size> sizes;
    static int now;
    S9xPictureHook = [](uint32 from, int count, uint32 to) -> uint32 {
        if (getenv("CORRUPT_PICTURES_DUMP"))
            printf("# %d %06X %d %04X %d\n", now, from, count, to, int(((to * 2 - PPU.OBJNameBase) & 0xFFFF) < 0x2000 || ((to * 2 - PPU.OBJNameBase - PPU.OBJNameSelect) & 0xFFFF) < 0x2000));
        auto &s = sizes[count];
        s.from[from]++;
        s.times++;
        s.frames += s.last != now;
        s.last = now;
        return from;
    };
    PseudoPlayer p(100);
    for (now = 0; now < frames; now++)
    {
        p.menus = now < frames / 3;
        access.set_pads(p.next());
        headless::run_frames(1);
    }
    S9xPictureHook = nullptr;
    if (getenv("CORRUPT_PICTURES_DUMP"))
        for (auto &[n, s] : sizes)
            for (auto &[from, times] : s.from)
                printf("@ %d %06X %d\n", n, from, times);
    std::vector<std::pair<int, int>> order;
    for (auto &[n, s] : sizes)
        order.push_back({ s.times, n });
    std::sort(order.rbegin(), order.rend());
    for (size_t i = 0; i < order.size() && i < 14; i++)
    {
        auto &s = sizes[order[i].second];
        int rom = 0;
        for (auto &[from, times] : s.from)
            rom += (from >> 17) != 0x3F && !((from & 0x40FFFF) < 0x2000);
        printf("%6d bytes: %6d times in %5d frames, from %4zu places, %4d in the ROM\n", order[i].second, s.times, s.frames, s.from.size(), rom);
    }
    return 0;
}

// --looks [tries=40]: everything drawn as something else (#137), as the app tries them. The pseudo-player
// plays `warmup` frames; then `frames` with the same buttons clean and with each look on. How many
// run on, with the same work RAM at the end as clean, and how much of the picture is another.
int run_looks(int frames, int lead, int tries)
{
    PseudoPlayer player(100);
    for (int i = 0; i < lead; i++)
    {
        player.menus = i < lead / 2;
        access.set_pads(player.next());
        headless::run_frames(1);
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    for (int i = 0; i < frames; i++)
        pads.push_back(player.next());
    std::vector<Picture> clean;
    std::vector<uint8_t> ram;
    LookPicker picker(7);
    int on = 0, same = 0, differ = 0;
    double apart = 0;
    for (int t = 0; t <= tries; t++)
    {
        headless::load_state(start);
        auto look = t ? picker.next(int(memory.size(Target::ROM) / picture::kFarStep)) : Look{};
        memory.write(Target::PICTURE, picture::SpriteNear, look.sprite_near);
        memory.write(Target::PICTURE, picture::SpriteFar, look.sprite_far);
        memory.write(Target::PICTURE, picture::LayerNear, look.layer_near);
        memory.write(Target::PICTURE, picture::LayerFar, look.layer_far);
        uint32_t reboots = access.sample().reboots;
        double most = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            if (i % 30 != 29)
                continue;
            Picture p;
            access.picture(p, false);
            if (!t)
                clean.push_back(std::move(p));
            else
                most = std::max(most, differing_share(clean[size_t(i / 30)], p));
        }
        auto end = access.sample();
        std::vector<uint8_t> now(Memory.RAM, Memory.RAM + 0x20000);
        if (!t)
        {
            ram = now;
            continue;
        }
        on += !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots;
        same += now == ram;
        differ += most > 0.0005;
        apart += most;
    }
    clear_chips(memory);
    printf("looks    %d of %d run on, %d with the same work RAM as clean, %d look different, %.1f%% of the picture at most on average\n", on, tries, same, differ,
           100 * apart / tries);
    return 0;
}

// --worn [seeds=4]: a processor that gets things wrong (#138). In a share of the places where the game adds, compares,
// counts or multiplies, always the same ones, the answer is one off. Per kind and share: running, moving, how much of the
// picture differs, and the ROM's own bytes changed by one in as many places as control.
namespace worn
{
CpuBytes set{};
std::set<uint32_t> sites, all;
int hook(uint32 pc, int kind) // the app's, counting
{
    if (!set[size_t(kind) * 2])
        return 0;
    all.insert(pc);
    int off = cpu_slip(set, pc, kind);
    if (off)
        sites.insert(pc);
    return off;
}
} // namespace worn
int run_worn(int frames, int lead, int seeds, const char *only)
{
    PseudoPlayer player(100);
    for (int i = 0; i < lead; i++)
    {
        player.menus = i < lead / 2;
        access.set_pads(player.next());
        headless::run_frames(1);
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    player.menus = false;
    for (int i = 0; i < frames; i++)
        pads.push_back(player.next());
    std::vector<Picture> clean;
    auto play = [&](bool first, double &most, double &mean) {
        headless::load_state(start);
        S9xSlipHook = first ? nullptr : &worn::hook;
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        int moving = 0, n = 0;
        most = mean = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            auto now = access.sample();
            moving += i >= frames - 300 && now.picture_valid && now.picture_hash != picture;
            picture = now.picture_hash;
            if (i % 30 != 29)
                continue;
            Picture p;
            access.picture(p, false);
            if (first)
                clean.push_back(std::move(p));
            else
            {
                double d = differing_share(clean[size_t(i / 30)], p);
                most = std::max(most, d), mean += d, n++;
            }
        }
        mean /= std::max(1, n);
        auto end = access.sample();
        return !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots ? (moving >= 3 ? 2 : 1) : 0;
    };
    double most, mean;
    int c = play(true, most, mean);
    printf("worn     clean %s\n", c == 2 ? "moves" : "STILL");
    const char *names[] = { "sums", "compares", "counts", "products", "all" };
    for (int kind = 0; kind < 5; kind++)
        for (uint32_t share : { 3u, 13u, 26u, 51u })
        {
            if (only && atoi(only) != kind)
                continue;
            int running = 0, moving = 0, visible = 0;
            double m = 0;
            size_t sites = 0, all = 0;
            for (int s = 1; s <= seeds; s++)
            {
                worn::set = {};
                for (size_t k = 0; k < 4; k++)
                    if (kind == 4 || kind == int(k))
                        worn::set[2 * k] = uint8_t(s % 2 ? 1 : -1), worn::set[2 * k + 1] = uint8_t(share);
                worn::set[cpu::Arrangement] = uint8_t(s);
                worn::sites.clear(), worn::all.clear();
                int r = play(false, most, mean);
                S9xSlipHook = nullptr;
                running += r > 0, moving += r == 2, visible += r == 2 && most > 0.0005;
                m += r == 2 ? mean : 0;
                sites += worn::sites.size(), all += worn::all.size();
            }
            printf("  %-9s %3.0f%% of places (%zu of %zu): %d of %d run, %d move, %d of those look different, %.1f%% of the picture\n", names[kind], share / 2.56,
                   sites / size_t(seeds), all / size_t(seeds), running, seeds, moving, visible, 100 * m / std::max(1, moving));
            fflush(stdout);
        }
    return 0;
}

// --one-sum: each single place that adds, compares or counts in `frames` frames from here, wrong by one and by eight, alone (#140).
// How many show, stand still, stop or are static; how alike they are; and of the 5% mixes that show, how many one place of theirs explains.
int run_one_sum(int frames, int lead, int most_places)
{
    PseudoPlayer player(100);
    for (int i = 0; i < lead; i++)
    {
        player.menus = i < lead / 2;
        access.set_pads(player.next());
        headless::run_frames(1);
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    player.menus = false;
    for (int i = 0; i < frames; i++)
        pads.push_back(player.next());
    static std::map<uint32_t, int> kinds; // each place that ran, and its kind
    static std::set<uint32_t> at;
    static int by = 1;
    struct Run
    {
        std::vector<Picture> looks;
        bool on = false, moving = false;
        std::vector<uint8_t> ram;
    };
    auto play = [&](int (*hook)(uint32, int)) {
        Run r;
        headless::load_state(start);
        S9xSlipHook = hook;
        uint32_t reboots = access.sample().reboots;
        std::set<uint64_t> last;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            if (i >= frames - 60)
                last.insert(access.sample().picture_hash);
            if (i % 10 == 9)
                access.picture(r.looks.emplace_back(), false);
        }
        auto end = access.sample();
        r.on = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots;
        r.moving = last.size() > 1;
        r.ram.assign(Memory.RAM, Memory.RAM + 0x20000);
        S9xSlipHook = nullptr;
        return r;
    };
    auto clean = play([](uint32 pc, int kind) { kinds[pc] = kind; return 0; });
    auto one = [](uint32 pc, int) { return at.count(pc) ? by : 0; };
    auto apart = [&](const Run &r) {
        double most = 0;
        for (size_t i = 0; i < r.looks.size(); i++)
            most = std::max(most, differing_share(clean.looks[i], r.looks[i]));
        return most;
    };
    size_t per[4] = {};
    for (auto &[pc, k] : kinds)
        per[k]++;
    printf("places   %zu sums, %zu comparisons, %zu counts, %zu products; clean %s\n", per[0], per[1], per[2], per[3], clean.moving ? "moves" : "STILL");
    std::map<uint32_t, RunSign> signs; // of those by one that show
    std::vector<int> offs{ 1, 8 };
    if (getenv("CORRUPT_OFFS")) // how far can it be turned (#141)?
        offs = { -64, -16, -4, 4, 16, 64 };
    for (int off : offs)
        for (int kind = 0; kind < 3; kind++)
        {
            int tried = 0, same = 0, shows = 0, still = 0, stops = 0, wrecks = 0;
            WhatIfs fresh;
            int news = 0, small = 0;
            by = off;
            for (auto &[pc, k] : kinds)
            {
                if (k != kind || (most_places && tried >= most_places))
                    continue;
                tried++;
                at = { pc };
                auto r = play(one);
                double d = apart(r);
                same += r.ram == clean.ram && d == 0;
                if (!r.on)
                    stops++;
                else if (d <= 0.0005)
                    continue;
                else if (!r.moving)
                    still++;
                else if (ends_wrecked(r.looks, clean.looks))
                    wrecks++;
                else
                {
                    shows++;
                    small += d < 0.1;
                    if (off == 1)
                        signs[pc] = sign_of(r.looks, clean.looks);
                    size_t far = 0;
                    double f = 0;
                    for (size_t i = 0; i < r.looks.size(); i++)
                        if (double a = differing_share(clean.looks[i], r.looks[i]); a > f)
                            f = a, far = i;
                    if (fresh.take({ .kind = FunctionEffect::Shows, .apart = d, .with = r.looks[far], .without = clean.looks[far] }))
                    {
                        news++;
                        printf("find     $%06X %s %+d %.1f%%\n", pc, kind == 0 ? "sum" : kind == 1 ? "compare" : "count", off, 100 * d);
                    }
                }
            }
            printf("one      %-9s by %d: %d tried, %d change nothing at all, %d show (%d under a tenth of the picture), %d unlike each other; %d stand still, %d static, %d stop\n",
                   kind == 0 ? "sums" : kind == 1 ? "compares" : "counts", off, tried, same, shows, small, news, still, wrecks, stops);
            fflush(stdout);
        }
    // Does one place explain a mix?
    int mixes = 0, explained = 0;
    static CpuBytes set;
    static std::set<uint32_t> used;
    for (int s = 1; s <= 20; s++)
    {
        set = {};
        set[cpu::SumsOff] = 1, set[cpu::SumsPlaces] = 13, set[cpu::Arrangement] = uint8_t(s);
        used.clear();
        auto r = play([](uint32 pc, int kind) { int off = cpu_slip(set, pc, kind); if (off) used.insert(pc); return off; });
        if (!r.on || !r.moving || apart(r) <= 0.0005)
            continue;
        mixes++;
        auto look = sign_of(r.looks, clean.looks);
        explained += std::any_of(used.begin(), used.end(), [&](uint32_t pc) { return signs.count(pc) && looks_like(signs[pc], look); });
    }
    printf("mixes    %d of 20 show; %d of those look like one of their places alone\n", mixes, explained);
    return 0;
}

// --sound-swaps [seeds=5]: does a game go on when its orders to the sound chip change places (#136)? The
// pseudo-player plays `warmup` more frames while the orders are learned, then `frames` from there, the same
// buttons in every arm. Per run: still running, still moving, the same last picture, the share of
// tenths of a second that sound unlike the clean run, and that are silent where the clean run isn't.
int run_sound_swaps(int frames, int lead, int seeds)
{
    headless::hear(true);
    auto &orders = sound_orders();
    watch_sound_orders();
    PseudoPlayer player(100);
    for (int i = 0; i < lead; i++)
    {
        player.menus = i < lead / 2;
        access.set_pads(player.next());
        orders.begin_frame();
        headless::run_frames(1);
        orders.end_frame();
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    for (int i = 0; i < frames; i++)
        pads.push_back(player.next());
    struct Run
    {
        bool on = false, moving = false;
        uint64_t picture = 0, swapped = 0;
        std::vector<double> loud, bright; // per tenth of a second
    };
    auto play = [&](int how, uint64_t seed) {
        Run r;
        headless::load_state(start);
        Rng rng(seed);
        auto swaps = orders.mix(rng);
        for (auto &s : swaps)
            if (how == 2)
                s.plays = uint8_t(rng.range(1, SoundOrders::kCommands - 1));
        r.swapped = swaps.size();
        orders.set_swaps(how ? swaps : std::vector<SoundSwap>{});
        for (size_t i = 0; how == 1 && seed == 7919 && i < swaps.size(); i++) // for a recipe
            printf("%s{\"port\": %d, \"asked\": %d, \"plays\": %d}%s", i ? ", " : "", swaps[i].port, swaps[i].asked, swaps[i].plays, i + 1 < swaps.size() ? "" : "\n");
        uint32_t reboots = access.sample().reboots;
        headless::take_sound();
        int late = 0, nmi = 0;
        double loud = 0, steps = 0, count = 0;
        int last = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            if (!how) // it teaches the sounds of these seconds too
                orders.begin_frame();
            headless::run_frames(1);
            orders.end_frame();
            auto s = access.sample();
            if (i >= frames - 600)
            {
                late += s.picture_valid && s.picture_hash != r.picture;
                nmi += s.nmi_enabled;
            }
            if (s.picture_valid)
                r.picture = s.picture_hash;
            for (int v : headless::take_sound())
            {
                loud += std::abs(v);
                steps += std::abs(v - last);
                last = v;
                count++;
            }
            if (i % 6 == 5)
            {
                r.loud.push_back(loud / std::max(1.0, count));
                r.bright.push_back(steps / std::max(1.0, count));
                loud = steps = count = 0;
            }
        }
        auto end = access.sample();
        r.on = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi || late);
        r.moving = r.on && late >= 3;
        return r;
    };
    Run clean = play(0, 0);
    printf("clean    %s, %s\n", clean.on ? "running" : "STOPPED", clean.moving ? "moving" : "still");
    for (auto &o : orders.orders())
        printf("%d:%02X x%u  ", o.port, o.number, o.times);
    printf("\n");
    const char *names[] = { "", "mixed", "any" };
    for (int a = 1; a <= 2; a++)
    {
        int on = 0, moving = 0, same = 0;
        double unlike = 0, silent = 0, swapped = 0;
        for (int s = 1; s <= seeds; s++)
        {
            Run r = play(a, uint64_t(s) * 7919);
            on += r.on;
            moving += r.moving;
            same += r.picture == clean.picture;
            swapped += double(r.swapped);
            for (size_t i = 0; i < r.loud.size(); i++)
            {
                auto far = [](double x, double y) { return std::abs(x - y) > 40 + 0.25 * std::max(x, y); };
                unlike += far(r.loud[i], clean.loud[i]) || far(r.bright[i], clean.bright[i]);
                silent += r.loud[i] < 10 && clean.loud[i] >= 100;
            }
        }
        double tenths = double(clean.loud.size()) * seeds / 100;
        printf("%-8s %d of %d running, %d moving, %d the same last picture; %.0f numbers swapped, %.0f%% sounds unlike, %.0f%% silent\n", names[a], on, seeds,
               moving, same, swapped / seeds, unlike / tenths, silent / tenths);
        fflush(stdout);
    }
    orders.set_swaps({});
    return 0;
}

// --words [shown=60] [seconds]: the game's own words (#133): its letters, how many there are, and
// some. With seconds, plays that long with every one changed, against cruder changes in the same places.
int run_words(size_t shown, int seconds)
{
    auto clean = rom.clean();
    auto began = std::chrono::steady_clock::now();
    auto found = find_words(clean);
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    if (!found.letters)
    {
        printf("words    none: no text that reads as English (%.2f s)\n", took);
        return 0;
    }
    auto byte = [](std::optional<uint8_t> b) { return b ? hex(*b) : std::string("none"); };
    printf("words    a=%s A=%s space=%s; %zu words, %zu different (%.2f s)\n", hex(found.letters->lower).c_str(),
           byte(found.letters->upper).c_str(), byte(found.letters->space).c_str(), found.words.size(), found.texts.size(), took);
    for (size_t i = 0; i < shown && !found.words.empty(); i++)
        printf("%s ", found.text(found.words[i * found.words.size() / shown], clean).c_str());
    printf("\n");
    if (!seconds)
        return 0;

    // Does the game go on with every word changed? From power on, `seconds` of pseudo-play, five
    // seeds each: other words, letters mixed up, any letters in their place, any bytes in their place.
    auto words = std::make_shared<const GameWords>(std::move(found));
    auto aim = aim_words(words, 0, uint32_t(clean.size() - 1), {});
    std::vector<uint32_t> all(aim.at.size());
    std::iota(all.begin(), all.end(), 0u);
    auto start = headless::save_state();
    const char *arms[] = { "clean", "words", "mixed", "letters", "bytes" };
    int frames = seconds * 60;
    for (int a = 0; a < 5; a++)
    {
        int on = 0, moving = 0;
        for (int seed = 1; seed <= (a ? 5 : 1); seed++)
        {
            headless::load_state(start);
            rom.restore_clean();
            Rng rng{ uint64_t(seed) * 77 + uint64_t(a) };
            Op op;
            op.type = OpType::WordSwap;
            op.scramble = a == 2;
            if (a == 1 || a == 2)
                apply_word_swap(aim, all, op, rom, rng);
            for (auto &w : words->words)
                for (uint32_t i = w.offset; a > 2 && i < w.offset + w.length; i++)
                    rom.write(Target::ROM, i, a == 3 ? uint8_t(words->letters->lower + rng.range(0, 25)) : uint8_t(rng.range(0, 255)));
            PseudoPlayer p(100);
            uint32_t reboots = access.sample().reboots;
            uint64_t picture = 0;
            int late = 0, nmi = 0;
            for (int i = 0; i < frames; i++)
            {
                p.menus = i < frames / 2;
                access.set_pads(p.next());
                headless::run_frames(1);
                auto s = access.sample();
                if (i >= frames - 600)
                {
                    late += s.picture_valid && s.picture_hash != picture;
                    nmi += s.nmi_enabled;
                }
                if (s.picture_valid)
                    picture = s.picture_hash;
            }
            auto end = access.sample();
            bool runs = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi || late);
            on += runs;
            moving += runs && late >= 3;
        }
        printf("%-8s %d of %d still running after %d s, %d moving\n", arms[a], on, a ? 5 : 1, seconds, moving);
        fflush(stdout);
    }
    rom.restore_clean();
    return 0;
}

// --state-jumps [seeds=10] [moments=4]: is a value a state variable has held (#33) a better thing
// to write there than another byte? The pseudo-player plays CORRUPT_CLIP_LEAD frames (default
// 5000) while the tracer learns, and what follows is a moment; `moments` of them, each by another
// player, none where the game stands still. From each,
// `frames` are played clean, learning on; the slots the game dispatched on within the first two
// seconds are the ones to write. Per seed one of them gets, once, on the first frame: another
// held value (one that picks another routine), any other byte, the value plus one, or nothing;
// the same buttons, unguarded. Per arm: still running, moving, ended on another picture than
// clean, ran code the clean run never did, and both moving and acting, with a sign test of the
// first two arms over the paired runs.
int run_state_jumps(int frames, int seeds, int moments)
{
    S9xCorruptFrameHook = [] { access.note_frame_start(); }; // what the frame began with
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 5000;
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    struct Run
    {
        bool running = false, moving = false;
        uint64_t last_picture = 0;
        std::vector<uint8_t> code;
    };
    auto play = [&](const std::vector<Pads> &pads, StateLog *learn, StateLog *early) {
        Run r;
        CodeMap seen(Memory.CalculatedSize);
        RomTracer tracer;
        tracer.start(seen);
        int moving_late = 0, nmi_late = 0, n = int(pads.size());
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        tracer.note_states(early ? early : learn, clean);
        for (int i = 0; i < n; i++)
        {
            if (early && i == 120)
                tracer.note_states(learn, clean);
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            auto signals = access.sample();
            if (i >= n - 300)
            {
                moving_late += signals.picture_valid && signals.picture_hash != picture;
                nmi_late += signals.nmi_enabled;
            }
            if (signals.picture_valid)
                picture = signals.picture_hash;
        }
        tracer.stop();
        auto end = access.sample();
        r.running = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && (nmi_late || moving_late);
        r.moving = r.running && moving_late >= 3;
        r.last_picture = picture;
        r.code = seen.flags();
        return r;
    };
    auto buttons = [&](uint32_t seed, int count, int menus_until) {
        PseudoPlayer p(seed);
        std::vector<Pads> pads;
        for (int i = 0; i < count; i++)
        {
            p.menus = i < menus_until;
            pads.push_back(p.next());
        }
        return pads;
    };

    // Everything learned first, so a slot's held values don't depend on which moment is tried.
    StateLog log;
    struct Moment
    {
        std::vector<uint8_t> state;
        std::vector<Pads> pads;
        Run base;
        StateLog early;
    };
    std::vector<Moment> kept;
    uint32_t player_seed = getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100;
    auto beginning = headless::save_state();
    int players = 0;
    for (; players < 5 * moments && int(kept.size()) < moments; players++)
    {
        // A new player each time, so the moments are different scenes; one that ends up paused,
        // or where no jump picks anything, says nothing.
        headless::load_state(beginning);
        play(buttons(player_seed + uint32_t(players), lead, lead * 7 / 10), &log, nullptr);
        Moment k;
        k.state = headless::save_state();
        k.pads = buttons(4242 + uint32_t(players), frames, 0);
        k.base = play(k.pads, &log, &k.early);
        log.merge(k.early);
        if (k.base.moving && !k.early.empty())
            kept.push_back(std::move(k));
    }
    printf("moments  %zu kept from %d players\n", kept.size(), players);
    auto vars = find_state_variables(log);

    struct Arm
    {
        const char *name;
        int runs = 0, running = 0, moving = 0, differed = 0, new_code = 0, acting = 0;
    };
    Arm arms[4] = { { "held" }, { "random" }, { "plus-one" }, { "clean" } };
    int held_only = 0, random_only = 0;
    std::set<uint32_t> tried;
    for (int m = 0; m < int(kept.size()); m++)
    {
        auto &k = kept[size_t(m)];
        // The slots in play: read before a jump they explain in the first two seconds.
        std::vector<std::pair<const StateVariable *, const StateSlot *>> live;
        for (auto &v : vars)
        {
            auto s = k.early.all().find(v.site);
            if (s == k.early.all().end())
                continue;
            for (auto &slot : v.places)
                for (auto &[key, seen] : s->second.seen)
                    if (auto r = StateLog::read_of(key); r.address == slot.address && r.wide == slot.wide)
                    {
                        live.push_back({ &v, &slot });
                        break;
                    }
        }
        printf("moment %d %s: %zu slots in play\n", m + 1, k.base.moving ? "moving" : "STILL", live.size());
        if (live.empty() || !k.base.moving)
            continue;
        for (int seed = 1; seed <= seeds; seed++)
        {
            Rng rng(uint64_t(seed + 1000 * m) * 0x9E3779B97F4A7C15ULL);
            // A variable first, then a slot of it: sixteen enemies don't drown the game mode.
            std::vector<const StateVariable *> which;
            for (auto &[v, s] : live)
                if (std::find(which.begin(), which.end(), v) == which.end())
                    which.push_back(v);
            auto *v = which[size_t(rng.range(0, int64_t(which.size()) - 1))];
            std::vector<const StateSlot *> of;
            for (auto &[w, s] : live)
                if (w == v)
                    of.push_back(s);
            auto *slot = of[size_t(rng.range(0, int64_t(of.size()) - 1))];
            headless::load_state(k.state);
            // Two bytes only when the variable's values need them.
            bool two = slot->wide && v->values.rbegin()->first > 255;
            int top = two ? 0xFFFF : 0xFF;
            auto put = [&](int value) {
                memory.write(Target::WRAM, slot->address, uint8_t(value));
                if (two)
                    memory.write(Target::WRAM, slot->address + 1, uint8_t(value >> 8));
            };
            int now = memory.read(Target::WRAM, slot->address) | (two ? memory.read(Target::WRAM, slot->address + 1) << 8 : 0);
            auto at = v->values.find(uint16_t(now));
            std::vector<int> others;
            for (auto &[value, held] : v->values)
                if (value != now && (at == v->values.end() || held.target != at->second.target))
                    others.push_back(value);
            if (others.empty())
                continue;
            tried.insert(slot->address);
            int any;
            do
                any = int(rng.range(0, top));
            while (any == now);
            int writes[4] = { others[size_t(rng.range(0, int64_t(others.size()) - 1))], any, (now + 1) & top, now };
            bool acting[4];
            for (int a = 0; a < 4; a++)
            {
                headless::load_state(k.state);
                put(writes[a]);
                Run r = play(k.pads, nullptr, nullptr);
                bool acts = false;
                for (size_t o = 0; o < r.code.size() && !acts; o++)
                    acts = (r.code[o] & codeflag::Opcode) && !(k.base.code[o] & codeflag::Opcode);
                auto &arm = arms[a];
                arm.runs++;
                arm.running += r.running;
                arm.moving += r.moving;
                arm.differed += r.last_picture != k.base.last_picture;
                arm.new_code += acts;
                acting[a] = r.moving && acts;
                arm.acting += acting[a];
                if (getenv("CORRUPT_STATE_VERBOSE"))
                    printf("  %d/%02d $%s %02X->%02X %-8s %s%s%s\n", m + 1, seed, hex(0x7E0000 + slot->address).c_str(), now, writes[a], arm.name,
                           r.moving ? "moving" : r.running ? "still" : "stopped", acts ? ", new code" : "",
                           r.last_picture != k.base.last_picture ? ", other picture" : "");
            }
            held_only += acting[0] && !acting[1];
            random_only += acting[1] && !acting[0];
        }
    }
    printf("jumps    %zu variables learned, %zu places tried\n", vars.size(), tried.size());
    for (auto &a : arms)
        printf("%-8s of %3d: %3d running, %3d moving, %3d on another picture, %3d ran new code, %3d MOVING AND ACTING\n", a.name,
               a.runs, a.running, a.moving, a.differed, a.new_code, a.acting);
    printf("paired   only held moves and acts %d, only random %d\n", held_only, random_only);
    return 0;
}

// --tables: ROM tables (#27) found while the pseudo-player plays `frames` frames, and what noting
// indexed reads costs over the tracer alone.
int run_tables(int frames)
{
    auto start = headless::save_state();
    TableLog log;
    auto play = [&](TableLog *into) {
        headless::load_state(start);
        CodeMap map(Memory.CalculatedSize);
        RomTracer tracer;
        tracer.start(map);
        tracer.note_tables(into);
        PseudoPlayer p(100);
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; i++)
        {
            p.menus = i < frames / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    double with_s = play(&log), without_s = play(nullptr);
    size_t loops = 0;
    for (auto &[key, r] : log.all())
        loops += r.loop;
    auto t0 = std::chrono::steady_clock::now();
    auto tables = find_tables(log);
    double ms = 1000 * std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    size_t records = 0, several = 0;
    for (auto &t : tables)
        records += t.records.size(), several += t.columns.size() > 1;
    printf("time     %.2f s noting indexed reads, %.2f s without; finding took %.1f ms\n", with_s, without_s, ms);
    printf("tables   %zu from %zu reads (%zu are loops); %zu of several columns, %zu records in all\n", tables.size(),
           log.all().size(), loops, several, records);
    auto where = SnesCoreAccess::rom_addresses();
    for (size_t n = 0; n < tables.size() && n < 40; n++)
    {
        auto &t = tables[n];
        printf("TABLE $%s..$%s  %zu columns, %zu records, stride %u, %zu instructions\n",
               hex(where.cpu_address(t.first).value_or(0)).c_str(), hex(where.cpu_address(t.last).value_or(0)).c_str(),
               t.columns.size(), t.records.size(), t.stride, t.sites.size());
    }
    return 0;
}

// --records [seeds=10] [moments=5]: do record ops (#36) beat random bytes in the same places? The
// same moments of pseudo-play; a table the game reads within the run; one change: two records
// swapped, one column shuffled, one field nudged in every record, random bytes where the swap
// wrote (random) or the shuffle did (scatter), or nothing.
// Unguarded. What counts is moving at the end and visibly different (2% of the picture for half
// a second) on the way.
int run_records(int frames, int seeds, int moments)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 5000;
    uint32_t player_seed = getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100;
    constexpr int kLookEvery = 10; // frames between pictures compared
    struct Run
    {
        bool moving = false, visible = false;
        std::vector<Picture> pictures;
    };
    auto play = [&](const std::vector<Pads> &pads, TableLog *a, TableLog *b, const Run *base, bool look) {
        Run r;
        CodeMap seen(Memory.CalculatedSize);
        RomTracer tracer;
        if (a)
        {
            tracer.start(seen);
            tracer.note_tables(a);
        }
        int late = 0, in_a_row = 0, n = int(pads.size());
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        for (int i = 0; i < n; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            auto signals = access.sample();
            if (signals.picture_valid)
            {
                late += i >= n - 300 && signals.picture_hash != picture;
                picture = signals.picture_hash;
            }
            if (!look || i % kLookEvery)
                continue;
            Picture now;
            access.picture(now, false);
            if (base)
            {
                in_a_row = differing_share(base->pictures[size_t(i / kLookEvery)], now) > 0.02 ? in_a_row + 1 : 0;
                r.visible |= in_a_row >= 30 / kLookEvery;
            }
            else
                r.pictures.push_back(std::move(now));
        }
        if (a && b)
            *b = *a;
        auto end = access.sample();
        r.moving = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
        return r;
    };
    auto buttons = [](uint32_t seed, int count, int menus_until) {
        PseudoPlayer p(seed);
        std::vector<Pads> pads;
        for (int i = 0; i < count; i++)
        {
            p.menus = i < menus_until;
            pads.push_back(p.next());
        }
        return pads;
    };
    struct Moment
    {
        std::vector<uint8_t> state;
        std::vector<Pads> pads;
        Run base;
        TableLog window;
    };
    TableLog log;
    std::vector<Moment> kept;
    auto beginning = headless::save_state();
    for (int n = 0; n < 5 * moments && int(kept.size()) < moments; n++)
    {
        headless::load_state(beginning);
        play(buttons(player_seed + uint32_t(n), lead, lead * 7 / 10), &log, nullptr, nullptr, false);
        Moment k;
        k.state = headless::save_state();
        k.pads = buttons(4242 + uint32_t(n), frames, 0);
        play(k.pads, &k.window, nullptr, nullptr, false);
        headless::load_state(k.state);
        play(k.pads, &log, nullptr, nullptr, false);
        headless::load_state(k.state);
        k.base = play(k.pads, nullptr, nullptr, nullptr, true); // as the arms run
        if (k.base.moving)
            kept.push_back(std::move(k));
    }
    auto tables = find_tables(log);
    printf("moments  %zu; %zu tables\n", kept.size(), tables.size());
    // "random" writes where the swap did, "scatter" where the shuffle did, so each has its control.
    enum { Swap, Shuffle, Nudge, Random, Scatter, Clean, kArms };
    const char *names[] = { "swap", "shuffle", "nudge", "random", "scatter", "clean" };
    // CORRUPT_ARMS=shuffle,nudge,scatter plays only those.
    std::string chosen = getenv("CORRUPT_ARMS") ? getenv("CORRUPT_ARMS") : "";
    auto plays = [&](int arm) { return chosen.empty() || ("," + chosen + ",").find(std::string(",") + names[arm] + ",") != std::string::npos; };
    constexpr int pairs[][2] = { { Swap, Random }, { Shuffle, Scatter }, { Nudge, Scatter } };
    int runs = 0, moving[kArms] = {}, visible[kArms] = {}, both[kArms] = {}, only[3] = {}, only_random[3] = {};
    size_t bytes[kArms] = {};
    std::set<uint32_t> tried;
    auto clean = rom.clean();
    auto in_rom = [&](int64_t o) { return o >= 0 && o < int64_t(clean.size()); };
    for (size_t m = 0; m < kept.size(); m++)
    {
        auto &k = kept[m];
        // The tables read in this window, and which of their records.
        std::vector<std::pair<const RomTable *, std::vector<uint16_t>>> live;
        for (auto &t : tables)
        {
            std::set<uint16_t> used;
            for (auto &[key, r] : k.window.all())
                if (t.sites.count(key.site))
                    for (auto &[index, n] : r.indexes)
                        if (t.records.count(index))
                            used.insert(index);
            if (!used.empty())
                live.push_back({ &t, { used.begin(), used.end() } });
        }
        printf("moment   %zu: %zu tables read\n", m + 1, live.size());
        for (int seed = 1; seed <= seeds && !live.empty(); seed++)
        {
            Rng rng(uint64_t(seed + 1000 * int(m)) * 0x9E3779B97F4A7C15ULL);
            auto pick = [&](size_t n) { return size_t(rng.range(0, int64_t(n) - 1)); };
            using Bytes = std::map<uint32_t, uint8_t>;
            Bytes changes[kArms];
            // Until a pick changes something: many records share a column's value.
            for (int attempt = 0; attempt < 50 && (changes[0].empty() || changes[1].empty() || changes[2].empty()); attempt++)
            {
                for (auto &c : changes)
                    c.clear();
                auto &[t, used] = live[pick(live.size())];
                std::vector<uint16_t> all;
                for (auto &[index, n] : t->records)
                    all.push_back(index);
                uint16_t a = used[pick(used.size())], b = all[pick(all.size())];
                auto set = [&](Bytes &to, int64_t at, uint8_t value) {
                    if (in_rom(at) && clean[size_t(at)] != value)
                        to[uint32_t(at)] = value;
                };
                auto byte = [&](int64_t at) { return in_rom(at) ? clean[size_t(at)] : uint8_t(0); };
                for (auto &c : t->columns)
                    for (int i = 0; i <= int(c.wide); i++)
                    {
                        set(changes[0], c.zero + a + i, byte(c.zero + b + i));
                        set(changes[0], c.zero + b + i, byte(c.zero + a + i));
                    }
                auto &column = t->columns[pick(t->columns.size())];
                auto dealt = all;
                for (size_t i = dealt.size(); i > 1; i--)
                    std::swap(dealt[i - 1], dealt[pick(i)]);
                for (size_t i = 0; i < all.size(); i++)
                    for (int n = 0; n <= int(column.wide); n++)
                        set(changes[1], column.zero + all[i] + n, byte(column.zero + dealt[i] + n));
                int by = int(rng.range(1, 4)) * (rng.range(0, 1) ? 1 : -1);
                for (auto index : all)
                    set(changes[Nudge], column.zero + index, uint8_t(byte(column.zero + index) + by));
                for (auto &[at, value] : changes[Swap])
                    changes[Random][at] = uint8_t(rng.range(0, 255));
                for (auto &[at, value] : changes[Shuffle])
                    changes[Scatter][at] = uint8_t(rng.range(0, 255));
                tried.insert(t->first);
            }
            if (changes[0].empty() || changes[1].empty())
                continue;
            runs++;
            bool good[kArms] = {};
            for (int arm = 0; arm < kArms; arm++)
            {
                if (!plays(arm))
                    continue;
                bytes[arm] += changes[arm].size();
                headless::load_state(k.state);
                for (auto &[at, value] : changes[arm])
                    rom.write(Target::ROM, at, value);
                Run r = play(k.pads, nullptr, nullptr, &k.base, true);
                rom.restore_clean();
                moving[arm] += r.moving;
                visible[arm] += r.visible;
                good[arm] = r.moving && r.visible;
                both[arm] += good[arm];
            }
            for (int p = 0; p < 3; p++)
            {
                only[p] += good[pairs[p][0]] && !good[pairs[p][1]];
                only_random[p] += good[pairs[p][1]] && !good[pairs[p][0]];
            }
        }
    }
    printf("tables   %zu tried\n", tried.size());
    for (int arm = 0; arm < kArms; arm++)
        if (plays(arm))
            printf("%-8s of %3d: %3d moving, %3d visible, %3d MOVING AND VISIBLE; %.0f bytes each\n", names[arm], runs, moving[arm],
                   visible[arm], both[arm], double(bytes[arm]) / std::max(runs, 1));
    for (int p = 0; p < 3; p++)
        if (plays(pairs[p][0]) && plays(pairs[p][1]))
            printf("paired   %s alone %d, %s alone %d\n", names[pairs[p][0]], only[p], names[pairs[p][1]], only_random[p]);
    return 0;
}

// Writes a state variable only values it has held (#37's experiment): the nearest, or none.
class HeldOnly : public MemoryAccess
{
  public:
    HeldOnly(MemoryAccess &inner, const std::vector<StateVariable> &vars) : inner(inner)
    {
        for (auto &v : vars)
            for (auto &s : v.places)
            {
                bool two = s.wide && v.values.rbegin()->first > 255;
                for (auto &[value, seen] : v.values)
                    if (!two)
                        allowed[s.address].insert(uint8_t(value));
                if (two)
                    allowed[s.address];
                if (s.wide)
                    allowed[s.address + 1]; // nothing: the high byte stays
            }
    }
    size_t size(Target t) const override { return inner.size(t); }
    uint8_t read(Target t, uint32_t o) const override { return inner.read(t, o); }
    const uint8_t *data(Target t) const override { return inner.data(t); }
    void write(Target t, uint32_t o, uint8_t value) override
    {
        auto at = t == Target::WRAM ? allowed.find(o) : allowed.end();
        if (at != allowed.end())
        {
            hits++;
            if (!bounding)
                return inner.write(t, o, value);
            if (at->second.empty())
                return;
            uint8_t best = *at->second.begin();
            for (uint8_t v : at->second)
                if (std::abs(int(v) - value) < std::abs(int(best) - value))
                    best = v;
            value = best;
        }
        inner.write(t, o, value);
    }
    bool bounding = false;
    size_t hits = 0;

  private:
    MemoryAccess &inner;
    std::map<uint32_t, std::set<uint8_t>> allowed;
};
MemoryAccess *through = nullptr; // what run_state_rules' frame hook has the engine write to

// --state-rules [seeds=5] [moments=3]: rules played from moments of pseudo-play with the guard
// on, as the app plays them: a state jump every 5 s through the engine (#33), then the given
// recipe as it is, and with the state variables held to values they have held (#37). Counts
// rollbacks, and whether the game still moves and ran code the clean run didn't.
int run_state_rules(const Recipe &recipe, int frames, int seeds, int moments)
{
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 5000;
    uint32_t player_seed = getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100;
    struct Run
    {
        int rollbacks = 0;
        bool gave_up = false, moving = false, acting = false;
        size_t writes = 0, hits = 0;
        std::vector<uint8_t> code;
    };
    StateLog log;
    auto play = [&](const std::vector<Pads> &pads, const Recipe *r, StateLog *learn, HeldOnly *mem) {
        Run out;
        CodeMap seen(Memory.CalculatedSize);
        StateLog unused;
        RomTracer tracer;
        tracer.start(seen);
        tracer.note_states(learn ? learn : &unused, clean);
        tracer.learn_states(learn != nullptr);
        CrashGuard guard;
        S9xCorruptFrameHook = [] { access.note_frame_start(); };
        if (r)
        {
            guard.set_policy(r->crash_policy.value_or(PolicyKind::Reroll));
            guard.set_detector_config(r->crash_detection.value_or(DetectorConfig{}));
            engine.set_recipe(*r);
            start_run();
            guard.between_frames(engine, access);
            through = mem;
            mem->hits = 0;
            S9xCorruptFrameHook = [] {
                engine.on_frame(*through);
                access.note_frame_start();
            };
        }
        int moving_late = 0;
        uint64_t picture = 0;
        for (size_t i = 0; i < pads.size(); i++)
        {
            access.set_pads(pads[i]);
            headless::run_frames(1);
            auto signals = access.sample();
            if (signals.picture_valid)
            {
                moving_late += i + 300 >= pads.size() && signals.picture_hash != picture;
                picture = signals.picture_hash;
            }
            if (!r)
                continue;
            auto what = guard.between_frames(engine, access);
            if (what.kind == GuardOutcome::Nothing)
                continue;
            out.rollbacks++;
            RomTracer::forget_state_reads();
            if (what.kind == GuardOutcome::GaveUp)
            {
                out.gave_up = true;
                break;
            }
        }
        tracer.stop();
        S9xCorruptFrameHook = nullptr;
        if (r)
        {
            out.writes = engine.event_log().size();
            out.hits = mem->hits;
            engine.set_active(false);
        }
        out.moving = !out.gave_up && moving_late >= 3;
        out.code = seen.flags();
        return out;
    };
    auto buttons = [](uint32_t seed, int count, int menus_until) {
        PseudoPlayer p(seed);
        std::vector<Pads> pads;
        for (int i = 0; i < count; i++)
        {
            p.menus = i < menus_until;
            pads.push_back(p.next());
        }
        return pads;
    };
    struct Moment
    {
        std::vector<uint8_t> state;
        std::vector<Pads> pads;
        Run base;
    };
    std::vector<Moment> kept;
    auto beginning = headless::save_state();
    for (int n = 0; n < 5 * moments && int(kept.size()) < moments; n++)
    {
        headless::load_state(beginning);
        play(buttons(player_seed + uint32_t(n), lead, lead * 7 / 10), nullptr, &log, nullptr);
        Moment k;
        k.state = headless::save_state();
        k.pads = buttons(4242 + uint32_t(n), frames, 0);
        k.base = play(k.pads, nullptr, &log, nullptr);
        if (k.base.moving)
            kept.push_back(std::move(k));
    }
    auto vars = find_state_variables(log);
    size_t places = 0;
    for (auto &v : vars)
        places += v.places.size();
    printf("moments  %zu; %zu state variables, %zu places\n", kept.size(), vars.size(), places);
    engine.set_state_variables([&] { return vars; }, &RomTracer::state_in_play);
    Recipe jumps;
    jumps.name = "state jump";
    Rule jump;
    jump.range = { Target::WRAM, 0, 0x1FFFF };
    jump.op.type = OpType::StateJump;
    jump.when.type = TriggerType::EveryFrames;
    jump.when.every = 300;
    jumps.rules = { jump };
    HeldOnly mem(memory, vars);
    struct Arm
    {
        const char *name;
        const Recipe *recipe;
        bool bounded;
        int runs = 0, rollbacks = 0, gave_up = 0, moving = 0, acting = 0;
        size_t writes = 0, hits = 0;
    };
    Arm arms[3] = { { "jump", &jumps, false }, { "recipe", &recipe, false }, { "bounded", &recipe, true } };
    int fewer = 0, more = 0, differ = 0;
    for (auto &k : kept)
        for (int seed = 1; seed <= seeds; seed++)
        {
            int rollbacks[3];
            size_t hits[3];
            for (int a = 0; a < 3; a++)
            {
                Recipe r = *arms[a].recipe;
                r.seed = 1000 + uint64_t(seed);
                headless::load_state(k.state);
                mem.bounding = arms[a].bounded;
                Run got = play(k.pads, &r, nullptr, &mem);
                bool acts = false;
                for (size_t o = 0; o < got.code.size() && !acts; o++)
                    acts = (got.code[o] & codeflag::Opcode) && !(k.base.code[o] & codeflag::Opcode);
                rollbacks[a] = got.rollbacks;
                hits[a] = got.hits;
                arms[a].runs++;
                arms[a].rollbacks += got.rollbacks;
                arms[a].gave_up += got.gave_up;
                arms[a].moving += got.moving;
                arms[a].acting += got.moving && acts;
                arms[a].writes += got.writes;
                arms[a].hits += got.hits;
            }
            fewer += rollbacks[2] < rollbacks[1];
            more += rollbacks[2] > rollbacks[1];
            differ += hits[1] > 0;
        }
    for (auto &a : arms)
        printf("%-8s of %3d: %3d rollbacks, %2d gave up, %3d moving, %3d moving and acting; %zu writes, %zu on a state\n",
               a.name, a.runs, a.rollbacks, a.gave_up, a.moving, a.acting, a.writes, a.hits);
    printf("paired   bounded has fewer rollbacks in %d, more in %d; %d of %d runs hit a state at all\n", fewer, more, differ,
           arms[1].runs);
    engine.set_state_variables({}, {});
    return 0;
}

// --ram-kinds [seeds=6] [moments=4]: does aiming at work RAM by behaviour (#96) help? From the
// same moments, buttons and seeds, `frames` frames with the guard on: 3 random bytes in all of
// work RAM every 30 frames, any byte against only one kind. Prints per kind the rollbacks, the
// runs still moving at the end, and in how many frames the picture differs from the untouched
// run; and against any byte, in how many pairs it had fewer or more rollbacks (two-sided sign
// test); "none" writes nothing, so its rollbacks are the guard's own. CORRUPT_ARMS=any,none plays
// only those. "alarm" lines are what the crash detector says of the untouched run: false alarms. The recipe file isn't used. Also what the watch costs a frame.
int run_ram_kinds(int frames, int seeds, int moments)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 5000;
    static RamBehaviour watch;
    static double spent;
    static size_t looks;
    struct Run
    {
        int rollbacks = 0;
        bool gave_up = false, moving = false;
        int blanked = 0; // frames that ended with the screen off
        std::vector<uint64_t> pictures;
        std::vector<std::string> alarms; // untouched play only: what the crash detector says of it
    };
    auto play = [&](const std::vector<Pads> &pads, const Recipe *r) {
        Run out;
        CrashGuard guard;
        static bool corrupting;
        corrupting = r;
        if (r)
        {
            guard.set_policy(PolicyKind::Reroll);
            engine.set_recipe(*r);
            start_run();
            guard.between_frames(engine, access);
        }
        S9xCorruptFrameHook = [] {
            std::span<const uint8_t> ram(memory.data(Target::WRAM), memory.size(Target::WRAM));
            auto t0 = std::chrono::steady_clock::now();
            watch.look(ram);
            auto t1 = std::chrono::steady_clock::now();
            if (corrupting)
                engine.on_frame(memory);
            auto t2 = std::chrono::steady_clock::now();
            watch.wrote(ram);
            spent += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t2 + (t1 - t0)).count();
            looks++;
            access.note_frame_start();
        };
        int moving_late = 0;
        uint64_t picture = 0;
        CrashDetector untouched;
        for (size_t i = 0; i < pads.size(); i++)
        {
            access.set_pads(pads[i]);
            headless::run_frames(1);
            auto signals = access.sample();
            if (!r)
                if (auto v = untouched.observe(i + 1, signals))
                    out.alarms.push_back(v->text);
            if (signals.picture_valid)
            {
                moving_late += i + 300 >= pads.size() && signals.picture_hash != picture;
                picture = signals.picture_hash;
            }
            out.blanked += signals.forced_blank || signals.brightness == 0;
            out.pictures.push_back(picture);
            if (!r)
                continue;
            auto what = guard.between_frames(engine, access);
            if (what.kind == GuardOutcome::Nothing)
                continue;
            out.rollbacks++;
            watch.skip();
            if (getenv("CORRUPT_KINDS_WHY"))
                printf("why      %s seed %llu, frame %zu: %s\n", r->name.c_str(), (unsigned long long)r->seed, i, what.summary.c_str());
            if (what.kind == GuardOutcome::GaveUp)
            {
                out.gave_up = true;
                break;
            }
        }
        S9xCorruptFrameHook = nullptr;
        if (r)
            engine.set_active(false);
        out.moving = !out.gave_up && moving_late >= 3;
        return out;
    };
    auto buttons = [](uint32_t seed, int count, int menus_until) {
        PseudoPlayer p(seed);
        std::vector<Pads> pads;
        for (int i = 0; i < count; i++)
        {
            p.menus = i < menus_until;
            pads.push_back(p.next());
        }
        return pads;
    };
    struct Moment
    {
        std::vector<uint8_t> state;
        std::vector<Pads> pads;
        RamBehaviour watched;
        Run base;
    };
    std::vector<Moment> kept;
    auto beginning = headless::save_state();
    for (int n = 0; n < 5 * moments && int(kept.size()) < moments; n++)
    {
        headless::load_state(beginning);
        watch.forget();
        play(buttons(100 + uint32_t(n), lead, lead * 7 / 10), nullptr);
        Moment k;
        k.state = headless::save_state();
        k.watched = watch;
        k.pads = buttons(4242 + uint32_t(n), frames, 0);
        k.base = play(k.pads, nullptr);
        if (!k.base.moving)
            continue;
        std::array<size_t, kRamKinds> many{};
        for (auto kind : k.watched.kinds())
            many[kind]++;
        size_t changes = 0;
        for (size_t i = 1; i < k.base.pictures.size(); i++)
            changes += k.base.pictures[i] != k.base.pictures[i - 1];
        printf("moment   %zu: untouched, the picture changes in %zu of %d frames, the screen is off at the end of %d;",
               kept.size() + 1, changes, frames, k.base.blanked);
        for (int i = 0; i < kRamKinds; i++)
            printf(" %zu %s%s", many[size_t(i)], ram_kind_name(RamKind(i)), i + 1 < kRamKinds ? "," : " bytes\n");
        for (auto &text : k.base.alarms)
            printf("alarm    moment %zu, untouched play: %s\n", kept.size() + 1, text.c_str());
        kept.push_back(std::move(k));
    }
    engine.set_ram_kinds([] { return watch.kinds(); });
    struct Arm
    {
        std::string name;
        RamKindSet kinds;
        int runs = 0, rollbacks = 0, gave_up = 0, moving = 0, differs = 0, fewer = 0, more = 0;
        size_t frames = 0;
    };
    std::vector<Arm> arms = { { "any", 0 }, { "none", 0 } };
    for (int i = 0; i < kRamKinds; i++)
        arms.push_back({ ram_kind_name(RamKind(i)), kind_bit(RamKind(i)) });
    if (auto only = getenv("CORRUPT_ARMS"))
        std::erase_if(arms, [&](const Arm &a) { return ("," + std::string(only) + ",").find("," + a.name + ",") == std::string::npos; });
    for (auto &k : kept)
        for (int seed = 1; seed <= seeds; seed++)
        {
            int any = 0;
            for (auto &arm : arms)
            {
                Recipe r;
                r.name = arm.name;
                r.seed = 1000 + uint64_t(seed);
                Rule rule;
                rule.name = arm.name;
                rule.range = { Target::WRAM, 0, 0x1FFFF };
                rule.op.type = OpType::Random;
                rule.op.min = 0;
                rule.op.max = 255;
                rule.when.type = TriggerType::EveryFrames;
                rule.when.every = 30;
                rule.count = 3;
                rule.behaviour = arm.kinds;
                rule.enabled = arm.name != "none"; // what the guard does by itself
                r.rules = { rule };
                headless::load_state(k.state);
                watch = k.watched;
                watch.skip();
                Run got = play(k.pads, &r);
                size_t other = 0;
                for (size_t i = 0; i < k.base.pictures.size(); i++)
                    other += i >= got.pictures.size() || got.pictures[i] != k.base.pictures[i];
                arm.runs++;
                arm.rollbacks += got.rollbacks;
                arm.gave_up += got.gave_up;
                arm.moving += got.moving;
                arm.differs += other > 0;
                arm.frames += other;
                if (arm.name == "any")
                    any = got.rollbacks;
                arm.fewer += got.rollbacks < any;
                arm.more += got.rollbacks > any;
            }
        }
    for (auto &a : arms)
    {
        int n = a.fewer + a.more, least = std::min(a.fewer, a.more);
        double p = 0, c = std::pow(0.5, n);
        for (int i = 0; i <= least; i++)
        {
            p += c;
            c = c * (n - i) / (i + 1);
        }
        printf("%-8s of %3d: %3d rollbacks, %2d gave up, %3d moving, picture differs in %3d runs, %3.0f%% of frames; "
               "fewer %d, more %d, p %.3f\n",
               a.name.c_str(), a.runs, a.rollbacks, a.gave_up, a.moving, a.differs,
               100.0 * double(a.frames) / double(std::max(1, a.runs * frames)), a.fewer, a.more, std::min(1.0, 2 * p));
    }
    printf("watch    %.1f us a frame\n", spent / double(std::max<size_t>(1, looks)));
    engine.set_ram_kinds({});
    return 0;
}

// --freezes [seeds=6] [moments=4] [dir]: is a frozen picture a dead game? Plays `frames` frames from
// each moment with a pseudo-player, untouched ("clean") and with random bytes in low work RAM
// ("ram") or the ROM ("rom"), until the crash detector says *picture frozen*. Then plays on from
// there 20 s more, with no buttons and with three other players who also press Start and Select: a
// game whose picture never changes again in any of them is dead, else the alarm was false. Prints
// per alarm which it was and what the game did during the still stretch: how many work RAM bytes
// changed, and in how many frames any did; and what the button probe (corrupt/button_probe.h) says
// of it (CORRUPT_PROBE_HOLD, _GAP, _TAIL change its timing). With `dir`, saves each alarm's picture there.
int run_freezes(int frames, int seeds, int moments, const char *dir)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 3000;
    constexpr int kOn = 1200;
    std::vector<uint8_t> rom(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
    auto beginning = headless::save_state();
    struct Tally { int runs = 0, alarms = 0, dead = 0, let_go = 0, missed = 0; };
    auto env = [](const char *name, uint32_t fallback) { return getenv(name) ? uint32_t(atoi(getenv(name))) : fallback; };
    ProbeConfig probing;
    probing.hold = env("CORRUPT_PROBE_HOLD", probing.hold);
    probing.gap = env("CORRUPT_PROBE_GAP", probing.gap);
    probing.tail = env("CORRUPT_PROBE_TAIL", probing.tail);
    std::map<std::string, Tally> tally;
    for (int n = 0; n < moments; n++)
    {
        headless::load_state(beginning);
        PseudoPlayer into(100 + uint32_t(n));
        for (int i = 0; i < lead; i++)
        {
            into.menus = i < lead * 7 / 10;
            access.set_pads(into.next());
            headless::run_frames(1);
        }
        auto start = headless::save_state();
        for (std::string arm : { "clean", "ram", "rom" })
            for (int seed = 1; seed <= seeds; seed++)
            {
                headless::load_state(start);
                Recipe r;
                r.name = arm;
                r.seed = uint64_t(seed);
                Rule rule;
                rule.name = arm;
                rule.range = arm == "rom" ? AddressRange{ Target::ROM, 0, uint32_t(rom.size() - 1) } : AddressRange{ Target::WRAM, 0, 0x1FFF };
                rule.op = { .type = OpType::Random, .min = 0, .max = 255 };
                rule.when = { .type = TriggerType::EveryFrames, .every = 30 };
                rule.count = arm == "rom" ? 60 : 3;
                r.rules = { rule };
                engine.set_recipe(r);
                engine.set_active(arm != "clean");
                S9xCorruptFrameHook = [] { if (engine.active()) engine.on_frame(memory); };
                DetectorConfig only;
                only.nmi_off_frames = only.black_frames = 0;
                only.reboot = false;
                CrashDetector detect(only);
                PseudoPlayer player(4000 + uint32_t(n * 100 + seed));
                player.menus = false;
                std::vector<uint8_t> was(memory.data(Target::WRAM), memory.data(Target::WRAM) + 0x20000);
                std::vector<std::vector<uint32_t>> changed; // per frame
                std::optional<CrashVerdict> verdict;
                int at = 0;
                for (; at < frames && !verdict; at++)
                {
                    access.set_pads(player.next());
                    headless::run_frames(1);
                    verdict = detect.observe(uint64_t(at) + 1, access.sample());
                    const uint8_t *now = memory.data(Target::WRAM);
                    std::vector<uint32_t> c;
                    for (uint32_t a = 0; a < 0x20000; a += 8)
                        if (std::memcmp(now + a, &was[a], 8))
                            for (uint32_t b = a; b < a + 8; b++)
                                if (now[b] != was[b])
                                {
                                    c.push_back(b);
                                    was[b] = now[b];
                                }
                    changed.push_back(std::move(c));
                }
                engine.set_active(false);
                auto &t = tally[arm];
                t.runs++;
                if (verdict && verdict->signal == CrashSignal::FrozenPicture)
                {
                    t.alarms++;
                    std::set<uint32_t> bytes;
                    size_t busy = 0, from = changed.size() > 300 ? changed.size() - 300 : 0;
                    for (size_t i = from; i < changed.size(); i++)
                    {
                        busy += !changed[i].empty();
                        bytes.insert(changed[i].begin(), changed[i].end());
                    }
                    auto here = headless::save_state();
                    auto s = access.sample();
                    Picture shot;
                    if (dir && access.picture(shot, false))
                        headless::write_png(std::string(dir) + "/" + arm + "-" + std::to_string(n + 1) + "-" + std::to_string(seed) + ".png", shot);
                    std::string when;
                    bool dead = true;
                    for (int who = 0; who < 4; who++)
                    {
                        headless::load_state(here);
                        PseudoPlayer other(9000 + uint32_t(who));
                        int i = 0;
                        for (; i < kOn; i++)
                        {
                            access.set_pads(who ? other.next() : Pads{});
                            headless::run_frames(1);
                            auto o = access.sample();
                            if (o.picture_valid && o.picture_hash != s.picture_hash && i > 1)
                                break;
                        }
                        dead = dead && i == kOn;
                        when += (who ? " " : "") + (i == kOn ? std::string("-") : std::to_string(i));
                    }
                    t.dead += dead;
                    headless::load_state(here);
                    ButtonProbe probe(probing);
                    auto t0 = std::chrono::steady_clock::now();
                    auto answer = probe.press(access);
                    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                    t.let_go += answer.reacted;
                    t.missed += answer.reacted == dead;
                    printf("probe    %-5s moment %d seed %2d: %s after %u frames, button %04X, %.0f ms%s\n", arm.c_str(), n + 1, seed,
                           answer.reacted ? "reacts" : "nothing", answer.frames, answer.button, ms, answer.reacted == dead ? "  WRONG" : "");
                    printf("frozen   %-5s moment %d seed %2d frame %4d: %-5s next change (no buttons, 3 players) %s; %zu bytes changed, busy %zu/300, nmi %d\n",
                           arm.c_str(), n + 1, seed, at, dead ? "DEAD" : "alive", when.c_str(), bytes.size(), busy, s.nmi_enabled);
                }
                else if (verdict)
                    printf("other    %-5s moment %d seed %2d frame %4d: %s\n", arm.c_str(), n + 1, seed, at, verdict->text.c_str());
                std::copy(rom.begin(), rom.end(), Memory.ROM);
            }
    }
    S9xCorruptFrameHook = nullptr;
    for (auto &[arm, t] : tally)
        printf("%-8s %3d runs: %d frozen alarms, %d of them dead games; the button probe lets %d go, wrong %d times\n", arm.c_str(), t.runs, t.alarms, t.dead, t.let_go, t.missed);
    return 0;
}

// --find [every=120] [targets=200]: find a value (#89) on a real game: how many answers does
// a search take? The pseudo-player plays CORRUPT_CLIP_LEAD frames (default 1800, menus in the
// first half), then `frames` frames while work RAM is looked at every `every` frames. Bytes are
// sorted by how often they differed from one look to the next (once; 2 or 3 times; 4 times
// up to half the looks; busy: more; never), since what a search needs is the number changing.
// For up to `targets` bytes
// of each kind the search is played out with truthful answers for that byte, three ways:
// every look answered with Went Up, Went Down or Stayed the Same; the same without the
// direction (Changed or Stayed); and only the looks where it changed (never Stayed). Prints
// the median answers until 10 or fewer places are left, how many searches got there, and the
// median places left at the end.
// --find-bits (#90): the same for single bits (a flag): every bit of work RAM is a place, and
// the answers are Turned On, Turned Off and Stayed the Same.
// Which places move with the d-pad (#103), at `tries` moments `frames` frames apart of a
// pseudo-player's play. CORRUPT_STEER_PNG: a folder for each moment's picture.
int run_steer(int frames, int tries)
{
    PseudoPlayer p(getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100);
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    for (int n = 0, i = 0; n < tries; n++)
    {
        for (int until = lead + n * frames; i < until; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
        }
        if (const char *dir = getenv("CORRUPT_STEER_PNG"))
        {
            Picture pic;
            access.picture(pic, false);
            headless::write_png(std::string(dir) + "/" + std::to_string(n + 1) + ".png", pic);
        }
        std::span<uint8_t> ram(Memory.RAM, memory.size(Target::WRAM));
        std::vector<uint8_t> before(ram.begin(), ram.end());
        auto t = std::chrono::steady_clock::now();
        auto r = SteerProbe().press(access, ram);
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        printf("steer %d  %zu places in %u frames, %.0f ms%s\n", n + 1, r.found.size(), r.frames, ms,
               std::equal(ram.begin(), ram.end(), before.begin()) ? "" : "  WORK RAM DIFFERS AFTER");
        int listed[2] = {};
        for (auto &s : r.found)
            if (listed[int(s.axis)]++ < 5)
                printf("   %s $%05X%s  %+d %+d%s  %d followed\n", s.axis == SteerAxis::LeftRight ? "across" : "down  ",
                       s.offset, s.width == 2 ? " word" : "", s.right, s.left, s.stays ? "  stays" : "", s.followers);
    }
    return 0;
}

// Who is on the screen (#104), at `tries` moments `frames` frames apart of a pseudo-player's play.
int run_cast(int frames, int tries)
{
    PseudoPlayer p(getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100);
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    // CORRUPT_DOES=<dir>: what could this one do (#131)?
    CodeMap does_map(getenv("CORRUPT_DOES") ? Memory.CalculatedSize : 0);
    CallKeeper does_calls;
    RomTracer does_tracer;
    if (getenv("CORRUPT_DOES"))
        does_tracer.start(does_map, nullptr, &does_calls.mine());
    for (int n = 0, i = 0; n < tries; n++)
    {
        for (int until = lead + n * frames; i < until; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            does_calls.end_frame();
        }
        if (const char *dir = getenv("CORRUPT_STEER_PNG"))
        {
            Picture pic;
            access.picture(pic, false);
            headless::write_png(std::string(dir) + "/" + std::to_string(n + 1) + ".png", pic);
        }
        if (const char *dir = getenv("CORRUPT_STATE_OUT")) // for the app: SNES9X_UI_TOUR_STATE
        {
            auto state = access.save_state();
            std::ofstream(std::string(dir) + "/" + std::to_string(n + 1) + ".state", std::ios::binary)
                .write(reinterpret_cast<const char *>(state.data()), std::streamsize(state.size()));
        }
        auto candidates = access.reads_ahead(3);
        auto t = std::chrono::steady_clock::now();
        CastProbe r;
        std::span<uint8_t> ram(Memory.RAM, memory.size(Target::WRAM));
        std::vector<uint8_t> before(ram.begin(), ram.end());
        r.start(access, candidates, ram.size());
        while (!r.step(access, ram, SnesCoreAccess::sprite_table, {}, 40))
            ;
        if (!std::equal(ram.begin(), ram.end(), before.begin()))
            printf("WORK RAM DIFFERS AFTER\n");
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
        printf("cast %d  %zu read, %zu movers, %zu in the cast, %.0f ms\n", n + 1, candidates.size(), r.movers.size(),
               r.cast.size(), ms);
        for (auto &c : r.cast)
        {
            printf("   %2zu sprites at %d,%d  x", c.sprites.size(), c.left, c.top);
            for (auto &m : c.x)
                printf(" $%05X%s", m.offset, (std::string(m.width == 2 ? "w" : "") + (m.sure ? "" : "?")).c_str());
            printf("  y");
            for (auto &m : c.y)
                printf(" $%05X%s", m.offset, (std::string(m.width == 2 ? "w" : "") + (m.sure ? "" : "?")).c_str());
            printf("\n");
        }
        for (auto &c : r.cast)
        {
            if (auto dir = getenv("CORRUPT_DOES"))
            {
                if (&c - &r.cast[0] > 2)
                    continue;
                does_tracer.rest(true);
                auto where = SnesCoreAccess::rom_addresses();
                const auto &clean = rom.clean();
                auto functions = does_calls.functions();
                auto bodies = function_bodies(clean, does_map.flags(), functions, where);
                std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
                auto here = access.save_state();
                std::vector<uint8_t> now(live.begin(), live.end());
                auto sizes = SnesCoreAccess::sprite_sizes();
                auto spot = spot_of(c, position_of(c, ram), position_of(c, ram), SnesCoreAccess::scrolls(), SnesCoreAccess::scrolls(), read_sprites(SnesCoreAccess::sprite_table()));
                for (int arm = 0; arm < 2; arm++)
                {
                    WhatIfPicker picker{ uint64_t(n) * 13 + 5 };
                    picker.data_share = 1.0 / 3;
                    WhatIfPicker::Game game{ functions, bodies, clean, does_map.flags(), where, rom.locked_mask(), {} };
                    picker.start(game);
                    WhatIfs seen;
                    seen.spots = !arm;
                    std::vector<WhatIf> asked, its_own;
                    EffectProbe probe;
                    size_t shows = 0, about = 0, breaks = 0, whole = 0;
                    auto more = [&]() -> std::vector<FunctionToTry> {
                        auto idea = asked.size() < 120 ? picker.next(game) : std::nullopt;
                        if (!idea)
                            return {};
                        asked.push_back(*idea);
                        return { { idea->change.at, idea->change.value } };
                    };
                    probe.on_base = [&] {
                        picker.read(data_bytes(does_map.flags(), [&](uint32_t at) { return probe.rom_used(at); }));
                    };
                    probe.on_effect = [&](FunctionEffect &e) {
                        breaks += e.kind == FunctionEffect::Crashes || e.kind == FunctionEffect::Freezes;
                        // Mostly where this one stands: within a body's width of it?
                        bool its = happens_at(e, spot.left, spot.top, spot.right + sizes[2], spot.bottom + sizes[3]);
                        if (arm && !its)
                            ;
                        else if (seen.take(e))
                        {
                            picker.was_new(asked[probe.effects.size() - 1]);
                            shows++, about += its, whole += e.apart > 0.3;
                            its_own.push_back(asked[probe.effects.size() - 1]);
                            char name[90];
                            snprintf(name, sizeof name, "/%d-%zu-%d-%03zu%s.png", n + 1, size_t(&c - &r.cast[0]) + 1, arm, shows, its ? "-its" : "");
                            headless::write_png(dir + std::string(name), e.with);
                        }
                        e.with = e.without = {};
                        probe.try_next(more());
                    };
                    auto t1 = std::chrono::steady_clock::now();
                    if (probe.start(access, more(), now) && probe.of())
                        while (!probe.step(access, live, {}, 1000000))
                            ;
                    headless::load_state(here);
                    // CORRUPT_DOES_FILM=<moment>:<one>: each of the first ten from the same moment, two and a half seconds.
                    if (int moment = 0, who = 0; arm && getenv("CORRUPT_DOES_FILM") && sscanf(getenv("CORRUPT_DOES_FILM"), "%d:%d", &moment, &who) == 2 &&
                                                 n + 1 == moment && &c == &r.cast[size_t(who - 1)])
                    {
                        int frame = 0;
                        for (size_t i = 0; i < its_own.size() && i < 10; i++)
                        {
                            auto &w = its_own[i].change;
                            for (size_t b = 0; b < w.value.size(); b++)
                                rom.write(Target::ROM, w.at + uint32_t(b), w.value[b]);
                            for (uint32_t f = 0; f < 150; f++, frame++)
                            {
                                access.set_pads(effect_buttons(f));
                                headless::run_frames(1);
                                Picture pic;
                                access.picture(pic, false);
                                char name[40];
                                snprintf(name, sizeof name, "/f%04d.png", frame);
                                headless::write_png(dir + std::string(name), pic);
                            }
                            rom.restore_clean();
                            headless::load_state(here);
                        }
                        return 0;
                    }
                    printf("  %-22s %3zu tried, %3zu pictures, %3zu of them mostly it, %2zu the whole screen; %zu break the game, %.1f s\n", arm ? "what happens to it" : "anything", asked.size(),
                           shows, about, whole, breaks, std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count());
                }
                does_tracer.rest(false);
                continue;
            }
            // CORRUPT_SELVES=<dir>: what else could this one be (#130)? The bytes around its position, each to what the others
            // hold there, a step up and down, and by chance; what looks unlike the rest is a picture.
            if (auto dir = getenv("CORRUPT_SELVES"))
            {
                auto place = best_place(c.x.empty() ? c.y : c.x);
                std::set<uint32_t> own, read(candidates.begin(), candidates.end());
                for (auto *places : { &c.x, &c.y })
                    for (auto &m : *places)
                        own.insert(m.offset), own.insert(m.offset + uint32_t(m.width) - 1);
                Rng dice(uint64_t(n) * 77 + place->offset);
                std::vector<FunctionToTry> asked;
                std::vector<std::string> how;
                size_t fields = 0;
                for (long o = long(place->offset) - 64; o < long(place->offset) + 128; o++)
                {
                    if (o < 0 || !read.count(uint32_t(o)) || own.count(uint32_t(o)))
                        continue;
                    fields++;
                    uint8_t is = ram[size_t(o)];
                    std::set<uint8_t> values;
                    for (auto &other : r.cast)
                        if (auto p = best_place(c.x.empty() ? other.y : other.x); p && p != place)
                            values.insert(ram[size_t(std::clamp<long>(o - long(place->offset) + long(p->offset), 0, long(ram.size()) - 1))]);
                    size_t theirs = values.size();
                    values.insert(uint8_t(is + 1)), values.insert(uint8_t(is - 1));
                    for (int i = 0; i < 3; i++)
                        values.insert(uint8_t(dice.range(0, 255)));
                    (void)theirs;
                    values.erase(is);
                    for (auto v : values)
                    {
                        asked.push_back({ .entry = uint32_t(o), .bytes = { uint8_t(is ^ v) }, .ram = true });
                        char text[40];
                        snprintf(text, sizeof text, "$%05lX %02X>%02X", o, is, v);
                        how.push_back(text);
                    }
                }
                EffectProbe probe;
                probe.ram = ram;
                auto t1 = std::chrono::steady_clock::now();
                std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
                auto here = access.save_state();
                std::vector<uint8_t> ram_at_start(ram.begin(), ram.end());
                if (!probe.start(access, asked, live))
                    continue;
                while (!probe.step(access, live, {}, 1000000))
                    ;
                headless::load_state(here);
                WhatIfs found;
                std::vector<size_t> lasting;
                size_t kinds[5] = {};
                for (size_t i = 0; i < probe.effects.size(); i++)
                {
                    auto &e = probe.effects[i];
                    kinds[e.kind]++;
                    if (e.kind != FunctionEffect::Shows || e.apart > 0.3 || !found.take(e))
                        continue;
                    char name[90];
                    snprintf(name, sizeof name, "/%d-%zu-%03zu.png", n + 1, size_t(&c - &r.cast[0]) + 1, found.size());
                    headless::write_png(dir + std::string(name), e.with);
                    printf("           %s  %s  %.1f%% from frame %u\n", name + 1, how[i].c_str(), 100 * e.apart, e.from);
                    lasting.push_back(i);
                }
                printf("selves   %zu fields, %zu tried: %zu nothing, %zu show, %zu sound, %zu stop, %zu crash; %zu unlike each other, %.1f s\n", fields, asked.size(), kinds[0], kinds[1],
                       kinds[2], kinds[3], kinds[4], found.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count());
                // CORRUPT_SELVES_FILM=<moment>:<place in the list>: one after the other, each kept for a second and put back.
                if (int moment = 0, who = 0; getenv("CORRUPT_SELVES_FILM") && sscanf(getenv("CORRUPT_SELVES_FILM"), "%d:%d", &moment, &who) == 2)
                {
                    if (n + 1 != moment || &c != &r.cast[size_t(who - 1)])
                        continue;
                    headless::load_state(here);
                    int frame = 0;
                    for (size_t i = 0; i <= lasting.size() && i <= 14; i++)
                    {
                        long now = i ? long(lasting[i - 1]) : -1;
                        for (int f = 0; f < 50; f++, frame++)
                        {
                            if (now >= 0)
                                Memory.RAM[asked[size_t(now)].entry] = uint8_t(ram_at_start[asked[size_t(now)].entry] ^ asked[size_t(now)].bytes[0]);
                            headless::run_frames(1);
                            Picture pic;
                            access.picture(pic, false);
                            char name[40];
                            snprintf(name, sizeof name, "/f%04d.png", frame);
                            headless::write_png(dir + std::string(name), pic);
                        }
                        headless::load_state(here);
                        headless::run_frames(1);
                    }
                    return 0;
                }
                // CORRUPT_SELVES_LAST: each of them written once, and kept every frame, for twenty seconds with buttons pressed.
                if (getenv("CORRUPT_SELVES_LAST"))
                {
                    struct Lived
                    {
                        bool goes_on = false;
                        Picture later;
                    };
                    auto live = [&](long which, bool keep) {
                        headless::load_state(here);
                        uint32_t reboots = access.sample().reboots;
                        PseudoPlayer p(130);
                        p.menus = false;
                        Lived l;
                        uint64_t last = 0;
                        int stood = 0;
                        bool stopped = false;
                        for (int f = 0; f < 1200 && !stopped; f++)
                        {
                            if (which >= 0 && (keep || !f))
                                Memory.RAM[asked[size_t(which)].entry] = uint8_t(ram_at_start[asked[size_t(which)].entry] ^ asked[size_t(which)].bytes[0]);
                            access.set_pads(p.next());
                            headless::run_frames(1);
                            auto s = access.sample();
                            stopped = s.cpu_halted || s.emulation_stopped || s.reboots != reboots;
                            if (f % 15 != 14)
                                continue;
                            Picture pic;
                            access.picture(pic, false);
                            uint64_t h = 1469598103934665603ULL;
                            for (auto v : pic.rgb)
                                h = (h ^ uint64_t(v)) * 1099511628211ULL;
                            if (h != last)
                                last = h, stood = f;
                            if (f == 299)
                                l.later = pic;
                        }
                        l.goes_on = !stopped && stood + 300 > 1200;
                        return l;
                    };
                    auto untouched = live(-1, false);
                    size_t on[2] = {}, other[2] = {};
                    for (auto i : lasting)
                        for (int keep = 0; keep < 2; keep++)
                        {
                            auto l = live(long(i), keep);
                            on[keep] += l.goes_on;
                            other[keep] += l.goes_on && !l.later.empty() && l.later.rgb != untouched.later.rgb;
                        }
                    printf("lasts    untouched %s; of %zu, once: %zu go on, %zu of them still differ after 5 s; kept: %zu go on, %zu differ\n", untouched.goes_on ? "goes on" : "STANDS STILL",
                           lasting.size(), on[0], other[0], on[1], other[1]);
                    headless::load_state(here);
                }
                continue;
            }
            // CORRUPT_HOLD_FILM=<dir>, CORRUPT_HOLD_WHO=<moment>:<place in the list>: carried around in a ring and thrown, a picture a frame.
            if (auto dir = getenv("CORRUPT_HOLD_FILM"))
            {
                int moment = 1, who = 1;
                if (auto w = getenv("CORRUPT_HOLD_WHO"))
                    sscanf(w, "%d:%d", &moment, &who);
                if (n + 1 != moment || &c != &r.cast[size_t(who - 1)])
                    continue;
                auto at = access.save_state();
                std::span<const uint8_t> bytes{ Memory.RAM, memory.size(Target::WRAM) };
                auto from = take_hold(c, bytes);
                double way = c.left < 128 ? 1 : -1, down = c.top < 112 ? 1 : -1;
                Flight flight{ 6 * way, 0 };
                for (int f = 0; f < 260; f++)
                {
                    double turn = std::min(1.0, std::max(0, f - 30) / 150.0), round = turn * 6.2831853;
                    if (f >= 30 && f < 180)
                        for (auto [o, v] : moved_bytes(from, way * 45 * (1 - std::cos(round)), down * 45 * std::sin(round / 2)))
                            Memory.RAM[o] = v;
                    else if (f >= 180 && !flight.over())
                    {
                        for (auto [o, v] : moved_bytes(take_hold(c, bytes), flight.vx, flight.vy))
                            Memory.RAM[o] = v;
                        flight.next();
                    }
                    headless::run_frames(1);
                    Picture pic;
                    access.picture(pic, false);
                    char name[40];
                    snprintf(name, sizeof name, "/%04d.png", f);
                    headless::write_png(dir + std::string(name), pic);
                }
                headless::load_state(at);
                return 0;
            }
            // Taken in hand (#129): held where it is, and held elsewhere, for half a second; let go; a second on.
            auto here = access.save_state();
            auto run = [&](double dx, double dy, SpriteSpots &held, SpriteSpots &later, bool &broke) {
                headless::load_state(here);
                uint32_t reboots = access.sample().reboots;
                auto from = take_hold(c, { Memory.RAM, memory.size(Target::WRAM) });
                for (int f = 0; f < 90; f++)
                {
                    if (f < 30)
                        for (auto [at, v] : moved_bytes(from, dx, dy))
                            Memory.RAM[at] = v;
                    headless::run_frames(1);
                    if (f == 29)
                        held = read_sprites(SnesCoreAccess::sprite_table());
                }
                later = read_sprites(SnesCoreAccess::sprite_table());
                auto s = access.sample();
                broke = s.cpu_halted || s.reboots != reboots;
            };
            double dx = c.x.empty() ? 0 : c.left < 128 ? 24 : -24, dy = c.y.empty() ? 0 : c.top < 112 ? 16 : -16;
            SpriteSpots a, b, a2, b2;
            bool broke = false, broke0 = false;
            run(0, 0, a, a2, broke0), run(dx, dy, b, b2, broke);
            auto along = [&](const SpriteSpots &p, const SpriteSpots &q, bool any) {
                size_t n = 0;
                for (auto i : c.sprites)
                    if (p[i].shown() && (any ? q[i].x != p[i].x || q[i].y != p[i].y : q[i].x - p[i].x == int(dx) && q[i].y - p[i].y == int(dy)))
                        n++;
                return n;
            };
            printf("hold     %2zu sprites: %2zu of them exactly where the hand is; a second after: %2zu there still, %2zu somewhere else than untouched%s\n", c.sprites.size(),
                   along(a, b, false), along(a2, b2, false), along(a2, b2, true), broke && !broke0 ? "  BROKE" : "");
            if (getenv("CORRUPT_HOLD_VERBOSE"))
                for (auto i : c.sprites)
                    printf("           %d: asked %+.0f,%+.0f: held %d,%d -> %d,%d; later %d,%d -> %d,%d\n", i, dx, dy, a[i].x, a[i].y, b[i].x, b[i].y, a2[i].x, a2[i].y, b2[i].x, b2[i].y);
            headless::load_state(here);
        }
    }
    return 0;
}

// What each function does (#106), from a pseudo-player's moment: the `count` busiest, each off for the
// probe's 150 frames. CORRUPT_STEER_PNG=<dir> keeps the pictures of the ones that show.
int run_effects(int count)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    std::vector<FunctionToTry> asked;
    auto functions = busiest(calls.functions(), size_t(count));
    for (auto &f : functions)
        asked.push_back({ f.entry, { return_byte(f.type) } });
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    std::vector<uint8_t> rom_before(live.begin(), live.end()), state_before = headless::save_state();
    auto t = std::chrono::steady_clock::now();
    EffectProbe probe;
    int slice = getenv("CORRUPT_EFFECT_SLICE") ? atoi(getenv("CORRUPT_EFFECT_SLICE")) : 1000000;
    if (!probe.start(access, asked, live))
        return 1;
    int steps = 1;
    while (!probe.step(access, live, {}, uint32_t(slice)))
        steps++;
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    if (!std::equal(live.begin(), live.end(), rom_before.begin()) || headless::save_state() != state_before)
        printf("NOT AS IT WAS AFTER\n");
    const char *names[] = { "nothing", "shows", "sound", "freezes", "CRASHES" };
    int kinds[5] = {};
    auto where = SnesCoreAccess::rom_addresses();
    for (auto &e : probe.effects)
    {
        kinds[e.kind]++;
        if (e.kind == FunctionEffect::Nothing)
            continue;
        std::string at = hex(where.cpu_address(e.entry).value_or(0));
        printf("  $%s %-7s %5.1f%% from frame %3u%s\n", at.c_str(), names[e.kind], 100 * e.apart, e.from, e.sound ? ", sound" : "");
        if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && !e.with.empty())
        {
            headless::write_png(std::string(dir) + "/" + at + "-with.png", e.with);
            headless::write_png(std::string(dir) + "/" + at + "-without.png", e.without);
        }
    }
    printf("effects  %zu of %zu functions in %.0f ms (%d steps, %u frames):", probe.effects.size(), asked.size(), ms, steps, probe.played);
    for (int k = 0; k < 5; k++)
        printf(" %d %s", kinds[k], names[k]);
    printf("\n");
    return 0;
}

// Another function in its place (#116)? Each function that shows when it's off gets a jump to another one of its
// kind and bank at its entry, [each] of them picked by chance, 150 frames ahead. Apart: those whose first
// instructions want the same register widths, and those that don't. Against the function off: is it something else?
int run_become(int each)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto functions = calls.functions();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    // The width of A and of X its first instructions want: 8, 16, or 0 when they set it or don't care.
    auto widths = [&](uint32_t entry) {
        std::array<int, 2> w{ -1, -1 };
        for (uint32_t at = entry, n = 0; n < 24 && at < clean.size() && (w[0] < 0 || w[1] < 0); n++)
        {
            uint8_t f = map.flags()[at], op = clean[at];
            if (!(f & codeflag::Opcode))
                break;
            bool wide = (f & codeflag::Op16) && !(f & codeflag::Op8);
            if ((op == 0xC2 || op == 0xE2) && at + 1 < clean.size())
            {
                if (clean[at + 1] & 0x20 && w[0] < 0)
                    w[0] = 0;
                if (clean[at + 1] & 0x10 && w[1] < 0)
                    w[1] = 0;
            }
            else if (auto by = op_width(op); by != WidthBy::None && w[by == WidthBy::X] < 0 && f & (codeflag::Op8 | codeflag::Op16))
                w[by == WidthBy::X] = wide ? 16 : 8;
            auto mode = op_info(op).mode;
            if (mode == Mode::Relative || op == 0x20 || op == 0x22 || op == 0x4C || op == 0x5C || op == 0x60 || op == 0x6B || op == 0x28 || op == 0x6C || op == 0x7C || op == 0xFC)
                break;
            at += uint32_t(op_length(op, !(wide && op_width(op) == WidthBy::M), !(wide && op_width(op) == WidthBy::X)));
        }
        return w;
    };
    auto fits = [](std::array<int, 2> a, std::array<int, 2> b) {
        for (int i = 0; i < 2; i++)
            if (a[size_t(i)] > 0 && b[size_t(i)] > 0 && a[size_t(i)] != b[size_t(i)])
                return false;
        return true;
    };
    auto showing = showing_here(access, functions);
    Rng dice(5);
    std::vector<FunctionToTry> asked;
    std::vector<int> arm; // 0 off, 1 running here, 2 not running here, 3 running and calls it, 4 another bank, 5 widths don't fit
    std::vector<size_t> off_of;
    size_t none = 0;
    for (uint32_t entry : showing)
    {
        auto self = std::find_if(functions.begin(), functions.end(), [&](const Function &f) { return f.entry == entry; });
        auto here = where.cpu_address(entry);
        if (self == functions.end() || !here)
            continue;
        size_t off = asked.size();
        asked.push_back({ entry, { return_byte(self->type) } });
        arm.push_back(0), off_of.push_back(off);
        std::vector<std::vector<uint8_t>> with[5];
        auto mine = widths(entry);
        for (auto &g : functions)
        {
            auto there = where.cpu_address(g.entry);
            if (g.entry == entry || g.type != self->type || !there)
                continue;
            bool near_by = (*there >> 16) == (*here >> 16);
            if (!near_by && g.type != CallType::Long)
                continue;
            auto body = function_body(clean, map.flags(), g.entry, where);
            bool calls_it = std::any_of(body.code.begin(), body.code.end(), [&](const BodyInstruction &i) {
                return (clean[i.at] == 0x20 || clean[i.at] == 0x22) && clean[i.at + 1] == uint8_t(*here) && clean[i.at + 2] == uint8_t(*here >> 8);
            });
            auto &to = with[!fits(mine, widths(g.entry)) ? 4 : calls_it ? 2 : !near_by ? 3 : g.now ? 0 : 1];
            if (near_by)
                to.push_back({ 0x4C, uint8_t(*there), uint8_t(*there >> 8) });
            else
                to.push_back({ 0x5C, uint8_t(*there), uint8_t(*there >> 8), uint8_t(*there >> 16) });
        }
        none += with[0].empty();
        for (int k = 0; k < 5; k++)
            for (int i = 0; i < each && !with[k].empty(); i++)
            {
                size_t pick = size_t(dice.range(0, int64_t(with[k].size()) - 1));
                asked.push_back({ entry, with[k][pick] });
                arm.push_back(k + 1), off_of.push_back(off);
                with[k].erase(with[k].begin() + int64_t(pick));
            }
    }
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    EffectProbe probe;
    if (!probe.start(access, asked, live))
        return 1;
    while (!probe.step(access, live, {}, 1000000))
        ;
    const char *names[] = { "off", "running here", "not running here", "calls it itself", "another bank", "widths don't fit" }, *kinds[] = { "nothing", "shows", "sound", "freezes", "CRASHES" };
    printf("become   %zu functions show when off; %zu have no other one to become\n", showing.size(), none);
    for (int a = 0; a < 6; a++)
    {
        int n = 0, kind[5] = {}, differs = 0, lands = 0;
        for (size_t i = 0; i < probe.effects.size(); i++)
        {
            if (arm[i] != a)
                continue;
            auto &e = probe.effects[i], &off = probe.effects[off_of[i]];
            n++, kind[e.kind]++, lands += e.lands;
            bool other = shows_and_goes_on(e) && (e.kind != off.kind || e.apart != off.apart || e.from != off.from);
            differs += other;
            auto at = hex(where.cpu_address(e.entry).value_or(0));
            if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && a >= 1 && other && !e.with.empty())
            {
                std::string to = std::string(dir) + "/" + at + "-" + std::to_string(i);
                headless::write_png(to + "-with.png", e.with);
                headless::write_png(to + "-without.png", e.without);
            }
        }
        printf("become   %-22s %3d:", names[a], n);
        for (int k = 0; k < 5; k++)
            printf(" %d %s", kind[k], kinds[k]);
        printf("; %d show or sound another way than off\n", differs);
    }
    // As the app does it: 40 tried for each, and the first of those that do something of their own held for 20 s
    // while somebody plays, without the guard; against the function off, and the clean run.
    FunctionBodies bodies = function_bodies(clean, map.flags(), functions, where);
    auto here = headless::save_state();
    auto hold = [&](const std::vector<uint8_t> &bytes, uint32_t at) {
        headless::load_state(here);
        std::copy(bytes.begin(), bytes.end(), Memory.ROM + at);
        uint32_t reboots = access.sample().reboots;
        PseudoPlayer p(4242);
        p.menus = false;
        uint64_t picture = 0;
        int late = 0;
        for (int i = 0; i < 1200; i++)
        {
            access.set_pads(p.next());
            headless::run_frames(1);
            auto s = access.sample();
            if (s.picture_valid)
                late += i >= 900 && s.picture_hash != picture, picture = s.picture_hash;
        }
        auto end = access.sample();
        std::copy(clean.begin() + at, clean.begin() + at + int64_t(bytes.size()), Memory.ROM + at);
        return !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
    };
    int with_some = 0, found = 0, held = 0, off_held = 0, tried = 0;
    bool plain = hold({ clean[0] }, 0);
    for (uint32_t entry : showing)
    {
        auto self = std::find_if(functions.begin(), functions.end(), [&](const Function &f) { return f.entry == entry; });
        std::string why;
        auto choices = stand_ins(*self, functions, bodies, clean, map.flags(), where, rom.locked_mask(), 1, 40, why);
        if (choices.empty())
            continue;
        std::vector<FunctionToTry> all{ { entry, { return_byte(self->type) } } };
        for (auto &c : choices)
            all.push_back({ entry, c.change.value });
        headless::load_state(here);
        EffectProbe one;
        if (!one.start(access, all, live))
            continue;
        while (!one.step(access, live, {}, 1000000))
            ;
        tried++;
        int good = -1, n = 0;
        for (size_t i = 1; i < one.effects.size(); i++)
            if (another_way(one.effects[i], one.effects[0]))
            {
                if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && !one.effects[i].with.empty()) // and a recipe of it
                {
                    std::string to = std::string(dir) + "/app-" + hex(where.cpu_address(entry).value_or(0)) + "-" + hex(where.cpu_address(choices[i - 1].other).value_or(0));
                    headless::write_png(to + ".png", one.effects[i].with);
                    Recipe r;
                    r.name = "stand in";
                    r.changes = { choices[i - 1].change };
                    std::ofstream(to + ".json") << write_recipe(r);
                }
                good = good < 0 ? int(i) - 1 : good, n++;
            }
        found += n;
        if (good < 0)
            continue;
        with_some++;
        held += hold(choices[size_t(good)].change.value, entry);
        off_held += hold({ return_byte(self->type) }, entry);
    }
    printf("become   as in the app: %d of %d functions get some, %.1f each; held 20 s: %d of %d still moving, off %d, clean %s\n", with_some, tried,
           double(found) / std::max(1, with_some), held, with_some, off_held, plain ? "moving" : "STILL");
    return 0;
}

// One picture after another picked (#117): each time a gallery of 60 tries, one of its pictures by chance, four seconds
// played with it; against ideas nobody tried first, from the same picker. Without the guard.
int run_what_if_on_top(int steps, int runs)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    const int gap = 240;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    RomTracer tracer;
    if (!tracer.start(map, nullptr, &calls.mine()))
        return 1;
    PseudoPlayer player(100);
    for (int i = 0; i < lead; i++)
    {
        player.menus = i < int(lead * menus);
        access.set_pads(player.next());
        headless::run_frames(1);
        calls.end_frame();
    }
    tracer.stop();
    auto start = headless::save_state();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    auto functions = calls.functions();
    auto bodies = function_bodies(clean, map.flags(), functions, where);
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    std::vector<Pads> pads;
    player.menus = false;
    for (int i = 0; i < steps * gap; i++)
        pads.push_back(player.next());
    const char *film = getenv("CORRUPT_STEER_PNG");
    int first = getenv("CORRUPT_ROT_SEED") ? atoi(getenv("CORRUPT_ROT_SEED")) : 1;
    std::vector<std::array<int, 3>> moving(size_t(steps), std::array<int, 3>{});
    const char *names[] = { "picked", "untried", "clean" };
    for (int seed = first; seed < first + runs; seed++)
        for (int arm = 0; arm < 3; arm++)
        {
            rom.restore_clean();
            if (!headless::load_state(start))
                return 1;
            Rng rng{ uint64_t(seed) * 77 };
            WhatIfPicker picker{ uint64_t(seed) };
            std::vector<Change> in;
            auto reboots = access.sample().reboots;
            Moment moment; // the first run, to play in the app
            moment.name = "Six picks", moment.made_by = "corrupt-smoke", moment.state = start;
            moment.made_at = "2026-12-31 16:10:00", moment.game.title = Memory.ROMName;
            for (auto b : Memory.ROMSHA256)
            {
                char two[4];
                snprintf(two, sizeof two, "%02x", b);
                moment.game.sha256 += two;
            }
            for (int step = 0; step < steps; step++)
            {
                std::vector<uint8_t> now(live.begin(), live.end());
                WhatIfPicker::Game game{ functions, bodies, clean, map.flags(), where, rom.locked_mask(), [&](const Change &c) {
                    return std::equal(c.was.begin(), c.was.end(), now.begin() + c.at) &&
                           std::none_of(in.begin(), in.end(), [&](const Change &k) { return changes_overlap(c, k); });
                } };
                picker.start(game);
                std::optional<WhatIf> next;
                std::string shown;
                if (arm == 1)
                    next = picker.next(game);
                else if (arm == 0)
                {
                    WhatIfs seen;
                    std::vector<WhatIf> tries, found;
                    EffectProbe probe;
                    auto more = [&]() -> std::vector<FunctionToTry> {
                        auto idea = tries.size() < 60 ? picker.next(game) : std::nullopt;
                        if (!idea)
                            return {};
                        tries.push_back(*idea);
                        return { { idea->change.at, idea->change.value } };
                    };
                    probe.on_base = [&] { picker.read(data_bytes(map.flags(), [&](uint32_t at) { return probe.rom_used(at); })); };
                    probe.on_effect = [&](FunctionEffect &e) {
                        auto &idea = tries[probe.effects.size() - 1];
                        if (seen.take(e))
                            picker.was_new(idea), found.push_back(idea);
                        e.with = e.without = {};
                        probe.try_next(more());
                    };
                    if (probe.start(access, more(), now) && probe.of())
                        while (!probe.step(access, live, {}, 1000000))
                            ;
                    if (!found.empty())
                        next = found[size_t(rng.range(0, int64_t(found.size()) - 1))];
                    shown = std::to_string(found.size()) + " pictures";
                }
                if (next)
                {
                    in.push_back(next->change);
                    moment.frames.push_back({});
                    moment.frames.back().before.clear();
                    for (size_t i = 0; i < next->change.value.size(); i++)
                        moment.frames.back().before.push_back({ Target::ROM, next->change.at + uint32_t(i), next->change.value[i] });
                    moment.frames.back().pads = pads[size_t(step * gap)];
                    for (size_t i = 0; i < next->change.value.size(); i++)
                        rom.write(Target::ROM, next->change.at + uint32_t(i), next->change.value[i]);
                }
                uint64_t picture = 0;
                int late = 0;
                for (int i = 0; i < gap; i++)
                {
                    access.set_pads(pads[size_t(step * gap + i)]);
                    if (i || !next)
                        moment.frames.push_back({ pads[size_t(step * gap + i)], {}, {} });
                    headless::run_frames(1);
                    if (auto s = access.sample(); s.picture_valid)
                    {
                        late += s.picture_hash != picture;
                        picture = s.picture_hash;
                    }
                    if (film && arm != 1 && seed == first)
                    {
                        char name[40];
                        snprintf(name, sizeof name, "/%s/%04d.png", arm ? "clean-s1" : "s1", step * gap + i + 1);
                        Picture pic;
                        access.picture(pic, false);
                        headless::write_png(film + std::string(name), pic);
                    }
                }
                auto end = access.sample();
                bool alive = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
                moving[size_t(step)][size_t(arm)] += alive;
                if (arm == 0)
                    printf("  %d.%d %s, %s%s\n", seed, step + 1, shown.c_str(),
                           !next ? "none" : next->kind == WhatIf::Other ? "another function" : next->kind == WhatIf::Data ? ("data " + change_words(next->change, clean, {})).c_str() : change_words(next->change, clean, where.cpu_address(next->change.at)).c_str(),
                           alive ? "" : "  STOPPED");
                if (end.cpu_halted || end.emulation_stopped)
                    break;
            }
            if (film && !arm && seed == first)
                std::ofstream(film + std::string("/moment.s9xmoment"), std::ios::binary) << encode_moment(moment);
        }
    rom.restore_clean();
    for (int step = 0; step < steps; step++)
    {
        printf("ontop %d of %d still moving:", step + 1, runs);
        for (size_t arm = 0; arm < 3; arm++)
            printf("  %s %d", names[arm], moving[size_t(step)][arm]);
        printf("\n");
    }
    return 0;
}

// Pieces of work RAM as they were at another moment of the game, put into this one: does that give more than the same bytes in
// another order, or any bytes? CORRUPT_STEER_PNG=<dir>: the pictures.
int run_from_then(int gap, int moments, int most)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    PseudoPlayer p(getenv("CORRUPT_PLAYER") ? uint32_t(atoi(getenv("CORRUPT_PLAYER"))) : 100);
    std::span<uint8_t> ram(Memory.RAM, memory.size(Target::WRAM));
    std::vector<std::vector<uint8_t>> states, rams;
    for (int i = 0, n = 0; n < moments; i++)
    {
        p.menus = i < int(lead * menus);
        access.set_pads(p.next());
        headless::run_frames(1);
        if (i + 1 < lead + n * gap)
            continue;
        states.push_back(access.save_state());
        rams.emplace_back(ram.begin(), ram.end());
        n++;
        if (auto dir = getenv("CORRUPT_STEER_PNG"))
        {
            Picture pic;
            access.picture(pic, false);
            headless::write_png(std::string(dir) + "/now" + std::to_string(n) + ".png", pic);
        }
    }
    const char *names[] = { "then", "shuffled", "random" };
    constexpr size_t kSizes[] = { 16, 64, 256, 1024, 4096 };
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    size_t pictures[3][5] = {}, broke[3][5] = {}, asked[5] = {}, whole[3] = {}, played[3] = {}, lasts[3] = {}, differs[3] = {};
    for (int now = 0; now < moments; now++)
    {
        headless::load_state(states[size_t(now)]);
        std::set<uint32_t> read;
        for (auto o : access.reads_ahead(30))
            read.insert(o);
        Rng rng{ uint64_t(now) * 31 + 132 };
        struct Piece
        {
            uint32_t at;
            size_t size, then;
        };
        std::vector<Piece> pieces;
        for (int tries = 0; tries < most * 400 && pieces.size() < size_t(most); tries++)
        {
            size_t s = pieces.size() % 5, size = kSizes[s], then = size_t(rng.range(0, moments - 1));
            uint32_t at = uint32_t(rng.range(0, int64_t(ram.size() / size) - 1) * int64_t(size));
            auto &a = rams[size_t(now)], &b = rams[then];
            size_t differ = 0;
            for (size_t o = at; o < at + size; o++)
                differ += a[o] != b[o] && read.count(uint32_t(o));
            if (then == size_t(now) || !differ || (at < 0x2000 && at + size > 0x1F00) || (at >= 0x1E00 && at < 0x2000)) // the stack is no place
                continue;
            pieces.push_back({ at, size, then });
            asked[s]++;
        }
        for (int arm = 0; arm < 3; arm++)
        {
            headless::load_state(states[size_t(now)]);
            Rng dice{ uint64_t(now) + 7 };
            std::vector<FunctionToTry> tries;
            for (auto &q : pieces)
            {
                auto &a = rams[size_t(now)], &b = rams[q.then];
                std::vector<uint8_t> v(b.begin() + q.at, b.begin() + q.at + long(q.size));
                if (arm == 1)
                    for (size_t i = v.size(); i > 1; i--)
                        std::swap(v[i - 1], v[size_t(dice.range(0, int64_t(i) - 1))]);
                if (arm == 2)
                    for (size_t i = 0; i < v.size(); i++)
                        v[i] = v[i] == a[q.at + i] ? v[i] : uint8_t(dice.range(0, 255));
                tries.push_back({ .entry = q.at, .bytes = std::move(v), .ram = true, .set = true });
            }
            EffectProbe probe;
            probe.ram = ram;
            WhatIfs seen;
            probe.on_effect = [&](FunctionEffect &e) {
                size_t i = probe.effects.size() - 1, s = i % 5;
                broke[arm][s] += e.kind == FunctionEffect::Crashes || e.kind == FunctionEffect::Freezes;
                if (seen.take(e))
                {
                    pictures[arm][s]++;
                    whole[arm] += e.apart > 0.5;
                    if (auto dir = getenv("CORRUPT_STEER_PNG"))
                    {
                        char name[90];
                        snprintf(name, sizeof name, "/%s-%d-%04zu-%05X.png", names[arm], now + 1, pieces[i].size, pieces[i].at);
                        headless::write_png(dir + std::string(name), e.with);
                    }
                }
                e.with = e.without = {};
            };
            std::vector<size_t> shown;
            auto keep = probe.on_effect;
            probe.on_effect = [&](FunctionEffect &e) {
                size_t before = seen.size();
                keep(e);
                if (seen.size() > before)
                    shown.push_back(probe.effects.size() - 1);
            };
            std::vector<uint8_t> rom_now(live.begin(), live.end());
            if (probe.start(access, tries, rom_now))
                while (!probe.step(access, live, {}, 1000000))
                    ;
            // CORRUPT_THEN_FILM=<which now>: what showed, each from the same instant, for a second and a half.
            if (auto film = getenv("CORRUPT_THEN_FILM"); film && !arm && atoi(film) == now + 1)
            {
                int frame = 0;
                for (size_t i = 0; i < shown.size() && i < 14; i++)
                {
                    auto &t = tries[shown[i]];
                    headless::load_state(states[size_t(now)]);
                    std::copy(t.bytes.begin(), t.bytes.end(), ram.begin() + t.entry);
                    for (uint32_t f = 0; f < 120; f++, frame++)
                    {
                        access.set_pads(effect_buttons(f));
                        headless::run_frames(1);
                        Picture pic;
                        access.picture(pic, false);
                        char name[40];
                        snprintf(name, sizeof name, "/f%04d.png", frame);
                        headless::write_png(getenv("CORRUPT_STEER_PNG") + std::string(name), pic);
                    }
                }
                return 0;
            }
            // Twenty seconds more with buttons pressed: does it go on, and still look different from the game without it?
            auto live_on = [&](long which, std::vector<Picture> &pics) {
                headless::load_state(states[size_t(now)]);
                uint32_t reboots = access.sample().reboots;
                PseudoPlayer q(uint32_t(300 + now));
                q.menus = false;
                if (which >= 0)
                    std::copy(tries[size_t(which)].bytes.begin(), tries[size_t(which)].bytes.end(), ram.begin() + tries[size_t(which)].entry);
                int stood = 0;
                for (int f = 0; f < 1200; f++)
                {
                    access.set_pads(q.next());
                    headless::run_frames(1);
                    auto s = access.sample();
                    if (s.cpu_halted || s.emulation_stopped || s.reboots != reboots)
                        return false;
                    if (f % 30 != 29)
                        continue;
                    Picture pic;
                    access.picture(pic, false);
                    if (pics.empty() || pic.rgb != pics.back().rgb)
                        stood = f;
                    pics.push_back(std::move(pic));
                }
                return stood > 900;
            };
            std::vector<Picture> plain;
            if (getenv("CORRUPT_THEN_LAST") && live_on(-1, plain))
                for (size_t i = 0; i < shown.size(); i += std::max<size_t>(1, shown.size() / 10))
                {
                    std::vector<Picture> pics;
                    played[arm]++;
                    bool on = live_on(long(shown[i]), pics);
                    lasts[arm] += on;
                    differs[arm] += on && sign_of(pics.back(), plain.back()).differs >= 3;
                }
        }
    }
    for (int arm = 0; arm < 3; arm++)
    {
        printf("piece  %-9s", names[arm]);
        size_t all = 0, bad = 0;
        for (size_t s = 0; s < 5; s++)
            printf("  %zu B: %zu of %zu, %zu broke", kSizes[s], pictures[arm][s], asked[s], broke[arm][s]), all += pictures[arm][s], bad += broke[arm][s];
        printf("   all: %zu pictures (%zu most of the screen), %zu broke; of %zu played on %zu last, %zu still differ\n", all, whole[arm], bad, played[arm], lasts[arm], differs[arm]);
    }
    return 0;
}

// Data for the gallery (#118): bytes the CPU reads as data in the next seconds, changed three ways, against the gallery's
// own tries from the same moment. How many go on and show, how many pictures are new, and how many no code try gave.
int run_what_data(int most)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto functions = calls.functions();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    auto bodies = function_bodies(clean, map.flags(), functions, where);
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    WhatIfs code; // everything the code tries gave
    const char *names[] = { "code", "random", "nudge", "near", "zero" };
    for (int arm = 0; arm < 5; arm++)
    {
        WhatIfs own, both = code;
        size_t kinds[5] = {}, fresh = 0, unlike_code = 0;
        WhatIfPicker picker(1);
        WhatIfPicker::Game game{ functions, bodies, clean, map.flags(), where, rom.locked_mask(), {} };
        picker.start(game);
        Rng rng{ 5 };
        std::vector<WhatIf> tries;
        std::vector<uint32_t> data;
        std::vector<uint32_t> ats;
        EffectProbe probe;
        auto more = [&]() -> std::vector<FunctionToTry> {
            if (ats.size() >= size_t(most))
                return {};
            if (arm == 0)
            {
                auto idea = picker.next(game);
                if (!idea)
                    return {};
                tries.push_back(*idea);
                ats.push_back(idea->change.at);
                return { { idea->change.at, idea->change.value } };
            }
            if (data.empty())
                return {};
            size_t i = size_t(rng.range(0, int64_t(data.size()) - 1));
            uint32_t at = data[i];
            uint8_t v = clean[at];
            if (arm == 1)
                v = uint8_t(rng.range(0, 255));
            else if (arm == 2)
                v = uint8_t(v + (rng.range(0, 1) ? 1 : -1) * rng.range(1, 4));
            else if (arm == 3) // what another byte read these seconds holds, close by
                v = clean[data[size_t(std::clamp<int64_t>(int64_t(i) + rng.range(-16, 16), 0, int64_t(data.size()) - 1))]];
            else
                v = 0;
            data.erase(data.begin() + long(i));
            if (v == clean[at])
                v ^= 1;
            ats.push_back(at);
            return { { at, { v } } };
        };
        size_t read = 0;
        probe.on_base = [&] {
            if (arm == 0)
                return;
            for (uint32_t at = 0; at < clean.size(); at++)
                if (map.at(at) & codeflag::Data && !(map.at(at) & (codeflag::Code | codeflag::Dma)) && probe.rom_used(at) && !rom.locked_mask().is_hot(Target::ROM, at))
                    data.push_back(at);
            read = data.size();
            probe.try_next(more());
        };
        probe.on_effect = [&](FunctionEffect &e) {
            size_t i = probe.effects.size() - 1;
            if (arm == 0 || i > 0) // the first is the stand-in that starts it
            {
                kinds[e.kind]++;
                if (own.take(e))
                {
                    fresh++;
                    if (arm == 0)
                        picker.was_new(tries[i]);
                    bool odd = both.take(e);
                    unlike_code += odd;
                    if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && odd && arm)
                    {
                        char name[60];
                        snprintf(name, sizeof name, "/%s-%03zu.png", names[arm], fresh);
                        headless::write_png(dir + std::string(name), e.with);
                    }
                }
            }
            e.with = e.without = {};
            probe.try_next(more());
        };
        auto began = std::chrono::steady_clock::now();
        std::vector<FunctionToTry> first = arm ? std::vector<FunctionToTry>{ { 0, { clean[0] } } } : more();
        if (!probe.start(access, std::move(first), live))
            return 1;
        while (!probe.step(access, live, {}, 1000000))
            ;
        double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
        if (arm == 0)
            code = own;
        printf("whatdata %-6s %4zu tried%s: %3zu show, %3zu sound, %3zu stop or crash; %3zu pictures, %3zu unlike those of code, %.1f s\n", names[arm], ats.size(),
               arm ? (" of " + std::to_string(read) + " read").c_str() : "", kinds[FunctionEffect::Shows], kinds[FunctionEffect::Sound],
               kinds[FunctionEffect::Freezes] + kinds[FunctionEffect::Crashes], fresh, unlike_code, took);
    }
    return 0;
}

// What could happen here (#117)? From one moment, [most] things tried as the app's gallery does: how many pictures come
// of it that look unlike all the others, by the share of tries that go to data (#118).
// CORRUPT_STEER_PNG=<dir>: the pictures and a recipe of each.
static size_t wrecks_seen = 0;
int run_what_if(int most)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto functions = calls.functions();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    auto bodies = function_bodies(clean, map.flags(), functions, where);
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    for (double share : { 0.0, 0.33, 0.5, 0.67 })
    {
        WhatIfPicker::Game game{ functions, bodies, clean, map.flags(), where, rom.locked_mask(), {} };
        size_t at_50 = 0, at_100 = 0, all = 0, by[WhatIf::kKinds] = {}, tried = 0;
        double took = 0;
        for (uint64_t seed = 1; seed <= 3; seed++)
        {
            WhatIfPicker picker(seed);
            picker.data_share = share;
            picker.start(game);
            WhatIfs found;
            found.wrecks = getenv("CORRUPT_NO_WRECKS") == nullptr; // pictures of static too?
            std::vector<WhatIf> tries;
            EffectProbe probe;
            auto more = [&]() -> std::vector<FunctionToTry> {
                auto idea = tries.size() < size_t(most) ? picker.next(game) : std::nullopt;
                if (!idea)
                    return {};
                tries.push_back(*idea);
                return { { idea->change.at, idea->change.value } };
            };
            probe.on_base = [&] { picker.read(data_bytes(map.flags(), [&](uint32_t at) { return probe.rom_used(at); })); };
            probe.on_effect = [&](FunctionEffect &e) {
                size_t i = probe.effects.size() - 1;
                wrecks_seen += e.kind == FunctionEffect::Shows && !e.lands && wrecked(e);
                if (found.take(e))
                {
                    picker.was_new(tries[i]), by[tries[i].kind]++;
                    if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && share == 0.33 && seed == 1)
                    {
                        char name[40];
                        snprintf(name, sizeof name, "/what-%03zu", found.size());
                        headless::write_png(dir + std::string(name) + ".png", e.with);
                        Recipe r;
                        r.name = "what if";
                        r.changes = { tries[i].change };
                        std::ofstream(dir + std::string(name) + ".json") << write_recipe(r);
                    }
                }
                e.with = e.without = {};
                at_50 += i == 49 ? found.size() : 0, at_100 += i == 99 ? found.size() : 0;
                probe.try_next(more());
            };
            auto began = std::chrono::steady_clock::now();
            if (!probe.start(access, more(), live) || !probe.of())
                break;
            while (!probe.step(access, live, {}, 1000000))
                ;
            took += std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
            all += found.size(), tried += tries.size();
        }
        printf("wrecks   %zu of the tries end the whole picture\n", std::exchange(wrecks_seen, 0));
        printf("whatif   data %.2f: %zu tried in 3 runs, new pictures: %3zu after 50, %3zu after 100, %3zu in all (%zu line, %zu other, %zu data), %.1f s\n", share, tried,
               at_50, at_100, all, by[0], by[1], by[2], took);
    }
    return 0;
}

// Every line of the functions that show (#108): each change the editor offers (a number to a quarter and
// three times its size, the opposite branch, the other half of a pair, a call skipped), one at a time,
// 150 frames ahead from one moment. How many show and go on. CORRUPT_STEER_PNG=<dir>: the pictures.
int run_lines(int most)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto functions = calls.functions();
    auto showing = showing_here(access, functions);
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    struct Try
    {
        uint32_t function;
        ChangeOption o;
        std::string what;
        std::vector<uint8_t> bytes;
    };
    std::vector<Try> tries;
    std::set<uint32_t> seen;
    for (uint32_t entry : showing)
    {
        auto options = change_options(function_body(clean, map.flags(), entry, where), clean, map.flags(), where);
        std::erase_if(options, [&](const ChangeOption &o) { return !seen.insert(o.at).second; });
        for (auto &t : line_tries(options))
        {
            auto &o = options[t.option];
            std::string what = change_kind_name(t.kind);
            if (t.kind == ChangeKind::Store)
                what = t.bytes[0] == 0xEA ? "no write" : op_info(t.bytes[0]).mnemonic == std::string_view("STZ") ? "zero" : "register";
            if (t.kind == ChangeKind::Number)
                what = uint32_t(t.bytes[1] | (o.width == 2 ? t.bytes[2] << 8 : 0)) < o.value ? "less" : "more";
            tries.push_back({ entry, o, what, t.bytes });
        }
    }
    size_t offered = tries.size();
    if (tries.size() > size_t(most))
    {
        Rng rng(7);
        for (size_t i = tries.size(); i > 1; i--)
            std::swap(tries[i - 1], tries[size_t(rng.range(0, int64_t(i) - 1))]);
        tries.resize(size_t(most));
    }
    std::vector<FunctionToTry> asked;
    for (auto &c : tries)
        asked.push_back({ c.o.at, c.bytes });
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    auto t = std::chrono::steady_clock::now();
    EffectProbe probe;
    if (!probe.start(access, asked, live))
        return 1;
    while (!probe.step(access, live, {}, 1000000))
        ;
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    printf("lines    %u frames, %zu lines never ran\n", probe.played, probe.unused);
    if (getenv("CORRUPT_LINES_CHECK")) // the same, every one played from the start
    {
        t = std::chrono::steady_clock::now();
        EffectProbe slow;
        slow.all_frames = true;
        slow.start(access, asked, live);
        while (!slow.step(access, live, {}, 1000000))
            ;
        size_t differ = 0;
        for (size_t i = 0; i < slow.effects.size(); i++)
        {
            auto &a = slow.effects[i], &b = probe.effects[i];
            differ += a.kind != b.kind || a.apart != b.apart || a.from != b.from || a.sound != b.sound || a.with.rgb != b.with.rgb;
        }
        printf("check    %u frames, %.0f ms from the start; %zu ANSWERS DIFFER\n", slow.played,
               std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(), differ);
    }
    std::map<std::string, std::array<int, 5>> by;
    for (size_t i = 0; i < probe.effects.size(); i++)
    {
        auto &c = tries[i];
        auto &e = probe.effects[i];
        by[c.what][size_t(e.kind)]++;
        by["all"][size_t(e.kind)]++;
        if (!shows_and_goes_on(e))
            continue;
        std::string name = hex(where.cpu_address(c.o.at).value_or(0));
        printf("  $%s in $%s %-9s %-16s %5.1f%%%s\n", name.c_str(), hex(where.cpu_address(c.function).value_or(0)).c_str(), c.what.c_str(),
               c.o.text.c_str(), 100 * e.apart, e.sound ? " and the sound" : "");
        if (const char *dir = getenv("CORRUPT_STEER_PNG"); dir && !e.with.empty())
        {
            headless::write_png(std::string(dir) + "/" + name + "-" + c.what + "-with.png", e.with);
            headless::write_png(std::string(dir) + "/" + name + "-" + c.what + "-without.png", e.without);
        }
    }
    printf("lines    %zu of %zu changes in %zu functions tried, %.0f ms\n", probe.effects.size(), offered, showing.size(), ms);
    for (auto &[what, k] : by)
        printf("   %-9s %4d the same, %4d show, %4d only sound, %4d stand still, %4d crash\n", what.c_str(), k[FunctionEffect::Nothing],
               k[FunctionEffect::Shows], k[FunctionEffect::Sound], k[FunctionEffect::Freezes], k[FunctionEffect::Crashes]);
    return 0;
}

// Who sets a value (#112)? Of the work RAM bytes that take three values or more in `frames` frames of
// play, some at random: the instructions seen writing each are noted, then every one of them that
// can be left out is, and the same frames are played again. If those are all its writers, the byte
// stands still. Also says how many of them are in a function the call log knows.
int run_writers(int frames, int places)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    PseudoPlayer player(4242);
    player.menus = false;
    for (int i = 0; i < frames; i++)
        pads.push_back(player.next());
    std::vector<std::set<uint8_t>> held(sizeof Memory.RAM);
    for (int i = 0; i < frames; i++)
    {
        access.set_pads(pads[size_t(i)]);
        headless::run_frames(1);
        for (uint32_t o = 0; o < sizeof Memory.RAM; o++)
            held[o].insert(Memory.RAM[o]);
    }
    std::vector<uint32_t> lively;
    for (uint32_t o = 0; o < sizeof Memory.RAM; o++)
        if (held[o].size() >= 3)
            lively.push_back(o);
    size_t all = lively.size();
    Rng rng(7);
    for (size_t i = lively.size(); i > 1; i--)
        std::swap(lively[i - 1], lively[size_t(rng.range(0, int64_t(i) - 1))]);
    lively.resize(std::min(all, size_t(places)));
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    FunctionBodies bodies = function_bodies(clean, map.flags(), calls.functions(), where);
    auto known = [&](uint32_t at) {
        return std::any_of(bodies.begin(), bodies.end(), [&](auto &b) {
            return std::any_of(b.second.code.begin(), b.second.code.end(), [&](auto &c) { return c.at == at; });
        });
    };
    int still = 0, moved = 0, other = 0, explained = 0, missed = 0, crashed = 0;
    size_t lines = 0, in_function = 0, changeable_before = 0;
    for (uint32_t o : lively)
    {
        headless::load_state(start);
        rom.restore_clean();
        CodeMap seen(Memory.CalculatedSize);
        WriteWatch watch(o, o);
        RomTracer tracer;
        tracer.start(seen);
        tracer.watch_writes(&watch);
        uint8_t before = Memory.RAM[o];
        uint64_t turns = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            turns += Memory.RAM[o] != before;
            before = Memory.RAM[o];
        }
        tracer.stop();
        auto writers = watch.writers();
        uint64_t changes = 0;
        for (auto &w : writers)
            changes += w.changes;
        (changes >= turns ? explained : missed)++;
        std::vector<std::pair<uint32_t, int>> out;
        bool all_can = !writers.empty();
        std::string said;
        for (auto &w : writers)
        {
            uint8_t op = w.in_rom ? clean[w.at] : 0;
            std::string_view m = w.in_rom ? op_info(op).mnemonic : "";
            auto text = w.in_rom ? instruction_at(clean, seen.flags(), w.at, where) : std::nullopt;
            said += "  " + (text ? text->text : std::string("not in the ROM"));
            if (const char *only = getenv("CORRUPT_WRITERS_LIST"); text && strtoul(only, nullptr, 16) == 0x7E0000 + o) // its story
                for (size_t i = w.before.size() + 1; i-- > 0;)
                    if (auto l = instruction_at(clean, seen.flags(), i ? w.before[i - 1] : w.at, where))
                        printf("    0x%05X %s\n", l->start, l->text.c_str());
            lines++;
            in_function += w.in_rom && known(w.at);
            auto body_near = std::any_of(w.before.begin(), w.before.end(), [&](uint32_t b) {
                auto c = op_info(clean[b]);
                return c.mode == Mode::ImmM || c.mode == Mode::ImmX || math_partner(clean[b]);
            });
            changeable_before += body_near;
            bool can = w.in_rom && text && (m == "STA" || m == "STX" || m == "STY" || m == "STZ" || m == "INC" || m == "DEC" || m == "ASL" || m == "LSR" ||
                                            m == "ROL" || m == "ROR" || m == "TSB" || m == "TRB") && !(clean[w.at + 1] == 0x0B && clean[w.at + 2] == 0x42);
            if (can)
                out.push_back({ w.at, text->length });
            all_can &= can;
        }
        if (getenv("CORRUPT_WRITERS_LIST"))
            printf("  $7E%04X %llu changes, %zu writers:%s\n", o, (unsigned long long)turns, writers.size(), said.substr(0, 120).c_str());
        if (!all_can)
        {
            other++;
            continue;
        }
        headless::load_state(start);
        for (auto [at, n] : out)
            for (int k = 0; k < n; k++)
                rom.write(Target::ROM, at + uint32_t(k), 0xEA);
        uint8_t first = Memory.RAM[o];
        bool stood = true;
        uint32_t reboots = access.sample().reboots;
        for (int i = 0; i < frames && stood; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            stood &= Memory.RAM[o] == first;
        }
        auto end = access.sample();
        bool dead = end.cpu_halted || end.emulation_stopped || end.reboots != reboots;
        crashed += dead;
        (stood ? still : moved)++;
        if (!stood && getenv("CORRUPT_WRITERS_LIST"))
            printf("      MOVED ANYWAY%s\n", dead ? " (the game broke)" : "");
        rom.restore_clean();
    }
    printf("writers  %zu of %zu lively bytes looked at: %d have every change explained, %d don't\n", lively.size(), all, explained, missed);
    printf("writers  left out: %d STAND STILL, %d moved anyway (%d games broke); %d have a writer that can't be left out (stack, block move, DMA)\n",
           still, moved, crashed, other);
    printf("writers  %zu lines, %.1f a byte; %zu in a known function; %zu with a number or a sum just before\n", lines,
           double(lines) / double(std::max<size_t>(1, lively.size())), in_function, changeable_before);
    return 0;
}

// A few lines changed at once, unguarded, `frames` frames with somebody playing (#109): from the lines that
// show and go on, one at a time (good); chosen as the app does, checked together 10 s ahead with other buttons first (mix);
// from all the lines tried (any); and from the lines of the 64 busiest functions (busy).
int run_mix(int frames, int seeds, int many)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto start = headless::save_state();
    auto functions = calls.functions();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    auto lines_of = [&](const std::vector<uint32_t> &entries) {
        std::vector<FunctionToTry> out;
        std::set<uint32_t> seen;
        for (uint32_t entry : entries)
        {
            auto options = change_options(function_body(clean, map.flags(), entry, where), clean, map.flags(), where);
            std::erase_if(options, [&](const ChangeOption &o) { return !seen.insert(o.at).second; });
            for (auto &t : line_tries(options))
                out.push_back({ options[t.option].at, t.bytes });
        }
        return out;
    };
    std::vector<uint32_t> busy_entries;
    for (auto &f : busiest(functions, 64))
        busy_entries.push_back(f.entry);
    auto any = lines_of(showing_here(access, functions)), busy = lines_of(busy_entries);
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    EffectProbe probe;
    if (!probe.start(access, any, live))
        return 1;
    while (!probe.step(access, live, {}, 1000000))
        ;
    if (getenv("CORRUPT_MIX_LANDS")) // what the instant revert (#51) would take back of them
    {
        RomTracer tracer;
        DerailWatch watch;
        if (!tracer.start(map))
            return 1;
        tracer.watch_derails(&watch);
        EffectProbe again;
        again.take_derail = [&] { return tracer.take_derail(); };
        if (!again.start(access, any, live))
            return 1;
        while (!again.step(access, live, { map.data(), map.size() }, 1000000))
            ;
        int shows = 0, lands = 0, other = 0, differ = 0;
        for (size_t i = 0; i < again.effects.size(); i++)
        {
            auto &e = again.effects[i];
            differ += e.kind != probe.effects[i].kind;
            bool good = shows_and_goes_on(e);
            shows += good, lands += good && e.lands, other += !good && e.lands;
        }
        printf("mix      %d lines show and go on, %d of them land where no code is; %d of the other %zu do; %d answers differ with the watch\n", shows, lands, other, any.size() - size_t(shows), differ);
        return 0;
    }
    std::vector<FunctionToTry> good;
    for (size_t i = 0; i < probe.effects.size(); i++)
        if (shows_and_goes_on(probe.effects[i]))
            good.push_back(any[i]);
    struct Run
    {
        bool moving = false;
        std::vector<Picture> pictures;
    };
    auto play = [&](const std::vector<FunctionToTry> &set, int n, const std::function<Pads(int)> &pads) {
        Run r;
        headless::load_state(start);
        rom.restore_clean();
        for (auto &t : set)
            for (size_t i = 0; i < t.bytes.size(); i++)
                rom.write(Target::ROM, t.entry + uint32_t(i), t.bytes[i]);
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        int late = 0;
        for (int i = 0; i < n; i++)
        {
            access.set_pads(pads(i));
            headless::run_frames(1);
            auto signals = access.sample();
            if (signals.picture_valid)
            {
                late += i >= n - 300 && signals.picture_hash != picture;
                picture = signals.picture_hash;
            }
            if (i % 10 == 9)
            {
                Picture pic;
                access.picture(pic, false);
                r.pictures.push_back(std::move(pic));
            }
        }
        auto end = access.sample();
        r.moving = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
        return r;
    };
    auto apart = [](const Run &a, const Run &b) {
        double sum = 0;
        for (size_t i = 0; i < a.pictures.size(); i++)
            sum += differing_share(a.pictures[i], b.pictures[i]) / double(a.pictures.size());
        return sum;
    };
    printf("mix      %zu lines show and go on, of %zu; %zu in the busiest functions\n", good.size(), any.size(), busy.size());
    if (good.size() < size_t(many))
        return 0;
    const char *names[] = { "good", "mix", "any", "busy" };
    int moving[4] = {}, both[4] = {}, small[4] = {}, swamped[4] = {}, clean_moving = 0, checks = 0;
    for (int seed = 1; seed <= seeds; seed++)
    {
        std::vector<Pads> pads;
        PseudoPlayer p(uint64_t(4000 + seed));
        p.menus = false;
        for (int i = 0; i < frames; i++)
            pads.push_back(p.next());
        auto played = [&](int i) { return pads[size_t(i)]; };
        Run plain = play({}, frames, played);
        clean_moving += plain.moving;
        for (int arm = 0; arm < 4; arm++)
        {
            Rng rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL + uint64_t(arm));
            auto &from = arm < 2 ? good : arm == 2 ? any : busy;
            auto pick = [&] {
                std::vector<FunctionToTry> set;
                for (int tries = 0; tries < 100 && set.size() < size_t(many); tries++)
                {
                    auto &t = from[size_t(rng.range(0, int64_t(from.size()) - 1))];
                    if (std::none_of(set.begin(), set.end(), [&](auto &o) { return o.entry == t.entry; }))
                        set.push_back(t);
                }
                return set;
            };
            auto set = pick();
            if (arm == 1) // as the app does it, all from the lines nobody has tried yet
            {
                headless::load_state(start);
                rom.restore_clean();
                auto shuffled = any;
                for (size_t i = shuffled.size(); i > 1; i--)
                    std::swap(shuffled[i - 1], shuffled[size_t(rng.range(0, int64_t(i) - 1))]);
                std::vector<Change> lines;
                for (auto &t : shuffled)
                {
                    Change c;
                    c.at = t.entry;
                    c.value = t.bytes;
                    c.was.assign(clean.begin() + t.entry, clean.begin() + t.entry + long(t.bytes.size()));
                    lines.push_back(c);
                }
                LineMix mix;
                set.clear();
                if (mix.start(access, lines, live))
                    while (!mix.step(access, live, {}, 20))
                        checks += 20;
                for (auto &c : mix.chosen)
                    set.push_back({ c.at, c.value });
                if (const char *dir = getenv("CORRUPT_MIX_OUT"))
                {
                    Recipe out;
                    out.name = "surprise " + std::to_string(seed);
                    out.changes = mix.chosen;
                    std::ofstream(std::string(dir) + "/" + std::to_string(seed) + ".json") << write_recipe(out);
                }
            }
            Run r = play(set, frames, played);
            double d = apart(r, plain);
            moving[arm] += r.moving;
            both[arm] += r.moving && d > kVisible;
            small[arm] += r.moving && d > 0.001 && d <= kVisible;
            swamped[arm] += r.moving && d > 0.5;
        }
    }
    rom.restore_clean();
    printf("mix      clean %d of %d moving; %.0f frames played to choose a set\n", clean_moving, seeds, double(checks) / seeds);
    for (int arm = 0; arm < 4; arm++)
        printf("   %-5s %2d moving, %2d MOVING AND VISIBLE, %2d of those over half the picture; %2d more moving with a small difference\n", names[arm], moving[arm], both[arm], swamped[arm], small[arm]);
    return 0;
}

// Does the emulator itself survive (#115)? From places in the game, everything a corrupted game could reach is hit at
// random: picture and DMA registers, HDMA tables that write them in the middle of a picture, video memory, work RAM,
// the running code, the CPU's own registers; then 90 frames, and the state saved and loaded back. Meant for a build
// with -fsanitize=address,bounds: what counts is that nothing is touched outside the core's own memory. Each seed is
// printed before it runs, so a crash names it; run that one alone with [first].
int run_torture(int seeds, int first)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    PseudoPlayer walk(100);
    std::vector<std::vector<uint8_t>> places;
    for (int i = 0; i < lead; i++)
    {
        walk.menus = i < lead / 2;
        access.set_pads(walk.next());
        headless::run_frames(1);
        if (i % (lead / 8) == lead / 8 - 1)
            places.push_back(headless::save_state());
    }
    std::vector<uint8_t> rom(Memory.ROM, Memory.ROM + Memory.CalculatedSize);
    int halted = 0;
    for (int seed = first; seed < first + seeds; seed++)
    {
        fprintf(stderr, "torture %d\n", seed);
        std::copy(rom.begin(), rom.end(), Memory.ROM);
        headless::load_state(places[size_t(seed) % places.size()]);
        Rng dice(uint64_t(seed) + 1);
        auto byte = [&] { return uint8_t(dice.range(0, 255)); };
        auto often = [&](int percent) { return dice.range(0, 99) < percent; };
        auto registers = [&](int n) {
            for (int i = 0; i < n; i++)
                S9xSetPPU(byte(), uint16_t(dice.range(0x2100, 0x2133)));
        };
        auto spoil = [&](uint8_t *at, size_t size, int n) {
            for (int i = 0; i < n; i++)
                at[size_t(dice.range(0, int64_t(size) - 1))] = byte();
        };
        PseudoPlayer pads(uint32_t(seed + 1));
        for (int f = 0; f < 90; f++)
        {
            if (f % 15 == 0)
            {
                if (often(60))
                    registers(int(dice.range(1, 40)));
                if (often(50))
                    for (int c = 0; c < 8; c++)
                        if (often(50))
                        {
                            for (int r = 0; r < 11; r++)
                                S9xSetCPU(byte(), uint16_t(0x4300 + c * 16 + r));
                            if (often(60)) // a table in work RAM, for a register that draws
                                S9xSetCPU(0x7E, uint16_t(0x4304 + c * 16)), S9xSetCPU(uint8_t(dice.range(0, 0x33)), uint16_t(0x4301 + c * 16));
                        }
                if (often(50))
                    S9xSetCPU(byte(), 0x420C);
                if (often(20))
                    S9xSetCPU(byte(), 0x420B);
                if (often(40))
                    spoil(Memory.VRAM, 0x10000, 4000);
                if (often(40))
                    for (int i = 0; i < 100; i++)
                        S9xSetPPU(byte(), 0x2102), S9xSetPPU(byte(), 0x2103), S9xSetPPU(byte(), 0x2104), S9xSetPPU(byte(), 0x2104);
                if (often(40))
                    spoil(Memory.RAM, 0x20000, int(dice.range(1, 3000)));
                if (often(30))
                    spoil(Memory.ROM, rom.size(), int(dice.range(1, 20000)));
                if (often(25))
                    if (CPU.PCBase >= Memory.ROM && CPU.PCBase < Memory.ROM + rom.size()) // the code that runs now
                        for (int i = 0; i < 8; i++)
                            Memory.ROM[(size_t(CPU.PCBase - Memory.ROM) + Registers.PCw + size_t(dice.range(0, 400))) % rom.size()] = byte();
                if (often(15))
                    Registers.X.W = uint16_t(dice.range(0, 65535)), Registers.Y.W = uint16_t(dice.range(0, 65535)), Registers.S.W = uint16_t(dice.range(0, 65535)),
                    Registers.D.W = uint16_t(dice.range(0, 65535)), Registers.DB = byte();
                if (often(15))
                    S9xSetPCBase(uint32_t(dice.range(0, 0xFFFFFF)));
                if (often(15))
                    for (int i = 0; i < 4; i++)
                        S9xSetPPU(byte(), uint16_t(0x2140 + i));
            }
            access.set_pads(pads.next());
            headless::run_frames(1);
            if (f % 10 == 9)
            {
                Picture p;
                access.picture(p, f % 20 == 9);
                access.sample();
            }
            if (f == 45)
                headless::load_state(headless::save_state());
        }
        halted += access.sample().cpu_halted;
    }
    std::copy(rom.begin(), rom.end(), Memory.ROM);
    printf("torture  %d seeds from %d done, %d left the game halted\n", seeds, first, halted);
    return 0;
}

// What do the bytes do (#114)? One byte of work RAM the game is about to read gets another value, once, and the
// next 2.5 s are played against nothing changed: like What Do They Do? for functions. Then whether that is worth
// aiming by: some bytes poked every quarter of a second while somebody plays on from here, and from 30 s later:
// those that did something and went on (good), any the game read (read), those #96 calls smooth or jumpy
// (moving), any (any).
int run_bytes(int most, int runs, int each)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    RamBehaviour behaviour;
    PseudoPlayer walk(100);
    std::span<uint8_t> ram(Memory.RAM, sizeof(Memory.RAM));
    auto play_on = [&](int n, bool in_menus) {
        for (int i = 0; i < n; i++)
        {
            walk.menus = in_menus && i < int(n * menus);
            access.set_pads(walk.next());
            behaviour.look(ram);
            behaviour.wrote(ram);
            headless::run_frames(1);
        }
    };
    play_on(lead, true);
    auto here = headless::save_state();
    constexpr int kWindow = 150, kLook = 10;
    // The run with nothing changed: a state, the picture and the bytes read by then, every ten frames.
    std::vector<std::vector<uint8_t>> stops;
    std::vector<Picture> plain;
    std::vector<uint32_t> reads(ram.size(), 0);
    std::vector<int> first(ram.size(), -1);
    access.begin_unseen();
    for (int f = 0; f < kWindow; f++)
    {
        if (f % kLook == 0)
            stops.push_back(headless::save_state());
        S9xWramReads = reads.data();
        access.set_pads(effect_buttons(uint32_t(f)));
        access.run_unseen_frame(f % kLook == kLook - 1);
        S9xWramReads = nullptr;
        if (f % kLook != kLook - 1)
            continue;
        access.picture(plain.emplace_back(), false);
        for (size_t o = 0; o < reads.size(); o++)
            if (reads[o] && first[o] < 0)
                first[o] = f / kLook;
    }
    std::vector<uint32_t> read;
    for (uint32_t o = 0; o < ram.size(); o++)
        if (first[o] >= 0)
            read.push_back(o);
    Rng rng(7);
    auto tries = read;
    for (size_t i = tries.size(); i > 1; i--)
        std::swap(tries[i - 1], tries[size_t(rng.range(0, int64_t(i) - 1))]);
    tries.resize(std::min(tries.size(), size_t(most)));
    std::map<std::string, int> kinds;
    std::vector<uint32_t> good, bad;
    auto began = std::chrono::steady_clock::now();
    int played = 0;
    for (uint32_t o : tries)
    {
        headless::load_state(stops[size_t(first[o])]);
        uint32_t reboots = access.sample().reboots;
        ram[o] ^= byte_flip(o);
        double apart = 0;
        bool dead = false;
        std::vector<uint64_t> looks;
        for (int f = first[o] * kLook; f < kWindow && !dead; f++, played++)
        {
            bool look = f % kLook == kLook - 1;
            access.set_pads(effect_buttons(uint32_t(f)));
            access.run_unseen_frame(look);
            auto s = access.sample();
            dead = s.cpu_halted || s.emulation_stopped || s.reboots != reboots;
            if (!look || dead)
                continue;
            looks.push_back(s.picture_hash);
            Picture p;
            access.picture(p, false);
            apart = std::max(apart, differing_share(p, plain[size_t(f / kLook)]));
        }
        bool still = looks.size() >= 4 && std::all_of(looks.end() - 4, looks.end(), [&](uint64_t h) { return h == looks.back(); });
        std::string kind = dead ? "crashes" : still && apart > 0 ? "stands still" : apart > 0.5 ? "covers" : apart > 0.0005 ? "shows" : "nothing";
        kinds[kind]++;
        if (kind == "shows")
            good.push_back(o);
        else if (kind != "nothing")
            bad.push_back(o);
    }
    access.end_unseen();
    double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    // As the app does it: many at a time. The same answers?
    headless::load_state(here);
    ByteProbe probe;
    probe.together = size_t(getenv("CORRUPT_BYTES_TOGETHER") ? atoi(getenv("CORRUPT_BYTES_TOGETHER")) : 16);
    std::vector<ByteEffect> effects;
    auto began_all = std::chrono::steady_clock::now();
    if (!probe.start(access, ram, { Memory.ROM, Memory.CalculatedSize }, 0, uint32_t(ram.size() - 1)))
        return 1;
    while (!probe.step(access, { Memory.ROM, Memory.CalculatedSize }, {}, 1000, effects))
        ;
    double all_took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began_all).count();
    std::map<ByteDoes, int> does;
    size_t worth = 0;
    for (auto &e : effects)
        does[e.does]++, worth += e.worth_it();
    printf("bytes    all %zu of %zu in %.1f s, %zu tries: %d nothing, %d sound, %d show, %d stop, %d crash; %zu worth it\n", probe.settled(), probe.of(), all_took, probe.tries(),
           does[ByteDoes::Nothing], does[ByteDoes::Sound], does[ByteDoes::Shows], does[ByteDoes::Stops], does[ByteDoes::Crashes], worth);
    int same = 0, missed = 0, extra = 0;
    std::set<uint32_t> something(good.begin(), good.end());
    something.insert(bad.begin(), bad.end());
    for (uint32_t o : tries)
    {
        bool a = something.count(o) != 0, b = effects[o].does > ByteDoes::Sound;
        same += a == b, missed += a && !b, extra += b && !a;
    }
    printf("bytes    against one at a time: %d the same, %d only alone, %d only in the search\n", same, missed, extra);
    good.clear();
    for (uint32_t o = 0; o < effects.size(); o++)
        if (effects[o].worth_it())
            good.push_back(o);
    printf("bytes    %zu read in 2.5 s; %zu tried in %.1f s, %.0f frames each:", read.size(), tries.size(), took, double(played) / double(tries.size()));
    for (auto &[k, n] : kinds)
        printf(" %d %s", n, k.c_str());
    printf("\n");
    std::vector<uint32_t> moving;
    auto of_kind = behaviour.kinds();
    for (uint32_t o = 0; o < of_kind.size(); o++)
        if (auto k = RamKind(of_kind[o]); k == RamKind::Smooth || k == RamKind::Jumpy)
            moving.push_back(o);
    // CORRUPT_BYTES_FILM=<dir>: 8 s from here as pictures, a run for each seed: clean, any byte poked, those that did something.
    if (const char *film = getenv("CORRUPT_BYTES_FILM"))
    {
        int every = getenv("CORRUPT_BYTES_EVERY") ? atoi(getenv("CORRUPT_BYTES_EVERY")) : 30;
        for (int run = 0; run < 3 * runs; run++)
        {
            int arm = run % 3, seed = run / 3 + 1;
            if (arm == 2 && good.empty())
                continue;
            headless::load_state(here);
            PseudoPlayer p(uint64_t(4000 + seed));
            p.menus = false;
            Rng dice(uint64_t(seed) * 31 + 1);
            for (int i = 0; i < 480; i++)
            {
                if (arm && i >= 60 && i % every == 0)
                    for (int k = 0; k < each; k++)
                    {
                        uint32_t o = arm == 1 ? uint32_t(dice.range(0, int64_t(ram.size()) - 1)) : good[size_t(dice.range(0, int64_t(good.size()) - 1))];
                        ram[o] ^= uint8_t(dice.range(1, 255));
                    }
                access.set_pads(p.next());
                headless::run_frames(1);
                char name[40];
                snprintf(name, sizeof name, "/%d-%s/%04d.png", seed, arm == 0 ? "clean" : arm == 1 ? "any" : "good", i + 1);
                Picture pic;
                access.picture(pic, false);
                headless::write_png(film + std::string(name), pic);
            }
        }
        return 0;
    }
    // How they hold up: here, and 30 s on.
    headless::load_state(here);
    play_on(1800, false);
    auto later = headless::save_state();
    const char *names[] = { "good", "read", "moving", "any" };
    for (int place = 0; place < 2; place++)
    {
        int alive[4] = {}, seen[4] = {}, both[4] = {}, clean = 0;
        double sum[4] = {};
        for (int seed = 1; seed <= runs; seed++)
        {
            std::vector<Pads> pads;
            PseudoPlayer p(uint64_t(4000 + seed));
            p.menus = false;
            for (int i = 0; i < 600; i++)
                pads.push_back(p.next());
            std::vector<Picture> normal;
            for (int arm = -1; arm < 4; arm++)
            {
                headless::load_state(place ? later : here);
                Rng dice(uint64_t(seed) * 31 + uint64_t(arm + 1));
                const auto *from = arm == 0 ? &good : arm == 1 ? &read : &moving;
                if (arm >= 0 && arm < 3 && from->empty())
                    continue;
                uint32_t reboots = access.sample().reboots;
                uint64_t picture = 0;
                int late = 0;
                double apart = 0;
                size_t look = 0;
                for (int i = 0; i < 600; i++)
                {
                    if (arm >= 0 && i % 15 == 0 && i < 300)
                        for (int k = 0; k < each; k++)
                        {
                            uint32_t o = arm == 3 ? uint32_t(dice.range(0, int64_t(ram.size()) - 1)) : (*from)[size_t(dice.range(0, int64_t(from->size()) - 1))];
                            ram[o] ^= uint8_t(dice.range(1, 255));
                        }
                    access.set_pads(pads[size_t(i)]);
                    headless::run_frames(1);
                    auto s = access.sample();
                    if (s.picture_valid)
                    {
                        late += i >= 300 && s.picture_hash != picture;
                        picture = s.picture_hash;
                    }
                    if (i % 10 != 9)
                        continue;
                    Picture pic;
                    access.picture(pic, false);
                    if (arm < 0)
                        normal.push_back(std::move(pic));
                    else
                        apart += differing_share(pic, normal[look++]) / 60;
                }
                auto end = access.sample();
                bool ok = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
                if (arm < 0)
                {
                    clean += ok;
                    continue;
                }
                alive[arm] += ok, seen[arm] += apart > 0.02, both[arm] += ok && apart > 0.02;
                sum[arm] += ok ? apart : 0;
            }
        }
        printf("bytes    %s, clean %d of %d moving;", place ? "30 s later" : "from here ", clean, runs);
        for (int arm = 0; arm < 4; arm++)
            printf("  %s %d moving, %d and different (%.0f%%)", names[arm], alive[arm], both[arm], 100 * sum[arm] / std::max(1, alive[arm]));
        printf("\n");
    }
    return 0;
}

// Slow Rot (#113): one more line changed every `gap` frames, the old ones staying, unguarded, while somebody
// plays. How many of the runs still move after each, and how far the picture is from the clean game's:
// each line found as the app does it, on top of those before (rot); any line of the functions that show
// something (any); any line of the 64 busiest functions (busy).
int run_rot(int gap, int steps, int runs)
{
    int lead = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
    double menus = getenv("CORRUPT_CLIP_MENUS") ? atof(getenv("CORRUPT_CLIP_MENUS")) : 0.5;
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < int(lead * menus);
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto start = headless::save_state();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    auto lines_of = [&](const std::vector<uint32_t> &entries) {
        std::vector<Change> out;
        std::set<uint32_t> seen;
        for (uint32_t entry : entries)
        {
            auto options = change_options(function_body(clean, map.flags(), entry, where), clean, map.flags(), where);
            std::erase_if(options, [&](const ChangeOption &o) { return !seen.insert(o.at).second; });
            for (auto &t : line_tries(options))
                out.push_back(make_change(entry, options[t.option], t.kind, t.bytes, clean));
        }
        return out;
    };
    std::vector<uint32_t> busy_entries;
    for (auto &f : busiest(calls.functions(), 64))
        busy_entries.push_back(f.entry);
    auto any = lines_of(showing_here(access, calls.functions())), busy = lines_of(busy_entries);
    std::span<uint8_t> live(Memory.ROM, Memory.CalculatedSize);
    setvbuf(stdout, nullptr, _IOLBF, 0);
    LineMixConfig one;
    one.many = 1;
    one.enough = size_t(getenv("CORRUPT_ROT_ENOUGH") ? atoi(getenv("CORRUPT_ROT_ENOUGH")) : 3);
    one.drowned = getenv("CORRUPT_ROT_DROWNED") ? atof(getenv("CORRUPT_ROT_DROWNED")) : one.drowned;
    one.gentle_only = getenv("CORRUPT_ROT_GENTLE") != nullptr;
    one.most = 30;
    int first = getenv("CORRUPT_ROT_SEED") ? atoi(getenv("CORRUPT_ROT_SEED")) : 1;
    const char *names[] = { "rot", "any", "busy" };
    std::vector<std::array<int, 3>> moving(size_t(steps), { 0, 0, 0 });
    std::vector<std::array<double, 3>> apart(size_t(steps), { 0, 0, 0 });
    int none = 0, clean_moving = 0, looks = 0;
    double ms = 0;
    for (int seed = first; seed < first + runs; seed++)
    {
        std::vector<Pads> pads;
        PseudoPlayer p(uint64_t(4000 + seed));
        p.menus = false;
        for (int i = 0; i < gap * steps; i++)
            pads.push_back(p.next());
        std::vector<Picture> plain;
        for (int arm = -1; arm < 3; arm++)
        {
            headless::load_state(start);
            rom.restore_clean();
            Rng rng(uint64_t(seed) * 0x9E3779B97F4A7C15ULL + uint64_t(arm + 1));
            std::vector<Change> in;
            auto free = [&](const Change &c) { return std::none_of(in.begin(), in.end(), [&](auto &o) { return changes_overlap(o, c); }); };
            uint32_t reboots = access.sample().reboots;
            size_t look = 0;
            for (int step = 0; step < steps; step++)
            {
                std::optional<Change> next;
                auto &from = arm == 2 ? busy : any;
                if (arm == 0)
                {
                    std::vector<Change> lines;
                    for (auto &c : from)
                        if (free(c))
                            lines.push_back(c);
                    for (size_t i = lines.size(); i > 1; i--)
                        std::swap(lines[i - 1], lines[size_t(rng.range(0, int64_t(i) - 1))]);
                    LineMix mix(one);
                    auto t = std::chrono::steady_clock::now();
                    RomTracer tracer; // as in the app: not what the instant revert would take back
                    DerailWatch watch;
                    if (!tracer.start(map))
                        return 1;
                    tracer.watch_derails(&watch);
                    mix.take_derail = [&] { return tracer.take_derail(); };
                    if (mix.start(access, lines, live))
                        while (!mix.step(access, live, { map.data(), map.size() }, 120))
                            ;
                    tracer.stop();
                    ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
                    looks++;
                    if (!mix.chosen.empty())
                        next = mix.chosen[0];
                    none += mix.chosen.empty();
                }
                else if (arm > 0)
                    for (int tries = 0; tries < 100 && !next; tries++)
                        if (auto &c = from[size_t(rng.range(0, int64_t(from.size()) - 1))]; free(c))
                            next = c;
                if (next)
                {
                    in.push_back(*next);
                    for (size_t i = 0; i < next->value.size(); i++)
                        rom.write(Target::ROM, next->at + uint32_t(i), next->value[i]);
                }
                uint64_t picture = 0;
                int late = 0;
                double sum = 0;
                for (int i = 0; i < gap; i++)
                {
                    access.set_pads(pads[size_t(step * gap + i)]);
                    headless::run_frames(1);
                    auto s = access.sample();
                    if (s.picture_valid)
                    {
                        late += s.picture_hash != picture;
                        picture = s.picture_hash;
                    }
                    if (const char *film = getenv("CORRUPT_ROT_FILM"); film && arm < 1 && seed == first)
                    {
                        char name[40];
                        snprintf(name, sizeof name, "/%s/%04d.png", arm ? "clean-s1" : "s1", step * gap + i + 1);
                        Picture pic;
                        access.picture(pic, false);
                        headless::write_png(film + std::string(name), pic);
                    }
                    if (i % 10 == 9)
                    {
                        Picture pic;
                        access.picture(pic, false);
                        if (arm < 0)
                            plain.push_back(std::move(pic));
                        else
                            sum += differing_share(pic, plain[look++]) / double(gap / 10);
                    }
                }
                auto end = access.sample();
                bool alive = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && late >= 3;
                if (arm < 0)
                    clean_moving += alive;
                else if (alive)
                {
                    moving[size_t(step)][size_t(arm)]++;
                    apart[size_t(step)][size_t(arm)] += sum;
                }
                if (arm >= 0 && getenv("CORRUPT_ROT_LIST") && next)
                    printf("  %s %d.%-2d %s %s %.0f%%%s\n", names[arm], seed, step + 1, hex(where.cpu_address(next->at).value_or(0)).c_str(),
                           change_words(*next, clean, where.cpu_address(next->at)).c_str(), 100 * sum, alive ? "" : "  STOPPED");
                if (end.cpu_halted || end.emulation_stopped)
                    break;
            }
            if (const char *dir = getenv("CORRUPT_ROT_OUT"); dir && arm == 0)
            {
                Recipe out;
                out.name = "rot " + std::to_string(seed);
                out.changes = in;
                std::ofstream(std::string(dir) + "/" + std::to_string(seed) + ".json") << write_recipe(out);
            }
        }
    }
    rom.restore_clean();
    printf("rot      %zu and %zu lines to choose from; clean %d of %d moving; %.0f ms to find one, %d of %d not found\n", any.size(), busy.size(),
           clean_moving, runs * steps, ms / std::max(1, looks), none, looks);
    for (int step = 0; step < steps; step++)
    {
        printf("rot %2d  ", step + 1);
        for (size_t arm = 0; arm < 3; arm++)
            printf("  %s %d moving, %3.0f%% apart", names[arm], moving[size_t(step)][arm],
                   100 * apart[size_t(step)][arm] / std::max(1, moving[size_t(step)][arm]));
        printf("\n");
    }
    return 0;
}

int run_find(int frames, int every, int targets, bool bits = false)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < lead / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
    }
    size_t size = memory.size(Target::WRAM);
    std::vector<std::vector<uint8_t>> looks;
    auto look = [&] { looks.emplace_back(memory.data(Target::WRAM), memory.data(Target::WRAM) + size); };
    look();
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 1; i <= frames; i++)
        {
            access.set_pads(p.next());
            headless::run_frames(1);
            if (i % every == 0)
                look();
        }
    }
    size_t steps = looks.size() - 1;
    if (steps < 2)
    {
        printf("find     too few looks: play more frames\n");
        return 1;
    }
    // A place is a byte, or with `bits` a bit (its byte * 8 + the bit).
    size_t places = bits ? size * 8 : size;
    auto held = [&](size_t look, uint32_t place) -> uint8_t {
        return bits ? (looks[look][place >> 3] >> (place & 7)) & 1 : looks[look][place];
    };
    std::vector<uint32_t> changes(places, 0);
    for (size_t k = 1; k < looks.size(); k++)
        for (size_t o = 0; o < size; o++)
        {
            uint8_t differ = looks[k][o] ^ looks[k - 1][o];
            if (!bits)
                changes[o] += differ != 0;
            else
                for (int b = 0; differ; b++, differ >>= 1)
                    changes[o * 8 + size_t(b)] += differ & 1;
        }
    enum { kNever, kOnce, kFew, kSometimes, kBusy, kKinds };
    const char *kind_names[kKinds] = { "never", "once", "2-3 times", "4+ times", "busy" };
    std::vector<uint32_t> of_kind[kKinds];
    for (uint32_t o = 0; o < places; o++)
    {
        double share = double(changes[o]) / double(steps);
        of_kind[changes[o] == 0 ? kNever : share > 0.5 ? kBusy : changes[o] == 1 ? kOnce : changes[o] <= 3 ? kFew : kSometimes]
            .push_back(o);
    }
    printf("find     %zu looks at work RAM, one every %d frames, after %d of pseudo-play\n", looks.size(), every, lead);
    printf("find     %s that changed between looks: never %zu, once %zu, 2 or 3 times %zu, 4 times up to half the "
           "looks %zu, busy %zu\n",
           bits ? "bits" : "bytes", of_kind[kNever].size(), of_kind[kOnce].size(), of_kind[kFew].size(), of_kind[kSometimes].size(),
           of_kind[kBusy].size());

    enum { kFull, kNoDirection, kOnlyChanges, kWays };
    const char *way_names[kWays] = { "up/down/same at every look", "changed/same at every look", "up/down only when it changed" };
    auto median = [](std::vector<size_t> v) -> size_t {
        if (v.empty())
            return 0;
        std::sort(v.begin(), v.end());
        return v[v.size() / 2];
    };
    int lost = 0;
    for (int kind = kOnce; kind < kKinds; kind++)
    {
        auto pool = of_kind[kind];
        std::mt19937 pick(89);
        std::shuffle(pool.begin(), pool.end(), pick);
        if (pool.size() > size_t(targets))
            pool.resize(size_t(targets));
        if (pool.empty())
        {
            printf("%-9s no such bytes\n", kind_names[kind]);
            continue;
        }
        for (int way = 0; way < kWays; way++)
        {
            std::vector<size_t> to_ten, to_one, left;
            for (uint32_t target : pool)
            {
                ValueSearch search;
                search.start(looks[0], bits ? ValueSearch::kBit : 1);
                size_t answers = 0, ten = 0, one = 0;
                for (size_t k = 1; k < looks.size(); k++)
                {
                    uint8_t was = held(k - 1, target), now = held(k, target);
                    if (way == kOnlyChanges && now == was)
                    {
                        // Not answered: the next answer compares with the last one given, which
                        // for this byte is the same value, so Up and Down stay truthful.
                        continue;
                    }
                    ValueTest test = now == was  ? ValueTest::Same
                                     : way == kNoDirection ? ValueTest::Changed
                                     : now > was ? ValueTest::Up
                                                 : ValueTest::Down;
                    size_t n = search.answer(test, looks[k]);
                    answers++;
                    if (!ten && n <= 10)
                        ten = answers;
                    if (!one && n <= 1)
                        one = answers;
                }
                lost += bits ? !search.holds(target >> 3, int(target & 7)) : !search.holds(target);
                if (ten)
                    to_ten.push_back(ten);
                if (one)
                    to_one.push_back(one);
                left.push_back(search.left());
            }
            printf("%-9s %-28s %3zu of %zu down to 10 places (median %zu answers), %3zu down to 1 (median %zu); median "
                   "%zu left at the end\n",
                   kind_names[kind], way_names[way], to_ten.size(), pool.size(), median(to_ten), to_one.size(),
                   median(to_one), median(left));
        }
    }
    // A number that never changes can't be told from the rest of what never changes.
    printf("never     Stayed the Same at every look leaves all %zu %s that never changed\n", of_kind[kNever].size(),
           bits ? "bits" : "bytes");
    printf("result   %s\n", lost ? "a search LOST its own target" : "every search kept its target");
    return lost ? 1 : 0;
}

// --gate: a rule gated on a memory trigger (#90) on a real game. The pseudo-player plays
// CORRUPT_CLIP_LEAD frames (default 1800), then `frames` frames are looked at every 30 to pick
// a bit of work RAM that is on about half the time and flips now and then: a stand-in for a
// flag like "in the air". Four checks from the same start, with the same buttons:
//  1. A rule on the picture lens (which can't change the game) gated on the bit, every frame:
//     it must fire in exactly the frames where the bit was set as the frame started.
//  2. The recipe given, every rule gated on the bit, twice: both runs must end in the same state
//     (a gate adds nothing a replay can't repeat), and fire less than ungated.
//  3. The same recipe ungated, for the firings a gate takes away and the time a frame takes.
//  4. Strength maps on the bit (#91): a lens rule from strength 0, up 1 a frame while the bit
//     is set and down 0.5 while not, must follow it frame for frame; the recipe with that map
//     on every rule, twice, must give the same strengths and the same end state.
int run_gate(const Recipe &base, int frames)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < lead / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
    }
    clear_chips(memory);
    auto start = headless::save_state();
    std::vector<Pads> pads;
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
            pads.push_back(p.next());
    }
    // Pick the bit: on in 35-65% of the looks, flipping in 5-30% of them; the closest to half.
    size_t size = memory.size(Target::WRAM);
    std::vector<uint32_t> on(size * 8, 0), flips(size * 8, 0);
    std::vector<uint8_t> before(memory.data(Target::WRAM), memory.data(Target::WRAM) + size);
    int looks = 0;
    for (int i = 0; i < frames; i++)
    {
        access.set_pads(pads[size_t(i)]);
        headless::run_frames(1);
        if (i % 30 != 29)
            continue;
        looks++;
        const uint8_t *now = memory.data(Target::WRAM);
        for (size_t o = 0; o < size; o++)
            for (int b = 0; b < 8; b++)
            {
                on[o * 8 + size_t(b)] += (now[o] >> b) & 1;
                flips[o * 8 + size_t(b)] += ((now[o] ^ before[o]) >> b) & 1;
            }
        before.assign(now, now + size);
    }
    int best = -1;
    double best_off = 1;
    size_t candidates = 0;
    for (size_t p = 0; p < on.size() && looks; p++)
    {
        double share = double(on[p]) / looks, flip = double(flips[p]) / looks;
        if (share < 0.35 || share > 0.65 || flip < 0.05 || flip > 0.30)
            continue;
        candidates++;
        if (std::abs(share - 0.5) < best_off)
            best_off = std::abs(share - 0.5), best = int(p);
    }
    if (best < 0)
    {
        printf("gate     no bit of work RAM was on about half the time in %d looks: play more frames\n", looks);
        return 1;
    }
    MemoryTrigger flag;
    flag.where = { Target::WRAM, uint32_t(best >> 3), uint32_t(best >> 3) };
    flag.bit = best & 7;
    printf("gate     the flag: %s (on in %u of %d looks, flipped %u times; %zu such bits)\n",
           describe_memory_trigger(flag).c_str(), on[size_t(best)], looks, flips[size_t(best)], candidates);

    static MemoryTrigger watched;
    static int true_frames;
    static std::vector<uint8_t> flag_track;   // the flag, each frame, where the engine reads it
    static std::vector<double> strength_track; // the first rule's strength after the frame (#91)
    watched = flag;
    auto hook = [] {
        bool on = trigger_true(watched, memory);
        true_frames += on;
        flag_track.push_back(on);
        engine.on_frame(rom);
        strength_track.push_back(engine.recipe().rules.empty() ? 0 : engine.recipe().rules[0].intensity * 100.0);
        access.note_frame_start();
    };
    auto run = [&](const Recipe &recipe, bool gated, double *ms = nullptr) {
        headless::load_state(start);
        clear_chips(memory);
        rom.game_loaded(SnesCoreAccess::locked_rom());
        engine.set_memory_triggers(gated ? MemoryTriggers{ { "Flag", flag } } : MemoryTriggers{});
        engine.set_recipe(recipe);
        engine.set_active(true);
        true_frames = 0;
        flag_track.clear();
        strength_track.clear();
        S9xCorruptFrameHook = hook;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
        }
        if (ms)
            *ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
        S9xCorruptFrameHook = nullptr;
        engine.set_active(false);
    };
    auto state_hash = [] {
        uint64_t h = 0xcbf29ce484222325ULL;
        for (uint8_t b : headless::save_state())
            h = (h ^ b) * 0x100000001b3ULL;
        return h;
    };
    int bad = 0;

    // 1. The lens rule: the game plays as clean, so the flag is what it was in the looks.
    Recipe lens;
    lens.name = "gated lens";
    lens.seed = 90;
    Rule tally;
    tally.name = "tally";
    tally.range = { Target::PICTURE, 0, 0 };
    tally.op = { .type = OpType::Add, .min = 1, .max = 1 };
    tally.when = { .type = TriggerType::EveryFrames, .every = 1 };
    tally.when.only_while = "Flag";
    lens.rules.push_back(tally);
    run(lens, true);
    uint64_t fired = engine.status().firings;
    printf("gate     a rule on the picture lens, every frame while the flag is on: fired %llu times; the flag was on in "
           "%d of %d frames: %s\n",
           (unsigned long long)fired, true_frames, frames, fired == uint64_t(true_frames) ? "exact" : "MISMATCH");
    bad += fired != uint64_t(true_frames);
    Rule not_tally = tally;
    not_tally.when.only_while_not = true;
    lens.rules = { not_tally };
    run(lens, true);
    uint64_t fired_not = engine.status().firings;
    printf("gate     the same while the flag is not on: fired %llu times, with the first %llu of %d: %s\n",
           (unsigned long long)fired_not, (unsigned long long)(fired + fired_not), frames,
           fired + fired_not == uint64_t(frames) ? "every frame went to one of them" : "MISMATCH");
    bad += fired + fired_not != uint64_t(frames);
    clear_chips(memory);

    // 2 and 3. The recipe, gated twice and ungated.
    Recipe gated = base;
    size_t gates = 0;
    for (auto &r : gated.rules)
        if (r.when.type != TriggerType::AtLoad)
            r.when.only_while = "Flag", gates++;
    double ms_gated = 0, ms_plain = 0;
    run(gated, true, &ms_gated);
    uint64_t firings_a = engine.status().firings, hash_a = state_hash();
    int on_a = true_frames;
    run(gated, true);
    uint64_t firings_b = engine.status().firings, hash_b = state_hash();
    run(base, false, &ms_plain);
    uint64_t firings_plain = engine.status().firings;
    printf("gate     the recipe with %zu of its %zu rules gated: %llu firings (the flag was on in %d of %d frames); "
           "ungated %llu\n",
           gates, gated.rules.size(), (unsigned long long)firings_a, on_a, frames, (unsigned long long)firings_plain);
    printf("gate     played twice: %s (%llu and %llu firings)\n",
           hash_a == hash_b && firings_a == firings_b ? "the same state at the end" : "DIFFERENT states",
           (unsigned long long)firings_a, (unsigned long long)firings_b);
    bad += hash_a != hash_b || firings_a != firings_b;
    printf("gate     a frame took %.3f ms gated, %.3f ms ungated\n", ms_gated, ms_plain);

    // 4. Strength maps on the flag (#91): Erik's example. The lens rule's strength goes up 1 a
    // frame while the flag is on and down 0.5 while it isn't, from 0; it must follow the flag
    // frame for frame.
    auto erik_map = [] {
        StrengthMapEntry up, down;
        up.input.trigger = down.input.trigger = "Flag";
        down.input.not_held = true;
        up.change = MapChange::AddWhileHeld;
        up.value = 1;
        down.change = MapChange::SubtractWhileHeld;
        down.value = 0.5;
        return std::vector<StrengthMapEntry>{ up, down };
    };
    Rule lens_noise;
    lens_noise.name = "lens noise";
    lens_noise.range = { Target::PICTURE, 0, uint32_t(memory.size(Target::PICTURE) - 1) };
    lens_noise.op = { .type = OpType::Random, .min = 0, .max = 255 };
    lens_noise.when = { .type = TriggerType::EveryFrames, .every = 1 };
    lens_noise.count = 4;
    lens_noise.intensity = 0;
    lens_noise.strength_map = erik_map();
    lens.rules = { lens_noise };
    run(lens, true);
    double expect = 0, top = 0, sum = 0;
    int off_by = 0;
    for (size_t i = 0; i < flag_track.size() && i < strength_track.size(); i++)
    {
        expect = std::clamp(expect + (flag_track[i] ? 1.0 : -0.5), 0.0, 100.0);
        off_by += std::lround(strength_track[i]) != std::lround(expect);
        top = std::max(top, strength_track[i]);
        sum += strength_track[i];
    }
    printf("gate     a lens rule mapped to the flag (up 1 a frame while on, down 0.5 while off): %d of %zu frames off "
           "what the flag says; strength %.1f on average, %.0f at most, %.0f at the end: %s\n",
           off_by, strength_track.size(), strength_track.empty() ? 0.0 : sum / double(strength_track.size()), top,
           strength_track.empty() ? 0.0 : strength_track.back(), off_by == 0 && !strength_track.empty() ? "exact" : "MISMATCH");
    bad += off_by != 0 || strength_track.empty();
    clear_chips(memory);
    // The recipe with the same map on every rule, from 0, played twice.
    Recipe mapped = base;
    for (auto &r : mapped.rules)
        r.strength_map = erik_map(), r.intensity = 0;
    run(mapped, true);
    uint64_t mapped_a = engine.status().firings, mapped_hash_a = state_hash();
    auto track_a = strength_track;
    run(mapped, true);
    uint64_t mapped_b = engine.status().firings, mapped_hash_b = state_hash();
    bool same = mapped_hash_a == mapped_hash_b && mapped_a == mapped_b && track_a == strength_track;
    printf("gate     the recipe with that map on its %zu rules: %llu firings; played twice: %s\n", mapped.rules.size(),
           (unsigned long long)mapped_a, same ? "the same strengths and the same state at the end" : "DIFFERENT");
    bad += !same;
    printf("result   %s\n", bad ? "a gated or mapped rule did NOT follow its trigger" : "gated and mapped rules followed their trigger");
    return bad ? 1 : 0;
}

// The buttons of a play written down: a line is "<frames> [<button>+<button>...]" (names as in a
// recipe), "start" ends the way to the scene, # starts a comment. False if a line isn't that.
bool read_play(const char *path, std::vector<Pads> &lead, std::vector<Pads> &play)
{
    std::ifstream in(path);
    if (!in)
    {
        fprintf(stderr, "couldn't read %s\n", path);
        return false;
    }
    bool started = false;
    std::string line;
    for (int at = 1; std::getline(in, line); at++)
    {
        std::istringstream words(line.substr(0, line.find('#')));
        std::string first, buttons;
        if (!(words >> first))
            continue;
        if (first == "start")
        {
            started = true;
            continue;
        }
        words >> buttons;
        int n = atoi(first.c_str());
        Pads pads{};
        std::istringstream names(buttons);
        for (std::string name; std::getline(names, name, '+');)
        {
            uint16_t b = pad_button_from_name(name);
            if (!b)
                n = 0;
            pads[0] |= b;
        }
        if (n <= 0)
        {
            fprintf(stderr, "%s:%d: expected \"<frames> [<button>+...]\" or \"start\"\n", path, at);
            return false;
        }
        (started ? play : lead).insert((started ? play : lead).end(), size_t(n), pads);
    }
    return true;
}

// --triggers <triggers.json> <play.txt|-> [dir]: a recipe that waits for a game's own memory
// triggers, on the real game (memory triggers M5). The play file gets to the scene and plays it;
// what's left of `frames` is a pseudo-player's, and "-" is all pseudo-player.
//  1. Clean: what each trigger's place holds, for how long, and how often the trigger is true. With a
//     dir, a picture per value (five frames into it), to see what the value means.
//  2. The recipe with those triggers, and again with its maps taken off and each mapped rule held at
//     the strength it averaged: how far the picture is from clean while the first trigger is
//     true, while it isn't, how often it is clean again before the trigger comes back, and whether
//     the game itself played on the same. With a dir, each run as a sheet of pictures, one every
//     CORRUPT_SHOT_EVERY frames (default 30), eight a row.
int run_triggers(const Recipe &base, int frames, const char *triggers_path, const char *play_path, const char *dir)
{
    std::ifstream in(triggers_path);
    std::stringstream text;
    text << in.rdbuf();
    auto parsed = parse_triggers(text.str(), {});
    for (auto &e : parsed.errors)
        fprintf(stderr, "triggers: %s\n", e.c_str());
    if (parsed.triggers.empty() || !parsed.errors.empty())
        return 1;
    std::vector<Pads> lead, pads;
    if (std::string(play_path) != "-" && !read_play(play_path, lead, pads))
        return 1;
    if (std::string(play_path) == "-")
    {
        PseudoPlayer p(100);
        int n = getenv("CORRUPT_CLIP_LEAD") ? atoi(getenv("CORRUPT_CLIP_LEAD")) : 1800;
        for (int i = 0; i < n; i++)
        {
            p.menus = i < n / 2;
            lead.push_back(p.next());
        }
    }
    {
        PseudoPlayer p(4242);
        p.menus = false;
        while (int(pads.size()) < frames)
            pads.push_back(p.next());
    }
    for (auto &p : lead)
    {
        access.set_pads(p);
        headless::run_frames(1);
    }
    clear_chips(memory);
    auto start = headless::save_state();
    if (dir)
        std::filesystem::create_directories(dir);
    if (dir)
    {
        // The scene as a kept moment with its recipe and triggers, for snes9x-explore (UX-26).
        Moment kept;
        kept.name = std::string(Memory.ROMName) + " " + base.name;
        kept.recipe = write_recipe(base);
        kept.recipe_name = base.name;
        kept.triggers = triggers_of(base, parsed.triggers);
        kept.state = start;
        for (int i = 0; i < frames; i++)
            kept.frames.push_back({ pads[size_t(i)], {}, {} });
        std::ofstream(std::string(dir) + "/scene.s9xmoment", std::ios::binary) << encode_moment(kept);
    }
    size_t every = getenv("CORRUPT_SHOT_EVERY") ? size_t(std::max(1, atoi(getenv("CORRUPT_SHOT_EVERY")))) : 30;

    static MemoryTriggers triggers;
    static std::vector<std::map<std::string, uint32_t>> held; // each frame, where the engine reads them
    static std::vector<std::map<std::string, bool>> truth;
    static std::vector<std::vector<double>> strengths;
    triggers = parsed.triggers;
    auto hook = [] {
        std::map<std::string, uint32_t> h;
        std::map<std::string, bool> t;
        for (auto &[name, trigger] : triggers)
        {
            uint32_t v = 0;
            for (uint32_t o = trigger.where.first; o <= trigger.where.last; o++)
                v |= uint32_t(memory.read(trigger.where.target, o)) << (8 * (o - trigger.where.first));
            h[name] = v;
            t[name] = trigger_true(trigger, memory);
        }
        held.push_back(h);
        truth.push_back(t);
        engine.on_frame(rom);
        std::vector<double> s;
        for (auto &r : engine.recipe().rules)
            s.push_back(r.intensity * 100);
        strengths.push_back(s);
        access.note_frame_start();
    };
    struct Run
    {
        std::vector<Picture> pictures;
        std::vector<std::map<std::string, bool>> truth;
        std::vector<std::map<std::string, uint32_t>> held;
        std::vector<std::vector<double>> strengths;
        uint64_t game = 0;
    };
    auto run = [&](const Recipe *recipe) {
        headless::load_state(start);
        clear_chips(memory);
        rom.game_loaded(SnesCoreAccess::locked_rom());
        engine.set_memory_triggers(triggers);
        engine.set_recipe(recipe ? *recipe : Recipe{});
        engine.set_active(recipe != nullptr);
        held.clear(), truth.clear(), strengths.clear();
        S9xCorruptFrameHook = hook;
        Run r;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            Picture pic;
            access.picture(pic, false);
            r.pictures.push_back(std::move(pic));
        }
        S9xCorruptFrameHook = nullptr;
        engine.set_active(false);
        r.truth = truth, r.held = held, r.strengths = strengths;
        clear_chips(memory);
        // Its work RAM: what it plays with. Video memory a rule changed isn't the game going another way.
        r.game = 0xcbf29ce484222325ULL;
        for (uint32_t o = 0; o < memory.size(Target::WRAM); o++)
            r.game = (r.game ^ memory.read(Target::WRAM, o)) * 0x100000001b3ULL;
        return r;
    };

    Run clean = run(nullptr);
    size_t n = std::min(clean.truth.size(), size_t(frames));
    printf("triggers %zu frames after a lead of %zu\n", n, lead.size());
    for (auto &[name, trigger] : triggers)
    {
        size_t on = 0, spells = 0, spell = 0, longest = 0;
        struct Seen
        {
            size_t frames = 0, spells = 0, first = 0;
            bool shot = false;
        };
        std::map<uint32_t, Seen> values;
        for (size_t i = 0, since = 0; i < n; i++)
        {
            bool t = clean.truth[i][name];
            on += t;
            spells += t && (!i || !clean.truth[i - 1][name]);
            spell = t ? spell + 1 : 0;
            longest = std::max(longest, spell);
            uint32_t v = clean.held[i][name];
            auto &seen = values[v];
            if (!seen.frames++)
                seen.first = i;
            bool fresh = !i || clean.held[i - 1][name] != v;
            seen.spells += fresh;
            since = fresh ? 0 : since + 1;
            if (dir && since == 5 && !seen.shot)
            {
                char file[64];
                snprintf(file, sizeof file, "/value-%02X-frame-%zu.png", v, i);
                headless::write_png(dir + std::string(file), clean.pictures[i]);
                seen.shot = true;
            }
        }
        printf("  %s (%s): true in %zu of %zu frames (%.0f%%), %zu times, %.0f frames each, %zu at most\n", name.c_str(),
               describe_memory_trigger(trigger).c_str(), on, n, 100.0 * double(on) / double(n), spells,
               spells ? double(on) / double(spells) : 0.0, longest);
        for (auto &[v, seen] : values)
            printf("    holds %02X in %zu frames, %zu times, first in frame %zu\n", v, seen.frames, seen.spells, seen.first);
    }
    if (base.rules.empty())
        return 0;

    const std::string first = triggers.begin()->first;
    auto tell = [&](const char *what, const Run &r) {
        double sum[2] = { 0, 0 };
        size_t count[2] = { 0, 0 }, clean_frames = 0, gaps = 0, healed = 0, wait = 0, waited = 0;
        bool this_gap = false;
        for (size_t i = 0; i < n && i < r.truth.size(); i++)
        {
            double off = differing_share(clean.pictures[i], r.pictures[i]);
            bool t = r.truth[i].at(first), was = i && r.truth[i - 1].at(first);
            sum[t] += off, count[t]++;
            clean_frames += off < 0.005;
            if (!t && was)
                gaps++, this_gap = true, wait = 0;
            if (!t && this_gap)
            {
                if (off < 0.005)
                    healed++, waited += wait, this_gap = false;
                wait++;
            }
            if (t)
                this_gap = false;
        }
        double strength = 0, top = 0;
        for (auto &s : r.strengths)
            if (!s.empty())
                strength += s[0] / double(r.strengths.size()), top = std::max(top, s[0]);
        printf("  %-9s the picture is %.1f%% off while %s, %.1f%% while not; clean in %.0f%% of frames; clean again in %zu "
               "of %zu gaps, after %.0f frames; strength %.1f on average, %.0f at most; the game %s\n",
               what, count[1] ? 100 * sum[1] / double(count[1]) : 0.0, first.c_str(),
               count[0] ? 100 * sum[0] / double(count[0]) : 0.0, 100.0 * double(clean_frames) / double(n), healed, gaps,
               healed ? double(waited) / double(healed) : 0.0, strength, top,
               r.game == clean.game ? "played on the same" : "went another way");
    };
    Run mapped = run(&base);
    tell("mapped", mapped);
    Recipe steady = base;
    for (size_t i = 0; i < steady.rules.size(); i++)
        if (!steady.rules[i].strength_map.empty())
        {
            double sum = 0;
            for (auto &s : mapped.strengths)
                sum += i < s.size() ? s[i] : 0;
            steady.rules[i].intensity = sum / 100 / double(std::max<size_t>(1, mapped.strengths.size()));
            steady.rules[i].strength_map.clear();
        }
    Run plain = run(&steady);
    tell("unmapped", plain);
    Run again = run(&base);
    printf("  played twice: %s\n", again.strengths == mapped.strengths && again.game == mapped.game &&
                                           again.pictures.back().rgb == mapped.pictures.back().rgb
                                       ? "the same strengths, picture and end state"
                                       : "DIFFERENT");
    if (dir)
        for (auto &[name, r] : { std::pair{ "clean", &clean }, std::pair{ "mapped", &mapped }, std::pair{ "unmapped", &plain } })
        {
            std::vector<Picture> shots;
            for (size_t i = 0; i < n; i += every)
                shots.push_back(r->pictures[i]);
            headless::write_png(std::string(dir) + "/" + name + ".png", headless::grid_of(shots, 8));
        }
    engine.set_memory_triggers({});
    return 0;
}

// 32 kHz stereo, as headless::take_sound() gives it.
void write_wav(const std::filesystem::path &path, const std::vector<int16_t> &samples)
{
    std::ofstream f(path, std::ios::binary);
    auto put = [&](uint32_t v, int bytes) {
        for (int i = 0; i < bytes; i++)
            f.put(char(v >> (8 * i)));
    };
    uint32_t data = uint32_t(samples.size() * 2);
    f << "RIFF", put(36 + data, 4), f << "WAVEfmt ", put(16, 4), put(1, 2), put(2, 2), put(32040, 4), put(32040 * 4, 4);
    put(4, 2), put(16, 2), f << "data", put(data, 4);
    for (auto v : samples)
        put(uint16_t(v), 2);
}

// --notes: the notes a game starts (#99), over `frames` frames after --clip's lead: how many a
// second, from which voices and instruments, how far apart. The same frames again must give the
// same notes, and a recipe with a rule on one must fire in the same frames.
int run_notes(const Recipe &recipe, int frames)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < lead / 2;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
    }
    auto start = headless::save_state();
    auto play = [&](const std::function<void()> &after) {
        headless::load_state(start);
        take_notes(); // the ones from before
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(p.next());
            headless::run_frames(1);
            after();
        }
    };
    using Notes = std::vector<std::vector<Note>>;
    Notes first, again;
    play([&] { first.push_back(take_notes()); });
    play([&] { again.push_back(take_notes()); });
    int total = 0, with = 0;
    std::map<int, int> voices, instruments;
    std::vector<int> gaps;
    int last = -1;
    for (int f = 0; f < frames; f++)
    {
        auto &now = first[size_t(f)];
        total += int(now.size());
        for (auto &n : now)
            voices[n.voice + 1]++, instruments[n.instrument]++;
        if (now.empty())
            continue;
        with++;
        if (last >= 0)
            gaps.push_back(f - last);
        last = f;
    }
    std::sort(gaps.begin(), gaps.end());
    double seconds = frames / 60.0;
    printf("notes    %.1f a second (%.1f frames a second with one), %d frames between them (median); the same again: %s\n",
           total / seconds, with / seconds, gaps.empty() ? 0 : gaps[gaps.size() / 2], first == again ? "yes" : "NO");
    auto most = [&](const char *what, const std::map<int, int> &counts) {
        std::vector<std::pair<int, int>> by;
        for (auto [k, n] : counts)
            by.push_back({ n, k });
        std::sort(by.rbegin(), by.rend());
        printf("  %-11s", what);
        for (size_t i = 0; i < by.size() && i < 8; i++)
            printf(" %d (%.1f/s)", by[i].second, by[i].first / seconds);
        printf("\n");
    };
    most("voices", voices);
    most("instruments", instruments);
    if (recipe.rules.empty())
        return first == again ? 0 : 1;
    std::vector<uint64_t> fired[2], pictures[2];
    for (int run = 0; run < 2; run++)
    {
        headless::load_state(start);
        engine.set_recipe(recipe);
        start_run();
        S9xCorruptFrameHook = &frame_hook;
        play([&] {
            Picture pic;
            access.picture(pic, false);
            fired[run].push_back(engine.status().firings);
            pictures[run].push_back(picture_hash(pic));
        });
        S9xCorruptFrameHook = nullptr;
        rom.restore_clean();
    }
    printf("recipe   %llu firings (%.1f a second); a second run: the same frames %s, the same pictures %s\n",
           (unsigned long long)fired[0].back(), double(fired[0].back()) / seconds, fired[0] == fired[1] ? "yes" : "NO",
           pictures[0] == pictures[1] ? "yes" : "NO");
    return first == again && fired[0] == fired[1] && pictures[0] == pictures[1] ? 0 : 1;
}

// --sound [seeds=3] [dir]: the sound chip's settings (#93) on a real game, as --picture does
// it: the pseudo-player's lead, then the same buttons clean, with a second chip whose settings
// change nothing (its samples must be the game's own, one by one), and once per seed with every
// setting re-rolled each frame (the game's state must never differ). Prints what a frame costs
// with and without the second chip. With a dir, plays one setting (or a few) at a time and
// writes what is heard as <dir>/<name>.wav, with clean.wav, and how far each is from clean.
int run_sound(int frames, int seeds, const char *dir)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < lead / 2 || env("CORRUPT_PICTURE_MENUS", 0) != 0;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
    }
    clear_chips(memory);
    headless::hear(true);
    headless::run_frames(2);
    auto start = headless::save_state();
    std::vector<Pads> pads;
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
            pads.push_back(p.next());
    }
    auto game_hash = [] {
        auto state = headless::save_state();
        uint64_t h = 0xcbf29ce484222325ULL;
        for (size_t i = 0; i + chips_in_state() < state.size(); i++)
            h = (h ^ state[i]) * 0x100000001b3ULL;
        return h;
    };
    struct Heard
    {
        std::vector<int16_t> samples;
        std::vector<uint64_t> game;
        double ms = 0;
    };
    // From the start with these buttons; `each` sets the settings for a frame.
    auto play = [&](const std::function<void(int)> &each, bool hash) {
        headless::load_state(start);
        headless::run_frames(2); // the last play's second chip fades out
        headless::load_state(start);
        headless::take_sound();
        Heard h;
        for (int i = 0; i < frames; i++)
        {
            each(i);
            access.set_pads(pads[size_t(i)]);
            auto t0 = std::chrono::steady_clock::now();
            headless::run_frames(1);
            h.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
            if (hash)
                h.game.push_back(game_hash());
        }
        h.samples = headless::take_sound();
        return h;
    };
    auto rms = [](const std::vector<int16_t> &s) {
        double sum = 0;
        for (auto v : s)
            sum += double(v) * v;
        return s.empty() ? 0.0 : std::sqrt(sum / double(s.size()));
    };
    auto set = [](std::vector<std::pair<int, int>> to) {
        return [to = std::move(to)](int i) {
            if (i == 0)
                for (auto [at, v] : to)
                    memory.write(Target::SOUND, uint32_t(at), uint8_t(v));
        };
    };
    auto clean = play([](int) {}, true);
    printf("sound    %d frames from %d of pseudo-play; %zu samples, loudness %.0f, %zu instruments loaded; %.3f ms a frame\n",
           frames, lead, clean.samples.size() / 2, rms(clean.samples), size_t(instruments_loaded()), clean.ms);
    int bad = 0;
    {
        auto same = play(set({ { sound::BentByNeighbour, 1 } }), true); // voice 1 has none before it: nothing changes
        size_t off = 0, n = std::min(same.samples.size(), clean.samples.size());
        int furthest = 0;
        for (size_t i = 0; i < n; i++)
            if (int d = std::abs(same.samples[i] - clean.samples[i]))
                off++, furthest = std::max(furthest, d);
        bool ok = same.game == clean.game && same.samples.size() == clean.samples.size();
        printf("sound    a second chip that changes nothing: %zu of %zu samples differ (by %d at most), the game %s; %.3f ms a "
               "frame\n",
               off, n, furthest, ok ? "is the same" : "DIFFERS", same.ms);
        bad += !ok;
    }
    for (int seed = 1; seed <= seeds; seed++)
    {
        Rng rng(uint64_t(seed) * 7919);
        auto with = play(
            [&](int i) {
                for (uint32_t b = 0; b < kSoundBytes; b++)
                    memory.write(Target::SOUND, b, rng.chance(i % 3 ? 0.3 : 1.0) ? uint8_t(rng.range(0, 255)) : 0);
            },
            true);
        int differ = 0;
        for (int i = 0; i < frames; i++)
            differ += with.game[size_t(i)] != clean.game[size_t(i)];
        printf("  seed %d  game differs in %d of %d frames; loudness %.0f; %.3f ms a frame\n", seed, differ, frames, rms(with.samples),
               with.ms);
        bad += differ != 0;
    }
    if (dir)
    {
        namespace fs = std::filesystem;
        fs::create_directories(dir);
        auto wav = [&](const std::string &name, const std::vector<int16_t> &samples) {
            write_wav(fs::path(dir) / (name + ".wav"), samples);
        };
        wav("clean", clean.samples);
        struct Take
        {
            const char *name;
            std::vector<std::pair<int, int>> to;
        };
        const Take takes[] = {
            { "pitch-down", { { sound::Pitch, 256 - 24 } } },
            { "pitch-up", { { sound::Pitch, 40 } } },
            { "out-of-tune", { { sound::OutOfTune, 12 } } },
            { "wobble", { { sound::WobbleAmount, 14 } } },
            { "muffled", { { sound::Muffled, 160 } } },
            { "thin", { { sound::Thin, 170 } } },
            { "coarse-steps", { { sound::CoarseSteps, 10 } } },
            { "coarse-speed", { { sound::CoarseSpeed, 10 } } },
            { "robot", { { sound::Robot, 24 } } },
            { "stutter", { { sound::Stutter, 30 } } },
            { "backwards", { { sound::Backwards, 60 } } },
            { "other-instruments", { { 21, 1 }, { 22, 1 }, { 23, 1 }, { 24, 1 }, { 25, 1 }, { 26, 1 }, { 27, 1 }, { 28, 1 } } },
            { "voice-1-only", { { sound::Silenced, 254 } } },
            { "as-noise", { { sound::AsNoise, 85 }, { sound::NoisePitch, 28 } } },
            { "bent-by-neighbours", { { sound::BentByNeighbour, 254 } } },
            { "never-let-go", { { sound::NeverLetGo, 255 } } },
            { "slow-start", { { sound::SlowStart, 8 } } },
            { "plucked", { { sound::DieAway, 26 } } },
            { "echo", { { sound::EchoLoudness, 100 }, { sound::EchoTime, 12 }, { sound::EchoComesBack, 90 } } },
        };
        for (auto &t : takes)
        {
            auto h = play(set(t.to), false);
            double off = 0;
            for (size_t i = 0; i < std::min(h.samples.size(), clean.samples.size()); i++)
                off += std::pow(double(h.samples[i]) - clean.samples[i], 2);
            off = std::sqrt(off / double(std::max<size_t>(1, clean.samples.size())));
            printf("  %-20s loudness %5.0f, away from clean by %5.0f\n", t.name, rms(h.samples), off);
            wav(t.name, h.samples);
        }
    }
    clear_chips(memory);
    printf("result   %s\n", bad ? "the game DID notice" : "the game never noticed");
    return bad ? 1 : 0;
}

// --picture [seeds=3] [dir]: the picture lens (#88) on a real game. The pseudo-player plays
// CORRUPT_CLIP_LEAD frames (default 1800, menus in the first half), then the same buttons for
// `frames` frames clean and once per seed with every lens setting re-rolled each frame (two
// frames in three sparsely, the third all of them). Prints in how many frames the game's
// state (the save state without the lens it carries) differed from clean, which must be
// none, and in how many the picture did. With a dir, also plays each of a list of single
// settings and writes the last frame of each as <dir>/<name>.png, with clean.png.
int run_picture(int frames, int seeds, const char *dir)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            // CORRUPT_PICTURE_MENUS=1: menu buttons all the way (through an intro's text);
            // CORRUPT_PICTURE_SCAN=N: the mode every N frames, to find a mode 7 scene.
            p.menus = i < lead / 2 || env("CORRUPT_PICTURE_MENUS", 0) != 0;
            access.set_pads(p.next());
            headless::run_frames(1);
            if (env("CORRUPT_PICTURE_SCAN", 0) != 0 && i % int(env("CORRUPT_PICTURE_SCAN", 0)) == 0)
                printf("  frame %d: mode %d\n", i + 1, SnesCoreAccess::video_layout().mode);
        }
    }
    clear_chips(memory);
    auto start = headless::save_state();
    std::vector<Pads> pads;
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
            pads.push_back(p.next());
    }
    auto game_hash = [] {
        auto state = headless::save_state();
        std::fill(state.end() - std::ptrdiff_t(chips_in_state()), state.end(), uint8_t(0)); // not the lens itself
        uint64_t h = 0xcbf29ce484222325ULL;
        for (uint8_t b : state)
            h = (h ^ b) * 0x100000001b3ULL;
        return h;
    };
    std::vector<uint64_t> clean_game, clean_picture;
    for (int i = 0; i < frames; i++)
    {
        access.set_pads(pads[size_t(i)]);
        headless::run_frames(1);
        clean_game.push_back(game_hash());
        clean_picture.push_back(headless::frame_hash());
    }
    printf("picture  %d frames from %d of pseudo-play, mode %d\n", frames, lead, SnesCoreAccess::video_layout().mode);
    int worst = 0;
    for (int seed = 1; seed <= seeds; seed++)
    {
        headless::load_state(start);
        Rng rng(uint64_t(seed) * 7919);
        int differ = 0, changed = 0;
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < frames; i++)
        {
            for (uint32_t b = 0; b < kPictureBytes; b++)
                memory.write(Target::PICTURE, b, rng.chance(i % 3 ? 0.3 : 1.0) ? uint8_t(rng.range(0, 255)) : 0);
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            differ += game_hash() != clean_game[size_t(i)];
            changed += headless::frame_hash() != clean_picture[size_t(i)];
        }
        double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("  seed %d  game differs in %d of %d frames; picture changed in %d; %.2f ms a frame\n", seed, differ, frames,
               changed, ms / frames);
        worst = std::max(worst, differ);
    }
    clear_chips(memory);
    if (dir)
    {
        namespace fs = std::filesystem;
        fs::create_directories(dir);
        struct Shot
        {
            const char *name;
            std::vector<std::pair<int, int>> set;
        };
        namespace pc = corrupt::picture;
        const std::vector<Shot> shots = {
            { "clean", {} },
            { "shift", { { pc::ShiftX, 96 }, { pc::ShiftY, 60 } } },
            { "slabs", { { pc::SlabAmount, 48 }, { pc::SlabHeight, 20 } } },
            { "lean", { { pc::Lean, 20 } } },
            { "wave", { { pc::WaveAmount, 14 }, { pc::WaveLength, 48 } } },
            { "wave-tall", { { pc::WaveTall, 10 }, { pc::WaveLength, 64 } } },
            { "upside-down", { { pc::UpsideDown, 1 } } },
            { "stretch", { { pc::Stretch, 256 - 28 } } },
            { "squeeze", { { pc::Stretch, 60 } } },
            { "mode-0", { { pc::Mode, 1 } } },
            { "mode-2", { { pc::Mode, 3 } } },
            { "mode-3", { { pc::Mode, 4 } } },
            { "mode-5", { { pc::Mode, 6 } } },
            { "mode-7", { { pc::Mode, 8 } } },
            { "mode-7-turned", { { pc::Mode, 8 }, { pc::M7Turn, 24 }, { pc::M7Zoom, 256 - 20 } } },
            { "layers-flipped", { { pc::MainLayers, 0x0F } } },
            { "colour-math", { { pc::ColourMath, 0xBF } } },
            { "mosaic", { { pc::Mosaic, 5 } } },
            { "layer1-draws-2", { { pc::Bg1Source, 2 } } },
            { "layers-swapped", { { pc::Bg1Source, 2 }, { pc::Bg2Source, 1 } } },
            { "tiles-from", { { pc::Bg1Tiles, 1 }, { pc::Bg2Tiles, 2 } } },
            { "map-from", { { pc::Bg1Map, 3 } } },
            { "tile-size", { { pc::TileSize, 3 } } },
            { "sprite-sizes", { { pc::SpriteSize, 6 } } },
            { "sprite-tiles", { { pc::SpriteTiles, 1 } } },
            { "sprites-shift", { { pc::SpritesX, 80 }, { pc::SpritesY, 40 } } },
            { "m7-zoom-in", { { pc::M7Zoom, 60 } } },
            { "m7-zoom-out", { { pc::M7Zoom, 256 - 60 } } },
            { "m7-turn", { { pc::M7Turn, 32 } } },
            { "m7-turn-half", { { pc::M7Turn, 128 } } },
            { "m7-lean", { { pc::M7Lean, 60 } } },
            { "m7-mirror", { { pc::M7Mirror, 1 } } },
            { "m7-upside-down", { { pc::M7Mirror, 2 } } },
            { "m7-all", { { pc::M7Zoom, 256 - 40 }, { pc::M7Turn, 20 }, { pc::M7Lean, 30 } } },
            { "mirror", { { pc::Mirror, 1 } } },
            { "layer1-shift", { { pc::Bg1X, 96 }, { pc::Bg1Y, 60 } } },
        };
        for (auto &shot : shots)
        {
            headless::load_state(start);
            for (auto [at, v] : shot.set)
                memory.write(Target::PICTURE, uint32_t(at), uint8_t(v));
            for (int i = 0; i < frames; i++)
            {
                access.set_pads(pads[size_t(i)]);
                headless::run_frames(1);
            }
            Picture pic;
            access.picture(pic, false);
            headless::write_png(std::string(dir) + "/" + shot.name + ".png", pic);
            clear_chips(memory);
        }
        printf("  %zu pictures in %s\n", shots.size(), dir);
    }
    return worst ? 1 : 0;
}

// --clip <dir> [seeds=3]: pictures for the documentation page (docs/site, #87). Plays the game
// with the pseudo-player for CORRUPT_CLIP_LEAD frames (default 1800; Start and Select only in
// the first CORRUPT_CLIP_MENUS share of it, default 0.5, so a title screen is passed and the
// game isn't paused after), learning the code map, then saves a state and plays from it with
// the same buttons each time: once clean, then once per seed with the recipe
// (unguarded) into <dir>/s<seed>, with the clean frames of the same window in <dir>/clean-s<seed>.
// The window is `frames` long and starts a second before the first visible difference, but
// not before CORRUPT_CLIP_SKIP frames (default 0); one PNG a frame. A classic ROM
// recipe boots the corrupted ROM, so for it every run (clean too) powers on and plays the
// lead again. lead.png is the scene's first frame. Prints how far each seed is from clean and
// whether it still moves at the end, so a lively one can be picked. CORRUPT_CLIP_ONLY=<n> plays
// only seed n. CORRUPT_CLIP_SOUND=1 writes what is heard beside each folder, as a .wav.
// CORRUPT_CLIP_BUTTONS=1 also lists the work RAM bits that follow a button of the clean run, for a
// memory trigger; CORRUPT_CLIP_TRIGGERS=<triggers.json> gives the recipe its triggers.
int run_clip(const Recipe &recipe, int frames, const std::string &dir, int seeds)
{
    namespace fs = std::filesystem;
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800));
    int menus = int(lead * env("CORRUPT_CLIP_MENUS", 0.5));
    int skip = int(env("CORRUPT_CLIP_SKIP", 0));
    bool boots = classic(recipe);
    auto play_lead = [&] {
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < menus;
            access.set_pads(p.next());
            headless::run_frames(1);
        }
    };
    auto power_on = headless::save_state(); // after the warmup, before any lead
    CodeMap map(Memory.CalculatedSize);
    JumpLog jumps;
    CallKeeper calls;
    ScriptLog scripts; // and the clean window below: script ops change what's about to run (#44)
    StateLog states;   // the same, for state jumps (#33)
    std::span<const uint8_t> clean_rom(rom.clean().data(), rom.clean().size());
    {
        RomTracer tracer;
        bool tracing = tracer.start(map, &jumps, &calls.mine());
        if (tracing)
        {
            tracer.note_scripts(&scripts, clean_rom);
            tracer.note_states(&states, clean_rom);
            S9xCorruptFrameHook = [] { access.note_frame_start(); };
        }
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < menus;
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        if (tracing)
            tracer.stop();
    }
    // What the code-aimed, pointer-swap and function rules aim at, as in the app.
    std::vector<uint8_t> aim_flags = map.flags();
    for (auto &f : aim_flags)
        f &= codeflag::All;
    auto tables = find_jump_tables(jumps, clean_rom, map.flags(), SnesCoreAccess::rom_offsets()).tables;
    auto functions = calls.functions();
    auto bodies = function_bodies(clean_rom, map.flags(), functions, SnesCoreAccess::rom_addresses());
    std::vector<InPlay> busy;
    for (auto &f : busiest(functions, Engine::kBusiestFunctions))
        busy.push_back({ f.entry, false });
    auto busy_mask = guard_mask(busy, bodies, nullptr);
    engine.set_code_flags([&] { return std::span<const uint8_t>(aim_flags); });
    engine.set_jump_tables([&] { return tables; });
    engine.set_functions([&] { return functions; });
    engine.set_busy_code([&] { return busy_mask; });
    auto start = headless::save_state();
    if (picks_showing(recipe)) // from here, as in the app when it starts here
        engine.set_showing([entries = showing_here(access, functions)] { return entries; });
    fs::create_directories(dir);
    {
        Picture first;
        access.picture(first, false);
        headless::write_png(dir + "/lead.png", first);
    }
    // Each run plays skip + 2 x frames and keeps every picture; what's written is the `frames`
    // window starting a second before the first visible difference from clean (never before
    // `skip`), so a clip shows the game going wrong rather than seconds of nothing yet.
    const int total = skip + 2 * frames;
    std::vector<Pads> pads;
    {
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < total; i++)
            pads.push_back(p.next());
    }
    const bool sound = env("CORRUPT_CLIP_SOUND", 0) != 0;
    // Which work RAM bit is a button? One that followed it through the clean run, at most three frames late, all but 2% of it.
    const bool buttons = env("CORRUPT_CLIP_BUTTONS", 0) != 0;
    std::vector<std::vector<uint8_t>> ram;
    using Sounds = std::vector<std::vector<int16_t>>; // one per frame
    auto play = [&](std::vector<Picture> &got, Sounds &heard) {
        if (boots)
            play_lead();
        headless::hear(sound);
        for (int i = 0; i < total; i++)
        {
            access.set_pads(pads[size_t(i)]);
            headless::run_frames(1);
            if (buttons && ram.size() < size_t(total))
                ram.emplace_back(Memory.RAM, Memory.RAM + 0x2000);
            Picture pic;
            access.picture(pic, false);
            got.push_back(std::move(pic));
            if (sound)
                heard.push_back(headless::take_sound());
        }
        headless::hear(false);
    };
    auto write = [&](const std::string &sub, const std::vector<Picture> &got, const Sounds &heard, int from) {
        fs::create_directories(dir + "/" + sub);
        std::vector<int16_t> samples;
        for (int i = from; i < from + frames && sound; i++)
            samples.insert(samples.end(), heard[size_t(i)].begin(), heard[size_t(i)].end());
        if (sound)
            write_wav(dir + "/" + sub + ".wav", samples);
        for (int i = 0; i < frames; i++)
        {
            char name[32];
            snprintf(name, sizeof name, "/%04d.png", i);
            headless::write_png(dir + "/" + sub + name, got[size_t(from + i)]);
        }
    };
    std::vector<Picture> clean;
    Sounds clean_heard;
    if (boots)
    {
        headless::load_state(power_on);
        access.reset_console();
    }
    {
        CodeMap window(Memory.CalculatedSize);
        RomTracer tracer;
        bool tracing = tracer.start(window);
        if (tracing)
        {
            tracer.note_scripts(&scripts, clean_rom);
            tracer.note_states(&states, clean_rom);
        }
        play(clean, clean_heard);
        S9xCorruptFrameHook = nullptr;
    }
    static const char *const names[] = { "", "", "", "", "R", "L", "X", "A", "Right", "Left", "Down", "Up", "Start", "Select", "Y", "B" };
    for (int b = 4; b < 16 && buttons; b++)
        for (uint32_t at = 0; at < 0x2000; at++)
            for (int bit = 0; bit < 8; bit++)
            {
                size_t wrong = 0, down = 0;
                for (size_t i = 3; i < ram.size() && wrong * 50 <= ram.size(); i++)
                {
                    bool now = pads[i][0] >> b & 1, is = ram[i][at] >> bit & 1;
                    down += now;
                    wrong += is != now && is != (pads[i - 1][0] >> b & 1) && is != (pads[i - 2][0] >> b & 1) && is != (pads[i - 3][0] >> b & 1);
                }
                if (wrong * 50 <= ram.size() && down > 20 && down + 20 < ram.size())
                    printf("%-6s is $7E%04X bit %d (mask 0x%02X)\n", names[b], at, bit, 1 << bit);
            }
    if (const char *path = getenv("CORRUPT_CLIP_TRIGGERS")) // memory triggers the recipe follows (#90, #110)
    {
        std::ifstream in(path);
        std::stringstream text;
        text << in.rdbuf();
        auto parsed = parse_triggers(text.str(), {});
        for (auto &e : parsed.errors)
            fprintf(stderr, "triggers: %s\n", e.c_str());
        engine.set_memory_triggers(parsed.triggers);
    }
    auto variables = find_state_variables(states);
    engine.set_state_variables([&] { return variables; }, &RomTracer::state_in_play);
    std::vector<ScriptEngine> engines = find_script_engines(scripts);
    engine.set_script_engines([&] { return engines; });
    printf("clip     %d frames from %d of pseudo-play%s; %zu code bytes, %zu jump tables, %zu functions, %zu script "
           "engines known\n",
           frames, lead, boots ? ", played again after the power cycle" : "", map.coverage().code, tables.size(),
           functions.size(), engines.size());
    int only = int(env("CORRUPT_CLIP_ONLY", 0)); // just that seed (the site's build)
    for (int seed = only ? only : 1; seed <= (only ? only : seeds); seed++)
    {
        headless::load_state(boots ? power_on : start);
        rom.restore_clean();
        Recipe r = recipe;
        r.seed = recipe.seed + uint64_t(seed) - 1;
        engine.set_recipe(r);
        CodeMap unused(Memory.CalculatedSize);
        StateLog unlearned;
        RomTracer tracer; // so a state jump picks what the game is using now, as in the app
        if (tracer.start(unused))
            tracer.note_states(&unlearned, clean_rom);
        start_run();
        S9xCorruptFrameHook = &frame_hook;
        std::vector<Picture> got;
        Sounds heard;
        take_notes(); // the last run's
        play(got, heard);
        S9xCorruptFrameHook = nullptr;
        int first = -1;
        for (int i = 0; i < total && first < 0; i++)
            if (differing_share(clean[size_t(i)], got[size_t(i)]) > 0.02)
                first = i;
        int from = std::clamp(first < 0 ? skip : first - 60, skip, total - frames);
        write("s" + std::to_string(seed), got, heard, from);
        write("clean-s" + std::to_string(seed), clean, clean_heard, from);
        double apart = 0;
        for (int i = from; i < from + frames; i++)
            apart += differing_share(clean[size_t(i)], got[size_t(i)]);
        int moving = 0; // frames in the window's last 2 s that differ from the one before
        for (int i = std::max(from + 1, from + frames - 120); i < from + frames; i++)
            moving += picture_hash(got[size_t(i)]) != picture_hash(got[size_t(i - 1)]);
        if (getenv("CORRUPT_CLIP_DEBUG"))
            printf("  aimed %zu, events %zu\n", engine.aimed_count(0), engine.event_log().size());
        printf("seed %-3d %4.0f%% of the picture apart from clean on average; %3d of the last 120 frames move; %llu firings; "
               "first visible at %.1f s, clip from %.1f s\n",
               seed, 100 * apart / double(frames), moving, (unsigned long long)engine.status().firings,
               first < 0 ? -1.0 : first / 60.0, from / 60.0);
    }
    rom.restore_clean();
    engine.set_code_flags({});
    engine.set_jump_tables({});
    engine.set_functions({});
    engine.set_busy_code({});
    engine.set_script_engines({});
    engine.set_state_variables({}, {});
    return 0;
}

// --repeat [count=24] [dir]: running one function twice (#97), from the moment and with the buttons
// of --clip, so a recipe written into `dir` (one per function that did something) can be filmed
// with it. Of the 64 busiest functions, `count` that run in the scene and can be repeated each get
// three runs of `frames` frames, unguarded: twice, the same function off (#34), and clean once for all.
// Says why the others can't be repeated.
int run_repeat(int frames, int count, const char *dir)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800)), menus = int(lead * env("CORRUPT_CLIP_MENUS", 0.5));
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    {
        RomTracer tracer;
        if (!tracer.start(map, nullptr, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < menus;
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    auto start = headless::save_state();
    std::vector<Pads> pads;
    PseudoPlayer p(4242);
    p.menus = false;
    for (int i = 0; i < frames; i++)
        pads.push_back(p.next());

    struct Run
    {
        bool moving = false;
        std::vector<Picture> pictures; // every tenth
        std::vector<uint8_t> code;
    };
    auto play = [&](CallKeeper *learn, const std::function<void(int)> &each_frame = {}) {
        Run r;
        CodeMap seen(Memory.CalculatedSize);
        RomTracer tracer;
        tracer.start(seen, nullptr, learn ? &learn->mine() : nullptr);
        uint32_t reboots = access.sample().reboots;
        uint64_t picture = 0;
        int moving_late = 0;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(pads[size_t(i)]);
            if (each_frame)
                each_frame(i);
            headless::run_frames(1);
            if (learn)
                learn->end_frame();
            auto signals = access.sample();
            if (signals.picture_valid)
            {
                moving_late += i >= frames - 300 && signals.picture_hash != picture;
                picture = signals.picture_hash;
            }
            if (i % 10 == 9)
            {
                Picture pic;
                access.picture(pic, false);
                r.pictures.push_back(std::move(pic));
            }
        }
        tracer.stop();
        auto end = access.sample();
        r.moving = !end.cpu_halted && !end.emulation_stopped && end.reboots == reboots && moving_late >= 3;
        r.code = seen.flags();
        return r;
    };
    CallKeeper scene;
    Run clean_run = play(&scene);
    auto functions = busiest(calls.functions(), 64);
    auto in_scene = scene.functions();
    auto where = SnesCoreAccess::rom_addresses();
    const auto &clean = rom.clean();
    std::map<std::string, int> refused;
    std::vector<std::pair<Function, Change>> can;
    int elsewhere = 0;
    for (auto &f : functions)
    {
        auto plan = plan_repeat(f, function_body(clean, map.flags(), f.entry, where), 2, clean, map.flags(), where, rom.locked_mask());
        if (!plan.change)
            refused[plan.why]++;
        else if (std::none_of(in_scene.begin(), in_scene.end(), [&](const Function &g) { return g.entry == f.entry; }))
            elsewhere++;
        else
            can.push_back({ f, *plan.change });
    }
    printf("repeat   %zu busiest functions: %zu can run twice and are in the scene, %d can but aren't in it; clean %s\n",
           functions.size(), can.size(), elsewhere, clean_run.moving ? "moving" : "STILL");
    for (auto &[why, n] : refused)
        printf("  %2d can't: %s\n", n, why.c_str());
    Rng rng(0x9E3779B97F4A7C15ULL);
    for (size_t i = can.size(); i > 1; i--)
        std::swap(can[i - 1], can[size_t(rng.range(0, int64_t(i) - 1))]);
    can.resize(std::min(can.size(), size_t(count)));
    struct Arm
    {
        const char *name;
        int moving = 0, visible = 0, acting = 0, good = 0;
    };
    // Dimmed (#105): off in some frames only, the ROM byte written as a timed switch does.
    constexpr int kArms = 5;
    Arm arms[kArms] = { { "twice" }, { "off" }, { "1in2" }, { "1in4" }, { "coin" } };
    int only_dimmed = 0;
    int only[2] = {};
    if (dir)
        std::filesystem::create_directories(dir);
    for (auto &[f, change] : can)
    {
        bool good[kArms];
        for (int a = 0; a < kArms; a++)
        {
            headless::load_state(start);
            rom.restore_clean();
            if (a == 0)
            {
                for (size_t i = 0; i < change.stub.size(); i++)
                    rom.write(Target::ROM, change.stub_at + uint32_t(i), change.stub[i]);
                for (size_t i = 0; i < change.value.size(); i++)
                    rom.write(Target::ROM, change.at + uint32_t(i), change.value[i]);
            }
            else if (a == 1)
                rom.write(Target::ROM, f.entry, return_byte(f.type));
            Rng coin(uint64_t(f.entry) * 0x9E3779B97F4A7C15ULL + 1);
            auto dim = [&](int i) {
                bool on = a == 2 ? i % 2 == 0 : a == 3 ? i % 4 == 0 : coin.range(0, 1) == 0;
                rom.write(Target::ROM, f.entry, on ? clean[f.entry] : return_byte(f.type));
            };
            Run r = a < 2 ? play(nullptr) : play(nullptr, dim);
            double apart = 0;
            for (size_t i = 0; i < r.pictures.size(); i++)
                apart += differing_share(clean_run.pictures[i], r.pictures[i]) / double(r.pictures.size());
            bool acts = false; // code the clean run never ran, the stub aside
            for (size_t o = 0; o < r.code.size() && !acts; o++)
                acts = (r.code[o] & codeflag::Opcode) && !(clean_run.code[o] & codeflag::Opcode) &&
                       !(o >= change.stub_at && o < change.stub_at + change.stub.size());
            bool visible = apart > kVisible;
            good[a] = r.moving && visible;
            arms[a].moving += r.moving;
            arms[a].visible += visible;
            arms[a].acting += acts;
            arms[a].good += good[a];
            if (getenv("CORRUPT_REPEAT_VERBOSE"))
                printf("  $%s %-5s %s, %4.1f%% apart%s\n", hex(where.cpu_address(f.entry).value_or(0)).c_str(), arms[a].name,
                       r.moving ? "moving" : "still ", 100 * apart, acts ? ", new code" : "");
            if (a == 0 && dir && good[a])
            {
                Recipe out;
                out.name = "twice " + hex(where.cpu_address(f.entry).value_or(0));
                out.changes = { change };
                std::ofstream(std::string(dir) + "/" + hex(where.cpu_address(f.entry).value_or(0)) + ".json") << write_recipe(out);
            }
        }
        only[0] += good[0] && !good[1];
        only[1] += good[1] && !good[0];
        only_dimmed += (good[2] || good[3] || good[4]) && !good[1];
    }
    rom.restore_clean();
    for (auto &a : arms)
        printf("%-6s of %zu: %2d moving, %2d visible, %2d ran new code, %2d MOVING AND VISIBLE\n", a.name, can.size(), a.moving,
               a.visible, a.acting, a.good);
    printf("paired only twice moves and shows %d, only off %d; dimmed and not off %d\n", only[0], only[1], only_dimmed);
    return 0;
}

// --why [seeds=6]: what did that (#98), measured. From --clip's moment, each seed plays the recipe for
// `frames` frames, unguarded, recording; then find_cause names the changes that made the end look as
// it does. Says how many changes there were, how many it blames, how far the end with only those is
// from the real one (of the effect), the playbacks and the time.
int run_why(const Recipe &recipe, int frames, int seeds)
{
    auto env = [](const char *name, double fallback) { return getenv(name) ? atof(getenv(name)) : fallback; };
    int lead = int(env("CORRUPT_CLIP_LEAD", 1800)), menus = int(lead * env("CORRUPT_CLIP_MENUS", 0.5));
    CodeMap map(Memory.CalculatedSize);
    CallKeeper calls;
    JumpLog jumps;
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    {
        RomTracer tracer;
        if (!tracer.start(map, &jumps, &calls.mine()))
            return 1;
        PseudoPlayer p(100);
        for (int i = 0; i < lead; i++)
        {
            p.menus = i < menus;
            access.set_pads(p.next());
            headless::run_frames(1);
            calls.end_frame();
        }
        tracer.stop();
    }
    std::vector<uint8_t> aim_flags = map.flags();
    for (auto &f : aim_flags)
        f &= codeflag::All;
    auto tables = find_jump_tables(jumps, clean, map.flags(), SnesCoreAccess::rom_offsets()).tables;
    auto functions = calls.functions();
    auto bodies = function_bodies(clean, map.flags(), functions, SnesCoreAccess::rom_addresses());
    std::vector<InPlay> busy;
    for (auto &f : busiest(functions, Engine::kBusiestFunctions))
        busy.push_back({ f.entry, false });
    auto busy_mask = guard_mask(busy, bodies, nullptr);
    engine.set_code_flags([&] { return std::span<const uint8_t>(aim_flags); });
    engine.set_jump_tables([&] { return tables; });
    engine.set_functions([&] { return functions; });
    engine.set_busy_code([&] { return busy_mask; });
    auto start = headless::save_state();
    recorder.set_config({ .keyframe_every = 1u << 30, .keyframes = 1, .lead = 0 });
    int nothing = 0, found = 0, few = 0;
    for (int seed = 1; seed <= seeds; seed++)
    {
        headless::load_state(start);
        rom.restore_clean();
        Recipe r = recipe;
        r.seed = recipe.seed + uint64_t(seed) - 1;
        recorder.reset();
        engine.set_recipe(r);
        start_run();
        S9xCorruptFrameHook = &frame_hook;
        PseudoPlayer p(4242);
        p.menus = false;
        for (int i = 0; i < frames; i++)
        {
            access.set_pads(p.next());
            recorder.before_frame(access, memory, clean, access.timeline());
            headless::run_frames(1);
        }
        engine.set_active(false);
        auto m = recorder.take();
        auto end = access.sample();
        if (!m)
            continue;
        if (const char *dir = getenv("CORRUPT_WHY_DIR")) // the moments, for snes9x-explore --why
        {
            std::filesystem::create_directories(dir);
            m->name = recipe.name + " " + std::to_string(seed);
            std::ofstream(std::string(dir) + "/" + std::to_string(seed) + ".s9xmoment", std::ios::binary) << encode_moment(*m);
            if (atoi(getenv("CORRUPT_WHY_ONLY_KEEP") ? getenv("CORRUPT_WHY_ONLY_KEEP") : "0"))
                continue;
        }
        CodeMap seen = map;
        RomTracer tracer;
        tracer.start(seen);
        CauseOptions o;
        o.flags = std::span<uint8_t>(seen.data(), seen.size());
        auto t0 = std::chrono::steady_clock::now();
        auto c = find_cause(*m, player, access, memory, clean, o);
        double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        tracer.stop();
        nothing += c.effect < o.nothing;
        found += c.effect >= o.nothing;
        few += c.effect >= o.nothing && c.cause.size() <= 3;
        printf("seed %-2d %s effect %5.1f%%; %zu changes, %zu used -> %zu%s, the end %4.1f%% away; %d playbacks, %.1f s", seed,
               end.cpu_halted || end.emulation_stopped ? "stopped," : "runs,   ", 100 * c.effect, c.units, c.used, c.cause.size(),
               c.finished ? "" : " (out of budget)", 100 * c.off, c.runs, took);
        for (size_t i = 0; i < c.cause.size() && i < 4; i++)
            printf(" %s+%s", target_name(c.cause[i].target), hex(c.cause[i].offset).c_str());
        printf("\n");
    }
    S9xCorruptFrameHook = nullptr;
    rom.restore_clean();
    printf("why      %d with something to explain, %d down to three changes or fewer; %d with nothing to see\n", found, few, nothing);
    engine.set_code_flags({});
    engine.set_jump_tables({});
    engine.set_functions({});
    engine.set_busy_code({});
    return 0;
}

// --film <moment.s9xmoment> <dir>: a kept moment's frames as PNGs, for the day pages' clips.
int run_film(const std::string &file, const std::string &dir)
{
    std::ifstream in(file, std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), why;
    auto m = decode_moment(bytes, why);
    if (!m)
    {
        fprintf(stderr, "couldn't read %s: %s\n", file.c_str(), why.c_str());
        return 1;
    }
    std::filesystem::create_directories(dir);
    S9xCorruptFrameHook = &frame_hook;
    if (!player.start(*m, access, memory, std::span<const uint8_t>(rom.clean().data(), rom.clean().size())))
        return 1;
    int n = 0;
    while (player.before_frame(access, memory))
    {
        headless::run_frames(1);
        Picture pic;
        access.picture(pic, false);
        char name[32];
        snprintf(name, sizeof name, "/%04d.png", n++);
        headless::write_png(dir + name, pic);
    }
    S9xCorruptFrameHook = nullptr;
    rom.restore_clean();
    printf("film     %d frames of %s\n", n, m->name.c_str());
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0); // progress shows up even through a pipe or a kill
    if (argc < 3)
    {
        fprintf(stderr, "usage: %s <rom> <recipe.json> [frames=600] [warmup=600]\n", argv[0]);
        return 2;
    }
    int frames = argc > 3 ? atoi(argv[3]) : 600;
    int warmup = argc > 4 ? atoi(argv[4]) : 600;

    std::ifstream in(argv[2]);
    std::stringstream text;
    text << in.rdbuf();
    auto parsed = parse_recipe(text.str(), {});
    if (!parsed.recipe)
    {
        for (auto &e : parsed.errors)
            fprintf(stderr, "recipe: %s\n", e.c_str());
        return 1;
    }

    if (!headless::init() || !headless::load_rom_file(argv[1]))
    {
        fprintf(stderr, "couldn't load %s\n", argv[1]);
        return 1;
    }
    printf("ROM      %s\n", Memory.ROMName);
    SnesCoreAccess::watch_resets();
    rom.set_clock([] { return engine.current_frame(); });
    rom.game_loaded(SnesCoreAccess::locked_rom());
    engine.set_locked(rom.locked_mask());
    engine.set_words([] { // word ops pick from the game's own words (#133)
        static const auto words = std::make_shared<const GameWords>(find_words(rom.clean()));
        return words;
    });
    printf("recipe   %s (seed %llu, %zu rules)\n", parsed.recipe->name.c_str(),
           (unsigned long long)parsed.recipe->seed, parsed.recipe->rules.size());

    fit_aimed_ranges(parsed.recipe->rules, memory.size(Target::ROM)); // as the app does
    for (size_t i = 0; i < parsed.recipe->rules.size(); i++)
        if (auto err = validate_rule(parsed.recipe->rules[i], memory))
        {
            fprintf(stderr, "rule %zu doesn't fit this game: %s\n", i, err->c_str());
            return 1;
        }

    headless::run_frames(warmup);
    // CORRUPT_STATE=<file>: after the warmup, load this save state (uncompressed: gunzip a
    // Snes9x .000 first), to measure a moment of real play instead of the attract mode.
    if (const char *path = getenv("CORRUPT_STATE"))
    {
        std::ifstream f(path, std::ios::binary);
        std::vector<uint8_t> state((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (state.empty() || !headless::load_state(state))
        {
            fprintf(stderr, "couldn't load the state %s\n", path);
            return 1;
        }
        printf("state    %s (%zu bytes) loaded after the warmup\n", path, state.size());
    }
    if (argc > 5 && std::string(argv[5]) == "--guard")
        return run_guarded(*parsed.recipe, frames, !(argc > 6 && std::string(argv[6]) == "noblame"));
    if (argc > 5 && std::string(argv[5]) == "--map")
    {
        auto all = snapshot_targets();
        auto video = SnesCoreAccess::video_layout();
        printf("mode     %d\n", video.mode);
        for (auto [t, map] : { std::pair{ Target::VRAM, video_map(video) },
                               std::pair{ Target::ARAM, merge_maps(fixed_map(Target::ARAM, 0x10000),
                                                                   sound_map(SnesCoreAccess::sound_layout())) } })
            for (auto &a : map)
            {
                size_t nonzero = 0;
                for (uint32_t i = a.range.first; i <= a.range.last; i++)
                    nonzero += all[size_t(t)][i] != 0;
                printf("  %-5s %s..%s  %-30s %3zu%% nonzero  %s\n", target_name(t), hex(a.range.first).c_str(),
                       hex(a.range.last).c_str(), a.name.c_str(), nonzero * 100 / a.range.length(), a.about.c_str());
            }
        return 0;
    }
    if (argc > 5 && std::string(argv[5]) == "--copies")
    {
        auto all = snapshot_targets();
        auto &wram = all[size_t(Target::WRAM)];
        for (auto t : { Target::OAM, Target::CGRAM })
        {
            auto runs = find_copies(wram, all[size_t(t)], 32);
            printf("%-6s %zu copies in WRAM\n", target_name(t), runs.size());
            for (size_t i = 0; i < runs.size() && i < 5; i++)
                printf("  wram %s..%s  = %s %s..%s (%u bytes)\n", hex(runs[i].haystack_offset).c_str(),
                       hex(runs[i].haystack_offset + runs[i].length - 1).c_str(), target_name(t),
                       hex(runs[i].needle_offset).c_str(), hex(runs[i].needle_offset + runs[i].length - 1).c_str(),
                       runs[i].length);
        }
        return 0;
    }
    if (argc > 5 && std::string(argv[5]) == "--codemap")
        return run_codemap(frames, argc > 6 ? argv[6] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--derail-fp")
        return run_derail_fp(frames, argc > 6 ? atoi(argv[6]) : frames);
    if (argc > 5 && std::string(argv[5]) == "--swap-cost")
        return run_swap_cost(frames);
    if (argc > 5 && std::string(argv[5]) == "--nmi")
        return run_nmi(frames);
    if (argc > 5 && std::string(argv[5]) == "--eyes")
        return run_eyes(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--one-sum")
        return run_one_sum(frames, warmup, argc > 6 ? atoi(argv[6]) : 0);
    if (argc > 5 && std::string(argv[5]) == "--worn")
        return run_worn(frames, warmup, argc > 6 ? atoi(argv[6]) : 4, argc > 7 ? argv[7] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--looks")
        return run_looks(frames, warmup, argc > 6 ? atoi(argv[6]) : 40);
    if (argc > 5 && std::string(argv[5]) == "--pictures")
        return run_pictures(frames);
    if (argc > 5 && std::string(argv[5]) == "--sounds")
        return run_sounds(frames);
    if (argc > 5 && std::string(argv[5]) == "--sound-swaps")
        return run_sound_swaps(frames, warmup, argc > 6 ? atoi(argv[6]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--words")
        return run_words(argc > 6 ? size_t(atoi(argv[6])) : 60, argc > 7 ? atoi(argv[7]) : 0);
    if (argc > 5 && std::string(argv[5]) == "--states")
        return run_states(frames);
    if (argc > 5 && std::string(argv[5]) == "--state-jumps")
        return run_state_jumps(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 4);
    if (argc > 5 && std::string(argv[5]) == "--tables")
        return run_tables(frames);
    if (argc > 5 && std::string(argv[5]) == "--records")
        return run_records(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--state-rules")
        return run_state_rules(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 5, argc > 7 ? atoi(argv[7]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--script-swaps")
        return run_script_swaps(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 2);
    if (argc > 5 && std::string(argv[5]) == "--ram-kinds")
        return run_ram_kinds(frames, argc > 6 ? atoi(argv[6]) : 6, argc > 7 ? atoi(argv[7]) : 4);
    if (argc > 5 && std::string(argv[5]) == "--freezes")
        return run_freezes(frames, argc > 6 ? atoi(argv[6]) : 6, argc > 7 ? atoi(argv[7]) : 4, argc > 8 ? argv[8] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--find")
        return run_find(frames, argc > 6 ? atoi(argv[6]) : 120, argc > 7 ? atoi(argv[7]) : 200);
    if (argc > 5 && std::string(argv[5]) == "--steer")
        return run_steer(frames, argc > 6 ? atoi(argv[6]) : 6);
    if (argc > 5 && std::string(argv[5]) == "--cast")
        return run_cast(frames, argc > 6 ? atoi(argv[6]) : 4);
    if (argc > 5 && std::string(argv[5]) == "--find-bits")
        return run_find(frames, argc > 6 ? atoi(argv[6]) : 120, argc > 7 ? atoi(argv[7]) : 200, true);
    if (argc > 5 && std::string(argv[5]) == "--gate")
        return run_gate(*parsed.recipe, frames);
    if (argc > 7 && std::string(argv[5]) == "--triggers")
        return run_triggers(*parsed.recipe, frames, argv[6], argv[7], argc > 8 ? argv[8] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--picture")
        return run_picture(frames, argc > 6 ? atoi(argv[6]) : 3, argc > 7 ? argv[7] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--sound")
        return run_sound(frames, argc > 6 ? atoi(argv[6]) : 3, argc > 7 ? argv[7] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--notes")
        return run_notes(*parsed.recipe, frames);
    if (argc > 5 && std::string(argv[5]) == "--scripts")
        return run_scripts(frames);
    if (argc > 6 && std::string(argv[5]) == "--clip")
        return run_clip(*parsed.recipe, frames, argv[6], argc > 7 ? atoi(argv[7]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--explore")
        return run_explore(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 300, argc > 7 ? atoi(argv[7]) : 2);
    if (argc > 5 && std::string(argv[5]) == "--placebo")
        return run_placebo(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 300, argc > 7 ? atoi(argv[7]) : 2);
    if (argc > 5 && std::string(argv[5]) == "--keep")
        return run_keep(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--ahead")
        return run_ahead(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--ahead-spread")
        return run_ahead_spread(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--instant")
        return run_instant(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 5);
    if (argc > 5 && std::string(argv[5]) == "--swaps")
        return run_swaps(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--kill")
        return run_kill(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 6);
    if (argc > 5 && std::string(argv[5]) == "--writers")
        return run_writers(frames, argc > 6 ? atoi(argv[6]) : 40);
    if (argc > 5 && std::string(argv[5]) == "--what-if")
        return run_what_if(argc > 6 ? atoi(argv[6]) : 200);
    if (argc > 5 && std::string(argv[5]) == "--from-then")
        return run_from_then(argc > 6 ? atoi(argv[6]) : 1800, argc > 7 ? atoi(argv[7]) : 4, argc > 8 ? atoi(argv[8]) : 100);
    if (argc > 5 && std::string(argv[5]) == "--what-data")
        return run_what_data(argc > 6 ? atoi(argv[6]) : 200);
    if (argc > 5 && std::string(argv[5]) == "--what-if-on-top")
        return run_what_if_on_top(argc > 6 ? atoi(argv[6]) : 6, argc > 7 ? atoi(argv[7]) : 4);
    if (argc > 5 && std::string(argv[5]) == "--become")
        return run_become(argc > 6 ? atoi(argv[6]) : 4);
    if (argc > 5 && std::string(argv[5]) == "--torture")
        return run_torture(argc > 6 ? atoi(argv[6]) : 100, argc > 7 ? atoi(argv[7]) : 0);
    if (argc > 5 && std::string(argv[5]) == "--bytes")
        return run_bytes(frames, argc > 6 ? atoi(argv[6]) : 8, argc > 7 ? atoi(argv[7]) : 1);
    if (argc > 5 && std::string(argv[5]) == "--rot")
        return run_rot(frames, argc > 6 ? atoi(argv[6]) : 12, argc > 7 ? atoi(argv[7]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--mix")
        return run_mix(frames, argc > 6 ? atoi(argv[6]) : 16, argc > 7 ? atoi(argv[7]) : 3);
    if (argc > 5 && std::string(argv[5]) == "--lines")
        return run_lines(argc > 6 ? atoi(argv[6]) : 400);
    if (argc > 5 && std::string(argv[5]) == "--effects")
        return run_effects(argc > 6 ? atoi(argv[6]) : 64);
    if (argc > 5 && std::string(argv[5]) == "--repeat")
        return run_repeat(frames, argc > 6 ? atoi(argv[6]) : 24, argc > 7 ? argv[7] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--why")
        return run_why(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 6);
    if (argc > 7 && std::string(argv[5]) == "--film")
        return run_film(argv[6], argv[7]);
    if (argc > 5 && std::string(argv[5]) == "--calls")
        return run_calls(frames);
    if (argc > 5 && (std::string(argv[5]) == "--risk" || std::string(argv[5]) == "--foresee" || std::string(argv[5]) == "--try"))
    {
        int only = -1;
        const char *kinds[5] = { "number", "branch", "math", "skip", "store" };
        for (int k = 0; argc > 8 && k < 5; k++)
            if (std::string(argv[8]) == kinds[k])
                only = k;
        return run_risk(frames, argc > 6 ? atoi(argv[6]) : 200, argc > 7 ? atoi(argv[7]) : 1800, only,
                        std::string(argv[5]) == "--foresee" ? 1 : std::string(argv[5]) == "--try" ? 2 : 0);
    }
    if (argc > 5 && std::string(argv[5]) == "--change")
        return run_change(frames, argc > 6 ? atoi(argv[6]) : 10, argc > 7 ? atoi(argv[7]) : 6);
    if (argc > 5 && std::string(argv[5]) == "--bodies")
        return run_bodies(frames);
    if (argc > 5 && std::string(argv[5]) == "--jumps")
        return run_jumps(frames, argc > 6 ? argv[6] : nullptr);
    if (argc > 5 && std::string(argv[5]) == "--access")
        return run_access(frames, argc > 6 ? argv[6] : nullptr);
    if (argc > 6 && std::string(argv[5]) == "--dump")
    {
        // Raw contents of every target, for looking at real memory in the viewer's tests.
        auto all = snapshot_targets();
        for (auto t : kAllTargets)
        {
            std::string path = std::string(argv[6]) + "/" + target_name(t) + ".bin";
            std::ofstream out(path, std::ios::binary);
            out.write(reinterpret_cast<const char *>(all[size_t(t)].data()), std::streamsize(all[size_t(t)].size()));
            printf("%-6s %6zu bytes -> %s\n", target_name(t), all[size_t(t)].size(), path.c_str());
        }
        return 0;
    }
    if (argc > 5 && std::string(argv[5]) == "--learn")
        return run_learning(*parsed.recipe, frames, argc > 6 ? atoi(argv[6]) : 3, argc > 7 ? atoi(argv[7]) : 0);
    if (argc > 5 && std::string(argv[5]) == "--replay")
        return run_replay(*parsed.recipe, frames);

    auto start = headless::save_state();
    if (start.empty())
    {
        fprintf(stderr, "couldn't save a state\n");
        return 1;
    }

    // Clean run. A classic ROM recipe power-cycles as it starts, so the clean run does too.
    if (classic(*parsed.recipe))
        S9xReset();
    std::vector<uint64_t> clean_frames;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        clean_frames.push_back(headless::frame_hash());
    }
    auto clean = snapshot_targets();

    // Corrupted run from the same state.
    headless::load_state(start);
    engine.set_recipe(*parsed.recipe);
    start_run();
    S9xCorruptFrameHook = &frame_hook;
    std::vector<uint64_t> corrupt_frames;
    for (int i = 0; i < frames; i++)
    {
        headless::run_frames(1);
        corrupt_frames.push_back(headless::frame_hash());
    }
    S9xCorruptFrameHook = nullptr;
    auto dirty = snapshot_targets();

    int differing = 0, first_difference = -1;
    for (int i = 0; i < frames; i++)
        if (clean_frames[size_t(i)] != corrupt_frames[size_t(i)])
        {
            differing++;
            if (first_difference < 0)
                first_difference = i + 1;
        }

    auto status = engine.status();
    printf("frames   %d after %d warmup\n", frames, warmup);
    printf("engine   %llu firings, %llu frames\n", (unsigned long long)status.firings, (unsigned long long)status.frame);
    printf("writes   %zu verified in emulator memory, %zu mismatched\n", verified, mismatched);
    printf("picture  %d of %d frames look different from the clean run", differing, frames);
    if (first_difference > 0)
        printf(" (first at frame %d)", first_difference);
    printf("\n");
    for (size_t t = 0; t < kTargetCount; t++)
    {
        size_t diff = 0;
        for (size_t i = 0; i < clean[t].size(); i++)
            diff += clean[t][i] != dirty[t][i];
        printf("  %-6s %6zu of %6zu bytes differ from the clean run\n", target_name(kAllTargets[t]), diff, clean[t].size());
    }
    for (auto &m : headless::messages())
        if (m.type >= S9X_ERROR)
            printf("core     %s\n", m.text.c_str());

    return mismatched == 0 && status.firings > 0 ? 0 : 1;
}
