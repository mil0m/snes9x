// snes9x-explore: the headless explorer (#45). From a kept moment, plays many variants unseen,
// each a recipe, pressing the moment's own buttons, scores each against the moment played
// without corruption, and keeps the best: their recipes, a kept moment of each run (plays back
// exactly in the app) and a picture strip, in one folder with candidates.json and gallery.html.
//
//   snes9x-explore <rom> <moment.s9xmoment> [--library DIR] [--user NAME] [--out DIR]
//                  [--variants N] [--minutes M] [--keep K] [--seconds S] [--seed N]
//   snes9x-explore <rom> <moment.s9xmoment> --why DIR [--library DIR] [--user NAME]
//
//   snes9x-explore <rom> <moment.s9xmoment> --gif FILE | --gif-beside FILE
// --gif: the moment as an animated GIF (#100); beside: with the same moment without its changes to its left.
// --why: what did that? (#98): which of the moment's changes made its end look as it does. Prints
// "progress <playbacks> <changes left>" lines and writes why.json into DIR, with the moment playing
// only those changes (and a recipe of them, when they're in the ROM).
//
// --library: the shared library (the game's code maps, jump logs and call logs are read from
// it, and the exploration goes in <game folder>/explored/ unless --out says where). --variants
// (default 300) or --minutes (as many as fit; both: whichever comes first). --keep: how many
// candidates (24). --seconds: the window, at most the moment's length (20). Ctrl-C stops early
// and keeps what's there. Prints "progress <tried> <alive> <visible> <best find>" lines.
//
// Before the variants it measures normal play (#82): the moment 37 more times without
// corruption, most with one button press moved, and keeps only variants that go beyond it
// (a score over normal play's best, or code signals past it); "normal <done> <of>" lines
// meanwhile, then "normal best <score> <new functions> <silenced> <new code>".
// Plans: docs/corruption/2026-11-05-explorer-plan.md, 2026-11-06-normal-play-plan.md.
#include "headless_core.h"
#include "png_out.h"
#include "showing.h"
#include "state_diag.h"

#include "corrupt/function_change.h"
#include "corrupt/stand_in.h"
#include "corrupt/effect_probe.h"
#include "corrupt/exact_recipe.h"
#include "corrupt/what_if.h"
#include "corrupt/calls.h"
#include "corrupt/cause.h"
#include "corrupt/code_map.h"
#include "corrupt/core_access.h"
#include "corrupt/core_memory.h"
#include "corrupt/core_sound.h"
#include "corrupt/engine.h"
#include "corrupt/envelope.h"
#include "corrupt/exploration.h"
#include "corrupt/explore.h"
#include "corrupt/function_body.h"
#include "corrupt/function_guard.h"
#include "corrupt/gif.h"
#include "corrupt/hook.h"
#include "corrupt/jump_tables.h"
#include "corrupt/library.h"
#include "corrupt/moment.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rom_keeper.h"

#include "snes9x.h"
#include "memmap.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <sstream>

using namespace corrupt;
namespace fs = std::filesystem;

namespace
{

Engine engine;
CoreMemory memory;
MomentRecorder recorder;
RecordedMemory recorded{ memory, recorder };
RomKeeper rom{ recorded };
SnesCoreAccess core_access;
MomentPlayer player; // the candidates' moments checked at the end
std::atomic<bool> stop_asked{ false };

bool growing = false; // the player's writes are the base of a try (#123), not a playback

void frame_hook()
{
    if (player.playing() && !growing)
        player.in_hook(memory);
    else if (engine.active() || player.playing())
    {
        engine.set_notes(take_notes());
        recorder.hook_begin();
        if (player.playing())
            player.in_hook(rom);
        if (engine.active())
            engine.on_frame(rom);
        recorder.hook_end();
    }
    core_access.note_frame_start();
}

std::string hex_bytes(const unsigned char *data, size_t size)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < size; i++)
    {
        out += digits[data[i] >> 4];
        out += digits[data[i] & 0xF];
    }
    return out;
}

GameId current_game()
{
    GameId id;
    id.title = clean_title(Memory.ROMName);
    id.sha256 = hex_bytes(Memory.ROMSHA256, sizeof(Memory.ROMSHA256));
    char crc[16];
    snprintf(crc, sizeof(crc), "%08x", Memory.ROMCRC32);
    id.crc32 = crc;
    return id;
}

std::string local_time(const char *format)
{
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char buf[64];
    std::strftime(buf, sizeof buf, format, &tm);
    return buf;
}

std::string user_name()
{
    for (auto var : { "SNES9X_PLAYER", "USER", "USERNAME" })
        if (auto v = getenv(var); v && *v)
            return v;
    return "player";
}

std::optional<std::string> read_file(const fs::path &p)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

bool write_file(const fs::path &p, const std::string &bytes)
{
    return write_file_atomic(p, bytes).empty();
}

void on_signal(int) { stop_asked = true; }

struct EndState
{
    std::vector<uint8_t> state;
    std::vector<std::pair<uint32_t, uint8_t>> rom;
};

int why(const Moment &m, const fs::path &dir, const std::string &library_root, const GameId &game, const std::string &user)
{
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    CodeMapKeeper code_maps;
    CallKeeper call_logs;
    if (!library_root.empty())
    {
        Library lib(library_root);
        code_maps.reset(clean.size(), lib.load_code_maps(game, user, clean.size()));
        call_logs.reset(lib.load_call_logs(game, user, clean.size()));
    }
    else
        code_maps.reset(clean.size());
    // The moment without any of its changes first: what its code is, by the clean game running it.
    CodeMap map = code_maps.combined();
    S9xCorruptFrameHook = &frame_hook;
    {
        RomTracer tracer;
        tracer.start(map, nullptr, &call_logs.mine());
        core_access.begin_unseen();
        if (player.start(only_units(m, {}), core_access, memory, clean))
            while (player.before_frame(core_access, memory))
            {
                core_access.run_unseen_frame(false);
                call_logs.end_frame();
            }
        player.stop();
        core_access.end_unseen();
        tracer.stop();
    }
    auto where = SnesCoreAccess::rom_addresses();
    auto known = map.flags();
    auto bodies = function_bodies(clean, known, call_logs.functions(), where);
    CauseAnswer answer;
    {
        RomTracer tracer;
        tracer.start(map);
        CauseOptions o;
        o.flags = std::span<uint8_t>(map.data(), map.size());
        o.stop = [] { return stop_asked.load(); };
        o.progress = [](int asked, size_t left) { printf("progress %d %zu\n", asked, left); };
        answer.report = find_cause(m, player, core_access, memory, clean, o);
        tracer.stop();
    }
    S9xCorruptFrameHook = nullptr;
    auto &cause = answer.report.cause;
    answer.lines = cause_lines(cause, m, clean, known, where, bodies);
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (!cause.empty())
    {
        Moment only = only_units(m, cause);
        only.name = m.name + ": what did it";
        auto recipe = cause_recipe(cause, m);
        only.recipe = recipe ? write_recipe(*recipe) : std::string();
        only.recipe_name = recipe ? recipe->name : std::string();
        only.triggers = {};
        answer.moment_file = "what-did-it.s9xmoment";
        if (!write_file(dir / answer.moment_file, encode_moment(only)))
        {
            fprintf(stderr, "couldn't write in %s\n", dir.string().c_str());
            return 1;
        }
        if (recipe && write_file(dir / "what-did-it.json", write_recipe(*recipe)))
            answer.recipe_file = "what-did-it.json";
    }
    if (!write_file(dir / "why.json", encode_cause(answer)))
    {
        fprintf(stderr, "couldn't write in %s\n", dir.string().c_str());
        return 1;
    }
    for (auto &l : answer.lines)
        printf("cause    %s: %s (%s)\n", l.where.c_str(), l.change.c_str(), l.when.c_str());
    printf("done     %s\n", answer.text().c_str());
    return 0;
}

// --gif: the moment as an animated GIF (#100), every other frame, twice its size. Beside it on the left
// with `beside`: the same frames and buttons without its changes. Too big to send (`limit`): its
// own size instead, and then half the pictures too.
int gif(const Moment &m, const fs::path &file, bool beside, size_t limit)
{
    const std::string attached = encode_moment(m);
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    const double ms = Memory.ROMFramesPerSecond == 50 ? 40.0 : 2000.0 / 60.0988;
    S9xCorruptFrameHook = &frame_hook;
    auto play = [&](const Moment &which, const std::function<void(size_t, Picture &)> &shown) {
        core_access.begin_unseen();
        bool ok = player.start(which, core_access, memory, clean);
        Picture pic;
        for (size_t f = 0; ok && !stop_asked && player.before_frame(core_access, memory); f++)
        {
            core_access.run_unseen_frame(true); // all of them drawn, as the player saw it
            if (f % 2 == 0 && core_access.picture(pic, false))
            {
                shown(f / 2, pic);
                if (f % 60 == 0)
                    printf("progress %zu %zu\n", f, which.frames.size());
            }
        }
        player.stop();
        core_access.end_unseen();
        return ok;
    };
    std::vector<Picture> without;
    std::vector<Picture> all;
    bool ok = !beside || play(only_units(m, {}), [&](size_t, Picture &p) { without.push_back(std::move(p)); });
    ok = ok && play(m, [&](size_t i, Picture &p) {
        all.push_back(i < without.size() ? side_by_side(without[i], p) : std::move(p));
        if (i < without.size())
            without[i] = {};
    });
    S9xCorruptFrameHook = nullptr;
    if (!ok || all.empty() || stop_asked)
    {
        fprintf(stderr, stop_asked ? "Stopped\n" : "This moment can't be played\n");
        return 1;
    }
    std::string bytes;
    struct Try
    {
        int scale;
        size_t step;
    };
    for (Try t : { Try{ 2, 1 }, Try{ 1, 1 }, Try{ 1, 2 } })
    {
        GifWriter g(all[0].w, all[0].h, t.scale);
        for (size_t i = 0; i < all.size() && (g.bytes() <= limit || t.step > 1); i += t.step)
            g.add(all[i], ms * double(std::min(t.step, all.size() - i)));
        g.attach(attached); // who has the app and the game can play it (#120)
        bytes = g.finish();
        if (bytes.size() <= limit)
            break;
    }
    if (!write_file(file, bytes))
    {
        fprintf(stderr, "Couldn't write %s\n", file.string().c_str());
        return 1;
    }
    printf("done     %zu\n", bytes.size());
    return 0;
}

// Six pictures across a kept moment, the first and the last frame's among them (#122).
int strip(const Moment &m, const fs::path &file)
{
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    S9xCorruptFrameHook = &frame_hook;
    core_access.begin_unseen();
    bool ok = player.start(m, core_access, memory, clean);
    std::vector<Picture> shown;
    const size_t last = std::max<size_t>(m.frames.size(), 1) - 1, kPictures = 6;
    Picture pic;
    for (size_t f = 0; ok && !stop_asked && player.before_frame(core_access, memory); f++)
    {
        core_access.run_unseen_frame(true); // all of them drawn, as the player saw it
        if (core_access.picture(pic, false))
            while (shown.size() < kPictures && f >= last * shown.size() / (kPictures - 1))
                shown.push_back(pic);
    }
    player.stop();
    core_access.end_unseen();
    S9xCorruptFrameHook = nullptr;
    if (!ok || shown.size() != kPictures || stop_asked)
    {
        fprintf(stderr, stop_asked ? "Stopped\n" : "This moment can't be played\n");
        return 1;
    }
    // Whole or not at all: the app may look at any time.
    fs::path part = file;
    part += ".part";
    std::error_code ec;
    if (headless::write_png(part.string(), headless::strip_of(shown)))
        fs::rename(part, file, ec);
    else
        ec = std::make_error_code(std::errc::io_error);
    if (ec)
    {
        fprintf(stderr, "Couldn't write %s\n", file.string().c_str());
        return 1;
    }
    printf("done\n");
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    setvbuf(stdout, nullptr, _IOLBF, 0);
    std::signal(SIGINT, on_signal); // from the start: measuring normal play takes a while too
    std::signal(SIGTERM, on_signal);
    if (argc < 3)
    {
        fprintf(stderr,
                "usage: %s <rom> <moment.s9xmoment> [--library DIR] [--user NAME] [--out DIR] [--variants N] "
                "[--grow RECIPE] [--minutes M] [--keep K] [--seconds S] [--seed N]\n       %s <rom> <moment.s9xmoment> --why DIR [--library DIR]\n       %s <rom> <moment.s9xmoment> --gif|--gif-beside|--strip FILE\n       %s <rom> --game-folder\n",
                argv[0], argv[0], argv[0], argv[0]);
        return 2;
    }
    bool gif_beside = false;
    std::string gif_file, strip_file, grow_file, again_dir;
    std::string library_root, out_dir, why_dir, user = user_name();
    long variants = -1;
    double minutes = 0;
    size_t keep = 24;
    double seconds = 20;
    uint64_t seed = std::random_device{}();
    for (int i = 3; i + 1 < argc; i += 2)
    {
        std::string flag = argv[i], value = argv[i + 1];
        if (flag == "--library")
            library_root = value;
        else if (flag == "--gif" || flag == "--gif-beside")
            gif_file = value, gif_beside = flag == "--gif-beside";
        else if (flag == "--again")
            again_dir = value;
        else if (flag == "--grow")
            grow_file = value;
        else if (flag == "--strip")
            strip_file = value;
        else if (flag == "--why")
            why_dir = value;
        else if (flag == "--user")
            user = value;
        else if (flag == "--out")
            out_dir = value;
        else if (flag == "--variants")
            variants = std::stol(value);
        else if (flag == "--minutes")
            minutes = std::stod(value);
        else if (flag == "--keep")
            keep = size_t(std::stoul(value));
        else if (flag == "--seconds")
            seconds = std::stod(value);
        else if (flag == "--seed")
            seed = std::stoull(value);
        else
        {
            fprintf(stderr, "unknown option %s\n", flag.c_str());
            return 2;
        }
    }
    if (variants < 0 && minutes <= 0)
        variants = 300;
    bool game_folder = std::string(argv[2]) == "--game-folder";
    if (library_root.empty() && out_dir.empty() && why_dir.empty() && gif_file.empty() && strip_file.empty() && again_dir.empty() && !game_folder)
    {
        fprintf(stderr, "say where it goes: --library DIR or --out DIR\n");
        return 2;
    }

    if (!headless::init() || !headless::load_rom_file(argv[1]))
    {
        fprintf(stderr, "couldn't load %s\n", argv[1]);
        return 1;
    }
    SnesCoreAccess::watch_resets();
    rom.set_clock([] { return engine.current_frame(); });
    rom.game_loaded(SnesCoreAccess::locked_rom());
    engine.set_locked(rom.locked_mask());
    GameId game = current_game();
    if (game_folder) // the ROM's folder in a library (tools/explore_moments.sh)
    {
        printf("%s\n", game_folder_name(game.title, game.sha256).c_str());
        return 0;
    }

    auto bytes = read_file(argv[2]);
    std::string error;
    auto moment = bytes ? decode_moment(*bytes, error) : std::nullopt;
    if (!moment)
    {
        fprintf(stderr, "couldn't read the moment %s: %s\n", argv[2], bytes ? error.c_str() : "no such file");
        return 1;
    }
    if (!moment->game.sha256.empty() && moment->game.sha256 != game.sha256)
    {
        fprintf(stderr, "the moment was kept on another version of this ROM\n");
        return 1;
    }
    if (!gif_file.empty())
        return gif(*moment, gif_file, gif_beside, 9'500'000); // what chat apps take without paying
    if (!strip_file.empty())
        return strip(*moment, strip_file);
    if (!why_dir.empty())
        return why(*moment, why_dir, library_root, game, user);
    uint32_t window = uint32_t(std::min<double>(moment->frames.size(), std::max(2.0, seconds) * 60));
    if (window < 120)
    {
        fprintf(stderr, "the moment is too short to explore (%.1f s; at least 2 s)\n", moment->seconds());
        return 1;
    }
    ExploreStart start = start_from(*moment, window);
    std::span<const uint8_t> clean(rom.clean().data(), rom.clean().size());
    size_t size = rom.clean().size();

    // What the game is known to do: everyone's tracer files, then the moment itself.
    CodeMapKeeper code_maps;
    JumpLogKeeper jump_logs;
    CallKeeper call_logs;
    if (!library_root.empty())
    {
        Library lib(library_root);
        code_maps.reset(size, lib.load_code_maps(game, user, size));
        jump_logs.reset(lib.load_jump_logs(game, user, size));
        call_logs.reset(lib.load_call_logs(game, user, size));
    }
    else
        code_maps.reset(size);
    CodeMap map = code_maps.combined();
    std::vector<JumpTable> tables;
    std::vector<Function> functions;
    HotMask busy_mask;
    std::vector<uint8_t> aim_flags;
    engine.set_code_flags([&] {
        aim_flags = map.flags();
        for (auto &f : aim_flags)
            f &= codeflag::All;
        return std::span<const uint8_t>(aim_flags);
    });
    engine.set_jump_tables([&] { return tables; });
    engine.set_functions([&] { return functions; });
    engine.set_busy_code([&] { return busy_mask; });
    S9xCorruptFrameHook = &frame_hook;
    ExploreRig rig{ core_access, rom, engine, std::span<uint8_t>(map.data(), map.size()), &player };

    std::vector<uint32_t> strip_frames;
    for (int k = 0; k < 6; k++)
        strip_frames.push_back(window * (2 * k + 1) / 12);

    // The control: the moment's buttons without corruption, learning what the game runs.
    RunRecord control;
    ExploreKnows knows;
    std::vector<uint8_t> rom_used; // the bytes it reads and runs
    if (!grow_file.empty()) // more like this one (#123)
    {
        auto text = read_file(grow_file);
        auto parsed = parse_recipe(text.value_or(""), {});
        if (!text || !parsed.recipe)
        {
            fprintf(stderr, "couldn't read the recipe %s\n", grow_file.c_str());
            return 1;
        }
        knows.parent = std::move(parsed.recipe);
    }
    // Then every run makes the find's own writes, the ones to measure against too: what's kept is unlike the find.
    if (knows.parent)
        start.replay = std::make_shared<Moment>(*moment);
    growing = start.replay != nullptr;
    {
        // The WRAM it reads most, for the ram family: counted in a plain run of the moment
        // (unseen frames don't count, by design).
        {
            WramAccessCounter reads;
            reads.start();
            core_access.load_state(start.state);
            rom.restore_clean();
            for (auto [o, v] : start.rom)
                rom.write_at_start(Target::ROM, o, v);
            rom_used.assign(size, 0);
            core_access.watch_rom_use(rom_used);
            if (growing)
                player.start(*moment, core_access, rom, clean);
            for (auto &p : start.pads)
            {
                if (growing)
                    player.before_frame(core_access, rom);
                core_access.set_pads(p);
                headless::run_frames(1);
            }
            knows.wram = busy_wram(reads.read_counts());
            core_access.watch_rom_use({});
            reads.stop();
            player.stop();
            rom.restore_clean();
        }
        RomTracer tracer;
        tracer.start(map, &jump_logs.mine(), &call_logs.mine());
        PlayOptions learn;
        learn.keep = strip_frames;
        learn.keep_learning = true;
        learn.before_frame = [&](uint32_t f) {
            if (f)
                call_logs.end_frame();
        };
        control = play_variant(rig, start, nullptr, learn);
        // --again (#124), as after playing on: the same start with other buttons, so more of the game is known.
        for (int i = 0; !again_dir.empty() && i < atoi(getenv("SNES9X_EXPLORE_PLAYED_ON") ? getenv("SNES9X_EXPLORE_PLAYED_ON") : "0"); i++)
        {
            auto on = start;
            for (size_t f = 0; f < on.pads.size(); f++)
                on.pads[f] = effect_buttons(uint32_t(f + size_t(i) * 97));
            learn.keep.clear();
            play_variant(rig, on, nullptr, learn);
        }
        tracer.stop();
    }
    if (control.crashed)
    {
        fprintf(stderr, "the moment itself doesn't play to its end without corruption (%s)\n", control.ended.c_str());
        return 1;
    }
    tables = find_jump_tables(jump_logs.combined(), clean, map.flags(), SnesCoreAccess::rom_offsets()).tables;
    functions = call_logs.functions();
    auto bodies = function_bodies(clean, map.flags(), functions, SnesCoreAccess::rom_addresses());
    std::vector<InPlay> busy;
    for (auto &f : busiest(functions, Engine::kBusiestFunctions))
        busy.push_back({ f.entry, false });
    busy_mask = guard_mask(busy, bodies, nullptr);
    if (!moment->recipe.empty())
        if (auto parsed = parse_recipe(moment->recipe, {}); parsed.recipe)
            knows.recipe = *parsed.recipe;
    // A rule that picks from the functions that show (#107): found out from the moment's start.
    if (knows.recipe && picks_showing(*knows.recipe) && core_access.load_state(start.state))
        engine.set_showing([entries = showing_here(core_access, functions)] { return entries; });
    // The game's triggers its recipe waits for (UX-26): this process has no library to ask.
    engine.set_memory_triggers(moment->triggers);
    if (knows.recipe)
    {
        engine.set_recipe(*knows.recipe);
        for (auto &name : engine.missing_triggers())
            fprintf(stderr, "the moment doesn't carry the trigger %s: what waits for it in the recipe does nothing\n", name.c_str());
        engine.set_recipe({});
    }
    knows.code_map = map.coverage().code > 0;
    knows.busy_code = busy_mask.count(Target::ROM) > 0;
    knows.jump_tables = !tables.empty();
    knows.functions = !functions.empty();
    // Changes as What If… tries them (#121), each once, oftener in functions a find came of.
    auto where = SnesCoreAccess::rom_addresses();
    const std::vector<uint8_t> all_flags = map.flags();
    WhatIfPicker picker(seed);
    const Recipe *with = nullptr;
    WhatIfPicker::Game to_change{ functions, bodies, clean, all_flags, where, rom.locked_mask(), [&](const Change &c) {
                                     return std::none_of(with->changes.begin(), with->changes.end(), [&](const Change &k) { return changes_overlap(c, k); });
                                 } };
    auto pick_from = [&] {
        picker.start(to_change);
        picker.read(data_bytes(all_flags, [&](uint32_t at) { return at < rom_used.size() && rom_used[at]; }));
    };
    const Recipe nothing;
    with = &nothing;
    pick_from();
    const bool no_changes = getenv("SNES9X_EXPLORE_NO_CHANGES") != nullptr; // for measuring: the families before #121
    if (!no_changes)
        knows.change = [&](const Recipe &r) -> std::optional<Change> {
            with = &r;
            auto idea = picker.next(to_change);
            if (!idea) // all of them tried: around again, by another chance
            {
                picker = WhatIfPicker(seed + 1 + uint64_t(engine.current_frame()));
                pick_from();
                idea = picker.next(to_change);
            }
            with = &nothing;
            return idea ? std::optional(idea->change) : std::nullopt;
        };
    knows.change_text = [&](const Change &c) {
        auto at = [&](uint32_t o) {
            char text[16];
            auto cpu = where.cpu_address(o).value_or(o);
            snprintf(text, sizeof text, "$%02X:%04X", unsigned(cpu >> 16), unsigned(cpu & 0xFFFF));
            return std::string(text);
        };
        if (auto other = stands_in(c, functions, where))
            return at(*other) + " instead of " + at(c.function);
        return at(c.at) + " " + change_words(c, clean, where.cpu_address(c.at));
    };
    printf("knows    %zu code bytes, %zu jump tables, %zu functions, %zu WRAM ranges; window %.1f s; seed %llu\n",
           map.coverage().code, tables.size(), functions.size(), knows.wram.size(), window / 60.0,
           (unsigned long long)seed);

    // Every run from here on records the functions it calls per frame, and the code it runs.
    CallLog calls_log;
    RomTracer tracer;
    tracer.start(map, nullptr, &calls_log);
    auto traced = [&](const ExploreStart &from, const Recipe *r, PlayOptions o, StateTrace &trace) {
        auto before = o.before_frame;
        auto after = o.after_frames;
        o.before_frame = [&, before](uint32_t f) {
            if (f == 0)
                calls_log.clear();
            else
                calls_log.end_frame();
            if (before)
                before(f);
        };
        o.after_frames = [&, after] {
            calls_log.end_frame();
            if (after)
                after();
        };
        auto run = play_variant(rig, from, r, o);
        trace = {};
        for (auto &[entry, n] : calls_log.frames_run())
            trace.calls[entry] = uint32_t(n);
        return run;
    };

    // --again DIR: does a kept find do it again (#124)? Each candidate of an exploration from this moment: its own
    // run, its recipe played afresh, and what it had changed in the ROM by the end put in from the start.
    if (!again_dir.empty())
    {
        std::string why_not;
        auto found = decode_exploration(read_file(fs::path(again_dir) / "candidates.json").value_or(""), why_not);
        if (!found)
        {
            fprintf(stderr, "couldn't read %s: %s\n", again_dir.c_str(), why_not.c_str());
            return 1;
        }
        StateTrace trace;
        PlayOptions o;
        o.keep = strip_frames;
        for (auto &c : found->candidates)
        {
            auto it = decode_moment(read_file(fs::path(again_dir) / c.moment_file).value_or(""), why_not);
            if (!it || stop_asked)
                continue;
            ExploreStart own = start_from(*it, window);
            own.replay = std::make_shared<Moment>(*it);
            growing = true;
            auto run = traced(own, nullptr, o, trace);
            growing = false;
            auto was = sign_of(run.kept, control.kept);
            auto dice = traced(start, &c.recipe, o, trace);
            std::vector<uint8_t> its_use(size, 0);
            {
                core_access.watch_rom_use(its_use);
                growing = true;
                traced(own, nullptr, o, trace);
                growing = false;
                core_access.watch_rom_use({});
            }
            auto exact = exact_recipe(c.recipe, *it, clean, all_flags, where, bodies, [&](uint32_t at) { return bool(its_use[at]); });
            const Recipe &fixed = exact.recipe;
            size_t elsewhere = 0;
            auto still = traced(start, &fixed, o, trace);
            if (!out_dir.empty()) // the three, for looking at
            {
                std::error_code ec;
                fs::create_directories(out_dir, ec);
                auto strip = [&](const RunRecord &r, const char *which) {
                    headless::write_png((fs::path(out_dir) / (std::to_string(c.id + 1) + "-" + which + ".png")).string(), headless::strip_of(r.kept));
                };
                strip(run, "1find"), strip(dice, "2dice"), strip(still, "3exact");
            }
            auto like = [&](const RunRecord &r) { return !r.crashed && looks_like(was, sign_of(r.kept, control.kept)); };
            printf("again    %-6s %u own %d dice %d%s fixed %d%s rom %zu unused %zu changes %zu%.0zu\n", family_name(c.family), c.id + 1, !run.crashed, like(dice), dice.crashed ? "X" : "",
                   like(still), still.crashed ? "X" : "", exact.written, exact.unused, fixed.changes.size() - c.recipe.changes.size(), elsewhere);
        }
        return 0;
    }

    // Normal play (#82): the control again, 16 natural runs (one press shifted, dropped or
    // added: placebos) whose calls, pictures and code set normal play's range, then 20 more
    // placebos measured against it like variants: the most they reach is normal play's best.
    const int kNatural = 16, kBar = 20, kNormal = 1 + kNatural + kBar;
    // #84: after those, one more placebo every kPlaceboEvery tries keeps steadying the bars.
    // SNES9X_EXPLORE_PLACEBO_EVERY overrides it, 0 for none (for measuring).
    const uint32_t kPlaceboEvery =
        getenv("SNES9X_EXPLORE_PLACEBO_EVERY") ? uint32_t(atoi(getenv("SNES9X_EXPLORE_PLACEBO_EVERY"))) : 20;
    Envelope envelope;
    NormalBest normal;
    auto placebo = [&](int i) {
        ExploreStart p = start;
        p.pads = perturb(start.pads, seed + 0x5EED + uint64_t(i));
        return p;
    };
    {
        StateTrace trace;
        PlayOptions learn;
        learn.keep_learning = true; // code normal play runs isn't new
        int done = 0;
        for (int i = 0; i <= kNatural && !stop_asked; i++)
        {
            auto run = traced(i == 0 ? start : placebo(i), nullptr, learn, trace);
            if (!run.crashed) // a placebo that crashes isn't normal play
                envelope.add(run, trace);
            printf("normal %d %d\n", ++done, kNormal);
        }
        envelope.finish({});
        for (int i = 0; i < kBar && !stop_asked; i++)
        {
            auto run = traced(placebo(100 + i), nullptr, {}, trace);
            normal.add(score_run(run, control), envelope.measure(run, trace));
            printf("normal %d %d\n", ++done, kNormal);
        }
        normal.runs = uint32_t(done);
        printf("normal best %.3f %u %u %u\n", normal.score, normal.new_functions, normal.silenced, normal.new_code);
    }

    if (stop_asked)
    {
        printf("done stopped before it had tried anything: nothing was saved\n");
        return 0;
    }

    // Where it goes.
    Exploration e;
    e.game = game;
    if (knows.parent)
    {
        std::string like = knows.parent->name;
        if (like.starts_with("Explored "))
            like = like.substr(9);
        e.moment = "More like " + like;
        e.like = like;
    }
    else
        e.moment = moment->name.empty() ? fs::path(argv[2]).stem().string() : moment->name;
    e.name = e.moment + " " + local_time("%d %b %H.%M");
    e.made_by = user;
    e.made_at = local_time("%Y-%m-%d %H:%M:%S");
    e.window = window;
    e.normal = normal;
    fs::path dir;
    if (!out_dir.empty())
    {
        dir = out_dir;
        std::error_code ec;
        fs::create_directories(dir, ec);
    }
    else
    {
        auto made = Library(library_root).new_exploration_dir(game, e.name);
        if (!made.error.empty())
        {
            fprintf(stderr, "%s\n", made.error.c_str());
            return 1;
        }
        dir = made.path;
    }
    headless::write_png((dir / "control.png").string(), headless::strip_of(control.kept));
    printf("folder   %s\n", dir.string().c_str());

    recorder.set_config({ .keyframe_every = 1u << 30, .keyframes = 1, .lead = 0 });
    auto began = std::chrono::steady_clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(); };
    double last_write = 0;
    // Each try's score and signals, to judge them all again when the bars rise (#84).
    std::vector<std::pair<RunScore, Signals>> measured;
    auto save = [&](bool final) {
        e.seconds = elapsed();
        e.finished = final && !stop_asked;
        for (size_t i = 0; i < e.tried.size() && i < measured.size(); i++) // against the bars as they are now
            e.tried[i].find = float(judge(measured[i].first, measured[i].second, normal).find);
        for (size_t i = 0; i < e.candidates.size(); i++)
            e.candidates[i].rank = uint32_t(i + 1);
        write_file(dir / "candidates.json", encode_exploration(e));
        if (final)
            write_file(dir / "gallery.html", gallery_html(e, [&](const std::string &f) { return read_file(dir / f); }));
        last_write = elapsed();
    };
    save(false);

    std::map<uint32_t, EndState> ends; // each candidate's run as it ended, for the check
    std::map<uint32_t, RunSign> signs; // and what it looked like
    const bool same_again = getenv("SNES9X_EXPLORE_SAME_AGAIN") != nullptr; // for measuring: look-alikes too, as before #121
    auto drop = [&](const Candidate &gone) {
        std::error_code ec;
        fs::remove(dir / gone.moment_file, ec);
        fs::remove(dir / gone.strip_file, ec);
        fs::remove(dir / (fs::path(gone.moment_file).stem().string() + ".json"), ec);
        ends.erase(gone.id), signs.erase(gone.id);
    };
    // A placebo between the variants: judged against the bars so far, then one of them. When a
    // bar rises, every candidate is judged again and those no longer past it leave.
    auto later_placebo = [&] {
        StateTrace trace;
        auto run = traced(placebo(1000 + int(normal.later)), nullptr, {}, trace);
        auto s = score_run(run, control);
        auto g = envelope.measure(run, trace);
        bool kept = judge(s, g, normal).kept;
        normal.later++;
        normal.later_kept += kept;
        if (normal.add(s, g))
        {
            for (auto &c : e.candidates)
                c.verdict = judge(c.score, c.measured, normal);
            for (auto &c : e.candidates)
                if (!c.verdict.kept)
                    drop(c);
            std::erase_if(e.candidates, [](const Candidate &c) { return !c.verdict.kept; });
            std::stable_sort(e.candidates.begin(), e.candidates.end(),
                             [](const Candidate &a, const Candidate &b) { return a.verdict.find > b.verdict.find; });
        }
        e.normal = normal;
        printf("placebo %u %u%s\n", normal.later, normal.later_kept, kept ? " kept" : "");
    };
    const uint32_t batch = 50;
    uint32_t tried = 0;
    // Finding why a candidate's moment drifts (#86). SNES9X_EXPLORE_ONLY=567,399 plays only those
    // tries (the numbers in the candidates' file names) and keeps them whatever their verdict.
    // SNES9X_EXPLORE_DIAG=1 checks every candidate's moment not drawn as well; with
    // SNES9X_EXPLORE_ONLY it also remembers each frame of the runs and, when a moment doesn't
    // play back exactly, says the first frame it drifts and which of the core's state differs.
    std::set<uint32_t> only;
    if (const char *v = getenv("SNES9X_EXPLORE_ONLY"))
        for (std::stringstream ss(v); ss.good();)
        {
            std::string n;
            std::getline(ss, n, ',');
            if (!n.empty())
                only.insert(uint32_t(std::stoul(n)) - 1);
        }
    const bool diag = getenv("SNES9X_EXPLORE_DIAG") != nullptr;
    struct Live
    {
        std::map<uint64_t, uint64_t> hash;                                        // each frame's start
        std::map<uint64_t, std::map<std::string, std::vector<uint8_t>>> globals; // at each keyframe
        std::map<uint64_t, std::vector<uint8_t>> state; // each frame's start (with SNES9X_EXPLORE_ONLY: 800 KB each)
    };
    std::map<uint32_t, Live> lives; // the candidates'

    auto enough = [&] {
        return stop_asked || (variants >= 0 && long(tried) >= variants) || (minutes > 0 && elapsed() >= minutes * 60);
    };
    for (uint32_t b = 0; !enough(); b++)
    {
        knows.best.clear();
        for (auto &c : e.candidates)
            if (knows.best.size() < 12)
                knows.best.push_back(c.recipe);
        auto vs = make_variants(knows, rom, batch, seed + uint64_t(b) * 0x9E3779B97F4A7C15ULL, window);
        for (auto &v : vs)
        {
            if (enough())
                break;
            v.id = tried;
            if (!only.empty() && !only.count(v.id))
            {
                tried++;
                continue;
            }
            v.recipe.name = std::string("Explored ") + family_name(v.family) + " " + std::to_string(v.id + 1);
            recorder.reset();
            std::optional<Moment> kept_moment;
            EndState end;
            PlayOptions o;
            o.keep = strip_frames;
            Live live;
            o.before_frame = [&](uint32_t) {
                recorder.before_frame(core_access, memory, clean, core_access.timeline());
                if (!diag || only.empty())
                    return;
                uint64_t at = recorder.frames_begun() - 1;
                live.hash[at] = headless::state_hash(memory);
                if (at % recorder.config().keyframe_every == 0)
                    live.globals[at] = headless::core_globals();
                live.state[at] = core_access.save_state();
            };
            o.after_frames = [&] {
                kept_moment = recorder.take();
                end.state = core_access.save_state();
                end.rom.clear();
                for (uint32_t i = 0; i < size; i++)
                    if (uint8_t v = memory.read(Target::ROM, i); v != clean[i])
                        end.rom.emplace_back(i, v);
            };
            StateTrace trace;
            Recipe added = v.recipe;
            if (knows.parent) // the find's own are in its writes
            {
                added.rules.clear();
                added.changes.erase(added.changes.begin(), added.changes.begin() + long(std::min(added.changes.size(), knows.parent->changes.size())));
            }
            auto run = traced(start, &added, o, trace);
            auto s = score_run(run, control);
            std::vector<AddressRange> own;
            for (auto &rule : v.recipe.rules)
                own.push_back(rule.range);
            std::vector<uint32_t> own_functions;
            for (auto &c : v.recipe.changes)
            {
                own_functions.push_back(c.function);
                if (auto other = stands_in(c, functions, where))
                    own_functions.push_back(*other);
            }
            auto g = envelope.measure(run, trace, own, own_functions);
            auto verdict = judge(s, g, normal);
            measured.push_back({ s, g });
            tried++;
            auto &f = e.families[size_t(v.family)];
            f.runs++;
            f.alive += s.alive;
            f.visible += s.alive && s.different >= kVisible;
            e.variants = tried;
            e.alive += s.alive;
            e.visible += s.alive && s.different >= kVisible;
            e.tried.push_back({ v.family,
                                !s.alive                    ? Tried::Stopped
                                : s.different >= kVisible   ? Tried::Visible
                                                            : Tried::Unchanged,
                                float(s.score), float(verdict.find) });
            bool worth = (verdict.kept || !only.empty()) && kept_moment &&
                         (e.candidates.size() < keep || verdict.find > e.candidates.back().verdict.find);
            // One of each: of finds that look alike the best stays, or a grown one would sit beside its parents (#121).
            RunSign looks;
            if (worth && only.empty() && !same_again)
            {
                looks = sign_of(run.kept, control.kept);
                for (auto &c : e.candidates)
                    if (c.verdict.find >= verdict.find && looks_like(signs[c.id], looks))
                        worth = false;
                if (worth)
                    std::erase_if(e.candidates, [&](const Candidate &c) {
                        bool gone = looks_like(signs[c.id], looks);
                        if (gone)
                            drop(c);
                        return gone;
                    });
            }
            if (worth)
            {
                signs[v.id] = std::move(looks);
                for (auto &ch : v.recipe.changes)
                    if (ch.kind != ChangeKind::Data)
                        picker.was_new({ WhatIf::Line, ch });
                Candidate c;
                c.id = v.id;
                c.family = v.family;
                c.what = v.what;
                c.recipe = v.recipe;
                c.score = s;
                c.measured = g;
                c.verdict = verdict;
                std::string stem = std::to_string(v.id + 1) + " " + family_name(v.family);
                c.moment_file = stem + ".s9xmoment";
                c.strip_file = stem + ".png";
                Moment &m = *kept_moment;
                m.name = v.recipe.name + " (from " + e.moment + ")";
                m.game = game;
                m.recipe = write_recipe(v.recipe);
                m.recipe_name = v.recipe.name;
                m.seed = v.recipe.seed;
                m.triggers = triggers_of(v.recipe, moment->triggers);
                m.made_by = user + " (explorer)";
                m.made_at = e.made_at;
                write_file(dir / c.moment_file, encode_moment(m));
                write_file(dir / (stem + ".json"), write_recipe(v.recipe));
                headless::write_png((dir / c.strip_file).string(), headless::strip_of(run.kept));
                auto at = std::upper_bound(e.candidates.begin(), e.candidates.end(), verdict.find,
                                           [](double v, const Candidate &x) { return v > x.verdict.find; });
                ends[c.id] = std::move(end);
                if (diag && !only.empty())
                    lives[c.id] = std::move(live);
                e.candidates.insert(at, std::move(c));
                if (e.candidates.size() > keep)
                {
                    drop(e.candidates.back());
                    e.candidates.pop_back();
                }
            }
            if (kPlaceboEvery && tried % kPlaceboEvery == 0)
                later_placebo();
            if (tried % 10 == 0 || worth)
                printf("progress %u %u %u %.3f\n", tried, e.alive, e.visible,
                       e.candidates.empty() ? 0.0 : e.candidates.front().verdict.find);
            if (elapsed() - last_write >= 30)
                save(false);
        }
    }
    growing = false;
    tracer.stop();
    // Where a moment that doesn't play back exactly starts to drift from its run (#86).
    auto diagnose = [&](const Moment &m, Live &live) {
        core_access.begin_unseen();
        player.start(m, core_access, memory, clean);
        for (size_t f = 0;; f++)
        {
            if (!player.before_frame(core_access, memory))
            {
                printf("diag     every frame's start matches the run; only the end differs\n");
                break;
            }
            uint64_t at = m.from + f;
            if (f == 0)
            {
                if (auto g = live.globals.find(at); g != live.globals.end())
                {
                    printf("diag     globals at the keyframe (frame %llu), run/playback:\n", (unsigned long long)at);
                    headless::print_globals_diff(g->second, headless::core_globals());
                }
                else
                    printf("diag     no globals kept at the keyframe (frame %llu)\n", (unsigned long long)at);
            }
            auto h = live.hash.find(at);
            if (h == live.hash.end() || h->second != headless::state_hash(memory))
            {
                printf("diag     drifts at frame %zu of %zu (run frame %llu): %s; %zu writes before, %zu during\n", f,
                       m.frames.size(), (unsigned long long)at, h == live.hash.end() ? "no hash" : "memory differs",
                       m.frames[f].before.size(), m.frames[f].during.size());
                if (f > 0)
                    printf("diag     the frame before: %zu before, %zu during, pads %04X\n", m.frames[f - 1].before.size(),
                           m.frames[f - 1].during.size(), m.frames[f - 1].pads[0]);
                if (auto st = live.state.find(at); st != live.state.end())
                    headless::print_state_diff(st->second, core_access.save_state());
                break;
            }
            core_access.run_unseen_frame(true);
        }
        player.stop();
        core_access.end_unseen();
    };
    save(true); // before the check, which takes a while: the app quitting doesn't wait for it
    // Every candidate's moment plays back to exactly its run (#47's check).
    size_t exact = 0;
    double check_ms = 0, plain_ms = 0;
    size_t drawn_checks = 0;
    for (auto &c : e.candidates)
    {
        auto file = read_file(dir / c.moment_file);
        std::string why;
        auto m = file ? decode_moment(*file, why) : std::nullopt;
        if (!m)
            continue;
        // "Now" is the run's end: its state, and its ROM.
        auto &end = ends[c.id];
        core_access.load_state(end.state);
        rom.restore_clean();
        for (auto [o, v] : end.rom)
            rom.write_at_start(Target::ROM, o, v);
        // Not drawn, and drawn when that drifts (#86: a corrupted game can read what only drawing sets).
        auto check = check_moment(*m, player, core_access, memory, clean);
        check_ms += check.ms;
        drawn_checks += check.drawn;
        if (diag)
        {
            core_access.load_state(end.state);
            CheckHooks only_plain;
            only_plain.redraw = false;
            auto plain = check_moment(*m, player, core_access, memory, clean, only_plain);
            plain_ms += plain.ms;
            printf("diag     %s: %s, not drawn %s\n", c.moment_file.c_str(),
                   check.exact ? (check.drawn ? "exact drawn" : "exact") : "drifts", plain.exact ? "exact" : "drifts");
            core_access.load_state(end.state);
        }
        exact += check.exact;
        c.exact = check.exact;
        if (!check.exact)
            printf("check    %s: %s\n", c.moment_file.c_str(), check.text.c_str());
        if (diag && !check.exact && lives.count(c.id))
            diagnose(*m, lives[c.id]);
    }
    printf("check    %zu of %zu candidates' moments play back exactly (%zu drawn; %.1f s%s)\n", exact,
           e.candidates.size(), drawn_checks, check_ms / 1000,
           diag ? (", only not drawn " + std::to_string(int(plain_ms)) + " ms").c_str() : "");
    S9xCorruptFrameHook = nullptr;
    save(true);
    printf("done     %u variants in %.0f s: %u kept running, %u visibly changed; %zu candidates in %s\n", e.variants,
           e.seconds, e.alive, e.visible, e.candidates.size(), dir.string().c_str());
    return 0;
}
