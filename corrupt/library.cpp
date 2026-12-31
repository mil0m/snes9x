#include "library.h"

#include <map>
#include "rule_text.h"

#include <algorithm>
#include <functional>
#include <cctype>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace corrupt
{

namespace
{

std::optional<std::string> read_file(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return std::nullopt;
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// This person's own file that doesn't load (cut short, a merge's conflict marks, a newer
// version): the next save would write over it, so it is moved out of the way first, under a
// name nothing loads. What to tell the player about it.
std::string set_aside(const fs::path &path)
{
    std::string name = "damaged-" + path.filename().string();
    std::error_code ec;
    for (int n = 2; fs::exists(path.parent_path() / name, ec); n++)
        name = "damaged-" + std::to_string(n) + "-" + path.filename().string();
    fs::rename(path, path.parent_path() / name, ec);
    return ec ? std::string() : " (kept as " + name + ")";
}

} // namespace

std::string clean_title(const std::string &raw)
{
    std::string out = raw;
    for (auto &c : out)
        if (uint8_t(c) < 0x20 || uint8_t(c) >= 0x7F)
            c = '_';
    return out;
}

std::string game_folder_name(const std::string &title, const std::string &sha256_hex)
{
    std::string clean;
    for (unsigned char c : title)
    {
        bool hostile = c < 0x20 || c >= 0x7F || std::string_view("/\\:*?\"<>|").find(char(c)) != std::string_view::npos;
        char out = hostile ? '_' : char(c);
        if (out == ' ' && (clean.empty() || clean.back() == ' '))
            continue;
        clean += out;
    }
    while (!clean.empty() && clean.back() == ' ')
        clean.pop_back();
    if (clean.empty())
        clean = "Unknown game";

    std::string hash = sha256_hex.substr(0, 8);
    std::transform(hash.begin(), hash.end(), hash.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return clean + " [" + hash + "]";
}

std::string recipe_file_stem(const std::string &recipe_name)
{
    std::string stem;
    for (unsigned char c : recipe_name)
    {
        if (std::isalnum(c) && c < 0x80)
            stem += char(std::tolower(c));
        else if (!stem.empty() && stem.back() != '-')
            stem += '-';
    }
    while (!stem.empty() && stem.back() == '-')
        stem.pop_back();
    return stem.empty() ? "recipe" : stem;
}

bool is_sync_leftover(const std::string &file_name)
{
    return file_name.find(".sync-conflict-") != std::string::npos || file_name.rfind(".syncthing.", 0) == 0 ||
           file_name.rfind("~syncthing~", 0) == 0 || file_name == ".stfolder" || file_name == ".stignore" ||
           file_name == ".stversions";
}

std::string write_file_atomic(const fs::path &path, const std::string &contents)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec)
        return "couldn't create " + path.parent_path().string() + ": " + ec.message();

    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return "couldn't write " + tmp.string();
        out << contents;
        if (!out.flush())
            return "couldn't write " + tmp.string();
    }
    fs::rename(tmp, path, ec);
    if (ec)
    {
        fs::remove(tmp);
        return "couldn't save " + path.string() + ": " + ec.message();
    }
    return {};
}

fs::path Library::game_dir(const GameId &game) const
{
    return root / game_folder_name(game.title, game.sha256);
}

std::string Library::ensure_game_dir(const GameId &game) const
{
    auto ignore = game_dir(game) / ".gitignore";
    if (fs::exists(ignore))
        return {};
    return write_file_atomic(ignore, "# Save backups are personal and stay out of the shared library.\nsave-backups/\n");
}

fs::path Library::backup_dir(const GameId &game) const
{
    ensure_game_dir(game);
    auto dir = game_dir(game) / "save-backups";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir;
}

fs::path Library::journal_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("journal." + recipe_file_stem(user) + ".jsonl");
}

fs::path Library::crash_map_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("crashmap." + recipe_file_stem(user) + ".json");
}

CrashMaps Library::load_crash_maps(const GameId &game, const std::string &user) const
{
    CrashMaps out;
    bool mended = false;
    std::error_code ec;
    auto mine = crash_map_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("crashmap.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        auto parsed = text ? parse_crash_map(*text) : CrashMapParse{ {}, { "couldn't read it" } };
        // What could be read still counts: one odd block doesn't lose the rest.
        if (!parsed.errors.empty())
        {
            out.errors.push_back(name + ": " + parsed.errors.front() + (name == mine ? set_aside(entry.path()) : ""));
            mended |= name == mine && !parsed.map.empty();
        }
        (name == mine ? out.mine : out.others).merge(parsed.map);
    }
    if (mended) // the file set aside is the whole; what could be read of it goes on
        save_crash_map(game, user, out.mine);
    return out;
}

std::string Library::save_crash_map(const GameId &game, const std::string &user, const CrashMap &map) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(crash_map_path(game, user), crash_map_json(map));
}

fs::path Library::code_map_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("codemap." + recipe_file_stem(user) + ".bin");
}

CodeMaps Library::load_code_maps(const GameId &game, const std::string &user, size_t rom_size) const
{
    CodeMaps out;
    out.mine = CodeMap(rom_size);
    out.others = CodeMap(rom_size);
    std::error_code ec;
    auto mine = code_map_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("codemap.", 0) != 0 || entry.path().extension() != ".bin" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        std::string error;
        auto map = text ? decode_code_map(*text, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        else if (map && map->size() != rom_size)
            error = "made for a ROM of " + std::to_string(map->size()) + " bytes";
        if (!error.empty())
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(entry.path()) : ""));
            continue;
        }
        (name == mine ? out.mine : out.others).merge(*map);
    }
    return out;
}

std::string Library::save_code_map(const GameId &game, const std::string &user, const CodeMap &map) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(code_map_path(game, user), encode_code_map(map));
}

fs::path Library::script_log_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("scripts." + recipe_file_stem(user) + ".json");
}

ScriptLogs Library::load_script_logs(const GameId &game, const std::string &user, size_t rom_size,
                                     uint32_t rom_crc) const
{
    ScriptLogs out;
    std::error_code ec;
    auto mine = script_log_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("scripts.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        std::string error;
        auto log = text ? decode_script_log(*text, rom_size, rom_crc, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        if (!log)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(entry.path()) : ""));
            continue;
        }
        (name == mine ? out.mine : out.others).merge(*log);
    }
    return out;
}

std::string Library::save_script_log(const GameId &game, const std::string &user, const ScriptLog &log,
                                     size_t rom_size, uint32_t rom_crc) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(script_log_path(game, user), encode_script_log(log, rom_size, rom_crc));
}

fs::path Library::state_log_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("states." + recipe_file_stem(user) + ".json");
}

StateLogs Library::load_state_logs(const GameId &game, const std::string &user, size_t rom_size,
                                     uint32_t rom_crc) const
{
    StateLogs out;
    std::error_code ec;
    auto mine = state_log_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("states.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        std::string error;
        auto log = text ? decode_state_log(*text, rom_size, rom_crc, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        if (!log)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(entry.path()) : ""));
            continue;
        }
        (name == mine ? out.mine : out.others).merge(*log);
    }
    return out;
}

std::string Library::save_state_log(const GameId &game, const std::string &user, const StateLog &log,
                                     size_t rom_size, uint32_t rom_crc) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(state_log_path(game, user), encode_state_log(log, rom_size, rom_crc));
}

fs::path Library::jump_log_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("jumps." + recipe_file_stem(user) + ".json");
}

JumpLogs Library::load_jump_logs(const GameId &game, const std::string &user, size_t rom_size) const
{
    JumpLogs out;
    std::error_code ec;
    auto mine = jump_log_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("jumps.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        std::string error;
        auto log = text ? decode_jump_log(*text, rom_size, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        if (!log)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(entry.path()) : ""));
            continue;
        }
        (name == mine ? out.mine : out.others).merge(*log);
    }
    return out;
}

std::string Library::save_jump_log(const GameId &game, const std::string &user, const JumpLog &log, size_t rom_size) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(jump_log_path(game, user), encode_jump_log(log, rom_size));
}

fs::path Library::call_log_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("calls." + recipe_file_stem(user) + ".json");
}

CallLogs Library::load_call_logs(const GameId &game, const std::string &user, size_t rom_size) const
{
    CallLogs out;
    std::error_code ec;
    auto mine = call_log_path(game, user).filename().string();
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("calls.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        auto text = read_file(entry.path());
        std::string error;
        auto log = text ? decode_call_log(*text, rom_size, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        if (!log)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(entry.path()) : ""));
            continue;
        }
        (name == mine ? out.mine : out.others).merge(*log);
    }
    return out;
}

std::string Library::save_call_log(const GameId &game, const std::string &user, const CallLog &log, size_t rom_size) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(call_log_path(game, user), encode_call_log(log, rom_size));
}

fs::path Library::names_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("names." + recipe_file_stem(user) + ".json");
}

FunctionNames Library::load_names(const GameId &game, const std::string &user) const
{
    FunctionNames out;
    std::error_code ec;
    auto mine = names_path(game, user).filename().string();
    std::vector<fs::path> files;
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("names.", 0) == 0 && entry.path().extension() == ".json" && !is_sync_leftover(name))
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end()); // the same order on every machine
    for (auto &path : files)
    {
        auto name = path.filename().string();
        auto text = read_file(path);
        std::string error;
        auto names = text ? decode_names(*text, error) : std::nullopt;
        if (!text)
            error = "couldn't read it";
        if (!names)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(path) : ""));
            continue;
        }
        if (name == mine)
            out.mine = std::move(*names);
        else
        {
            std::string who = name.substr(6, name.size() - 6 - 5); // names.<who>.json
            for (auto &[entry, n] : *names)
                out.others[entry].push_back({ who, n });
        }
    }
    return out;
}

std::string Library::save_names(const GameId &game, const std::string &user, const NameList &names) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(names_path(game, user), encode_names(names));
}

fs::path Library::knobs_path(const GameId &game, const std::string &user) const
{
    return game_dir(game) / ("knobs." + recipe_file_stem(user) + ".json");
}

GameKnobs Library::load_knobs(const GameId &game, const std::string &user, std::span<const uint8_t> clean) const
{
    GameKnobs out;
    std::error_code ec;
    auto mine = knobs_path(game, user).filename().string();
    std::vector<fs::path> files;
    for (auto &entry : fs::directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (name.rfind("knobs.", 0) == 0 && entry.path().extension() == ".json" && !is_sync_leftover(name))
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end()); // the same order on every machine
    for (auto &path : files)
    {
        auto name = path.filename().string();
        auto text = read_file(path);
        std::string error = "couldn't read it";
        size_t unread = 0;
        auto knobs = text ? decode_knobs(*text, error, &unread) : std::nullopt;
        if (!knobs)
        {
            out.errors.push_back(name + ": " + error + (name == mine ? set_aside(path) : ""));
            continue;
        }
        if (unread) // the next save writes the rest: yours is kept as it was beside
            out.errors.push_back(name + ": " + std::to_string(unread) + " of its knobs couldn't be read" + (name == mine ? set_aside(path) : ""));
        if (name == mine)
            std::copy_if(knobs->begin(), knobs->end(), std::back_inserter(out.elsewhere), [&](const Knob &k) { return !fits(k, clean); });
        std::erase_if(*knobs, [&](const Knob &k) { return !fits(k, clean); });
        if (name == mine)
        {
            out.mine = std::move(*knobs);
            if (unread) // the file is gone from its place: what could be read goes back there
            {
                auto keep = out.mine;
                keep.insert(keep.end(), out.elsewhere.begin(), out.elsewhere.end());
                write_file_atomic(path, encode_knobs(keep));
            }
        }
        else
            out.others.push_back({ name.substr(6, name.size() - 6 - 5), std::move(*knobs) }); // knobs.<who>.json
    }
    return out;
}

std::string Library::save_knobs(const GameId &game, const std::string &user, const std::vector<Knob> &knobs) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(knobs_path(game, user), encode_knobs(knobs));
}

namespace
{

// "name:size:time;" for each file `pick` accepts in `dir`, in name order.
std::string stamp_of(const fs::path &dir, const std::function<bool(const std::string &)> &pick)
{
    std::vector<std::string> parts;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(dir, ec))
    {
        auto name = entry.path().filename().string();
        if (!entry.is_regular_file() || is_sync_leftover(name) || !pick(name))
            continue;
        std::error_code e2;
        auto size = entry.file_size(e2);
        auto time = entry.last_write_time(e2).time_since_epoch().count();
        parts.push_back(name + ":" + std::to_string((unsigned long long)size) + ":" + std::to_string((long long)time) + ";");
    }
    std::sort(parts.begin(), parts.end());
    std::string out;
    for (auto &p : parts)
        out += p;
    return out;
}

} // namespace

std::vector<std::string> Library::conflict_copies(const GameId &game) const
{
    std::vector<std::string> out;
    std::error_code ec;
    for (auto &entry : fs::recursive_directory_iterator(game_dir(game), ec))
    {
        auto name = entry.path().filename().string();
        if (entry.is_regular_file() && name.find(".sync-conflict-") != std::string::npos)
            out.push_back(fs::relative(entry.path(), game_dir(game)).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string Library::others_stamp(const GameId &game, const std::string &user) const
{
    std::string me = "." + recipe_file_stem(user) + ".";
    return stamp_of(game_dir(game), [&](const std::string &name) {
        for (auto prefix : { "crashmap.", "codemap.", "jumps.", "calls.", "scripts.", "states.", "names.", "knobs." })
            if (name.rfind(prefix, 0) == 0)
                return name.find(me) != std::string(prefix).size() - 1;
        return false;
    });
}

std::string Library::recipes_stamp(const GameId &game) const
{
    return stamp_of(game_dir(game) / "recipes", [](const std::string &name) {
        return name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0;
    });
}

std::vector<Library::Player> Library::players(const GameId &game) const
{
    std::map<std::string, Player> by_name;
    std::error_code ec;
    for (auto &file : fs::directory_iterator(game_dir(game), ec))
    {
        if (!file.is_regular_file(ec))
            continue;
        auto name = file.path().filename().string();
        if (is_sync_leftover(name))
            continue;
        for (auto prefix : { "crashmap.", "codemap.", "jumps.", "calls.", "scripts.", "states.", "names.", "journal." })
        {
            std::string pre = prefix;
            auto last_dot = name.rfind('.');
            if (name.rfind(pre, 0) != 0 || last_dot == std::string::npos || last_dot <= pre.size())
                continue;
            auto who = name.substr(pre.size(), last_dot - pre.size());
            auto &p = by_name[who];
            p.who = who;
            p.files++;
            auto time = file.last_write_time(ec);
            if (!ec && (p.files == 1 || time > p.newest))
                p.newest = time;
            break;
        }
    }
    std::vector<Player> out;
    for (auto &[name, p] : by_name)
        out.push_back(p);
    return out;
}

std::vector<RecipeEntry> Library::list_recipes(const GameId &game) const
{
    std::vector<RecipeEntry> entries;
    auto dir = game_dir(game) / "recipes";
    std::error_code ec;
    if (!fs::is_directory(dir, ec))
        return entries;

    std::vector<std::string> region_errors;
    auto regions = load_regions(game, region_errors);

    for (auto &file : fs::directory_iterator(dir, ec))
    {
        if (!file.is_regular_file() || file.path().extension() != ".json" ||
            is_sync_leftover(file.path().filename().string()))
            continue;

        RecipeEntry entry;
        entry.path = file.path();
        entry.name = file.path().stem().string();

        auto text = read_file(file.path());
        if (!text)
            entry.errors.push_back("couldn't read the file");
        else
        {
            auto parsed = parse_recipe(*text, regions);
            entry.errors = parsed.errors;
            if (parsed.recipe)
            {
                if (!parsed.recipe->name.empty())
                    entry.name = parsed.recipe->name;
                entry.sha_mismatch = !parsed.recipe->game.sha256.empty() && !game.sha256.empty() &&
                                     parsed.recipe->game.sha256 != game.sha256;
                entry.recipe = std::move(parsed.recipe);
            }
        }
        entries.push_back(std::move(entry));
    }

    std::sort(entries.begin(), entries.end(), [](const RecipeEntry &a, const RecipeEntry &b) { return a.name < b.name; });
    return entries;
}

SaveResult Library::save_recipe(const GameId &game, const Recipe &recipe) const
{
    SaveResult result;
    if (auto err = ensure_game_dir(game); !err.empty())
    {
        result.error = err;
        return result;
    }
    result.path = game_dir(game) / "recipes" / (recipe_file_stem(recipe.name) + ".json");
    result.error = write_file_atomic(result.path, write_recipe(recipe));
    return result;
}

fs::path Library::explored_dir(const GameId &game) const
{
    return game_dir(game) / "explored";
}

std::vector<Library::ExplorationEntry> Library::list_explorations(const GameId &game, std::vector<std::string> *errors) const
{
    return explorations_in(explored_dir(game), errors);
}

std::vector<Library::ExplorationEntry> Library::explorations_in(const fs::path &explored, std::vector<std::string> *errors)
{
    std::vector<ExplorationEntry> out;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(explored, ec))
    {
        if (!entry.is_directory() || is_sync_leftover(entry.path().filename().string()))
            continue;
        auto text = read_file(entry.path() / "candidates.json");
        if (!text)
            continue; // just begun: nothing written yet
        std::string error;
        if (auto e = decode_exploration(*text, error))
            out.push_back({ entry.path(), std::move(*e), load_ratings(entry.path(), errors) });
        else if (errors)
            errors->push_back(entry.path().filename().string() + ": " + error);
    }
    std::sort(out.begin(), out.end(), [](const ExplorationEntry &a, const ExplorationEntry &b) {
        return a.exploration.made_at != b.exploration.made_at ? a.exploration.made_at > b.exploration.made_at
                                                              : a.dir.filename() < b.dir.filename();
    });
    return out;
}

SaveResult Library::new_exploration_dir(const GameId &game, const std::string &name) const
{
    SaveResult result;
    if (auto err = ensure_game_dir(game); !err.empty())
    {
        result.error = err;
        return result;
    }
    std::string base;
    for (char c : name)
        base += (c == '/' || c == '\\' || c == ':') ? '-' : c;
    if (base.empty())
        base = "exploration";
    std::error_code ec;
    for (int n = 1; n < 1000; n++)
    {
        fs::path dir = explored_dir(game) / (n == 1 ? base : base + " " + std::to_string(n));
        if (fs::exists(dir, ec))
            continue;
        if (!fs::create_directories(dir, ec))
        {
            result.error = "Couldn't make " + dir.string() + ": " + ec.message();
            return result;
        }
        result.path = dir;
        return result;
    }
    result.error = "No free folder name for " + base;
    return result;
}

fs::path Library::ratings_path(const fs::path &dir, const std::string &user)
{
    return dir / ("ratings." + recipe_file_stem(user) + ".json");
}

PeoplesRatings Library::load_ratings(const fs::path &dir, std::vector<std::string> *errors)
{
    PeoplesRatings out;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(dir, ec))
    {
        std::string name = entry.path().filename().string();
        if (name.rfind("ratings.", 0) != 0 || entry.path().extension() != ".json" || is_sync_leftover(name))
            continue;
        std::string who = name.substr(8, name.size() - 8 - 5);
        auto text = read_file(entry.path());
        std::string error;
        if (auto r = text ? decode_ratings(*text, error) : std::nullopt)
            out[who] = std::move(*r);
        else if (errors)
            errors->push_back(name + ": " + (text ? error : std::string("can't be read")));
    }
    return out;
}

std::string Library::save_ratings(const fs::path &dir, const std::string &user, const Ratings &r)
{
    return write_file_atomic(ratings_path(dir, user), encode_ratings(r));
}

std::string Library::delete_exploration(const fs::path &dir) const
{
    std::error_code ec;
    if (!fs::exists(dir / "candidates.json", ec))
        return "That isn't an exploration's folder";
    fs::remove_all(dir, ec);
    return ec ? "Couldn't delete it: " + ec.message() : std::string();
}

fs::path Library::moments_dir(const GameId &game) const
{
    return game_dir(game) / "moments";
}

std::vector<MomentInfo> Library::list_moments(const GameId &game, std::vector<std::string> *errors) const
{
    std::vector<MomentInfo> out;
    std::error_code ec;
    for (auto &entry : fs::directory_iterator(moments_dir(game), ec))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".s9xmoment" ||
            is_sync_leftover(entry.path().filename().string()))
            continue;
        std::string error;
        if (auto info = read_moment_info(entry.path(), error))
            out.push_back(std::move(*info));
        else if (errors)
            errors->push_back(entry.path().filename().string() + ": " + error);
    }
    std::sort(out.begin(), out.end(), [](const MomentInfo &a, const MomentInfo &b) {
        return a.made_at != b.made_at ? a.made_at > b.made_at : a.path.filename() < b.path.filename();
    });
    return out;
}

namespace
{
// A file name for `name` in `dir` nobody has: "the-hud-eats-max", then "-2", "-3"...
fs::path free_moment_path(const fs::path &dir, const std::string &name, const fs::path &except = {})
{
    std::string stem = recipe_file_stem(name);
    if (stem == "recipe")
        stem = "moment";
    for (int i = 1;; i++)
    {
        auto path = dir / (stem + (i == 1 ? "" : "-" + std::to_string(i)) + ".s9xmoment");
        std::error_code ec;
        if (path == except || !fs::exists(path, ec))
            return path;
    }
}
} // namespace

SaveResult Library::save_moment(const GameId &game, const Moment &moment) const
{
    SaveResult result;
    if (auto err = ensure_game_dir(game); !err.empty())
    {
        result.error = err;
        return result;
    }
    result.path = free_moment_path(moments_dir(game), moment.name);
    result.error = write_file_atomic(result.path, encode_moment(moment));
    return result;
}

SaveResult Library::rename_moment(const fs::path &path, const std::string &name) const
{
    SaveResult result;
    auto bytes = read_file(path);
    std::string error;
    auto m = bytes ? decode_moment(*bytes, error) : std::nullopt;
    if (!m)
    {
        result.error = bytes ? "It can't be renamed: " + error : "It can't be read any more";
        return result;
    }
    m->name = name;
    result.path = free_moment_path(path.parent_path(), name, path);
    result.error = write_file_atomic(result.path, encode_moment(*m));
    if (result.error.empty() && result.path != path)
    {
        std::error_code ec;
        fs::remove(path, ec);
    }
    return result;
}

std::string Library::delete_moment(const fs::path &path) const
{
    std::error_code ec;
    if (!fs::remove(path, ec))
        return ec ? "It couldn't be deleted: " + ec.message() : "It was already gone";
    return {};
}

Regions Library::load_regions(const GameId &game, std::vector<std::string> &errors) const
{
    auto text = read_file(game_dir(game) / "regions.json");
    if (!text)
        return {};
    auto parsed = parse_regions(*text);
    errors.insert(errors.end(), parsed.errors.begin(), parsed.errors.end());
    return parsed.regions;
}

std::string Library::save_regions(const GameId &game, const Regions &regions) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(game_dir(game) / "regions.json", write_regions(regions));
}

namespace
{
// The file as it is, to change something in it and write it back. Everyone's, so it isn't written
// back when part of it couldn't be read (a merge's conflict marks, a newer version's kind of
// entry): that part would be gone for everyone. Empty: there is no file.
struct SharedText
{
    std::optional<std::string> text;
    std::string error;
};
SharedText shared_text(const fs::path &path)
{
    SharedText out{ read_file(path), {} };
    std::error_code ec;
    if (!out.text && fs::exists(path, ec))
        out.error = path.filename().string() + " can't be read, so it isn't changed";
    return out;
}
std::string unread_part(const char *file, const std::vector<std::string> &errors)
{
    return errors.empty() ? std::string()
                          : std::string("part of ") + file + " can't be read (" + errors.front() +
                                "), and saving would lose it: mend the file first";
}
} // namespace

RegionsResult Library::read_regions(const GameId &game, std::string &error) const
{
    auto file = shared_text(game_dir(game) / "regions.json");
    auto regions = file.text ? parse_regions(*file.text) : RegionsResult{};
    error = file.error.empty() ? unread_part("regions.json", regions.errors) : file.error;
    return regions;
}

TriggersResult Library::read_triggers(const GameId &game, std::string &error) const
{
    std::vector<std::string> ignored;
    auto file = shared_text(game_dir(game) / "triggers.json");
    auto triggers = file.text ? parse_triggers(*file.text, load_regions(game, ignored)) : TriggersResult{};
    error = file.error.empty() ? unread_part("triggers.json", triggers.errors) : file.error;
    return triggers;
}

std::string Library::write_regions_file(const GameId &game, const RegionsResult &regions) const
{
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    return write_file_atomic(game_dir(game) / "regions.json", write_regions(regions.regions, regions.notes));
}

std::string Library::set_region(const GameId &game, const std::string &name, const Region &where) const
{
    if (auto err = validate_region_name(name))
        return *err;
    LargestMemory nominal;
    if (auto err = validate_region(where, nominal))
        return *err;
    std::string error;
    auto regions = read_regions(game, error);
    if (!error.empty())
        return error;
    regions.regions[name] = where;
    return write_regions_file(game, regions);
}

MemoryTriggers Library::load_triggers(const GameId &game, std::vector<std::string> &errors) const
{
    auto text = read_file(game_dir(game) / "triggers.json");
    if (!text)
        return {};
    auto parsed = parse_triggers(*text, load_regions(game, errors));
    errors.insert(errors.end(), parsed.errors.begin(), parsed.errors.end());
    return parsed.triggers;
}

std::string Library::set_trigger(const GameId &game, const std::string &name, const MemoryTrigger &trigger) const
{
    if (auto err = validate_region_name(name))
        return "A trigger's name follows the rules of an area's: " + *err;
    LargestMemory nominal;
    if (auto err = validate_memory_trigger(trigger, nominal))
        return *err;
    if (auto err = ensure_game_dir(game); !err.empty())
        return err;
    std::string error;
    auto all = read_triggers(game, error);
    if (!error.empty())
        return error;
    all.triggers[name] = trigger;
    return write_file_atomic(game_dir(game) / "triggers.json", write_triggers(all.triggers, all.notes));
}

std::string Library::delete_trigger(const GameId &game, const std::string &name) const
{
    std::string error;
    auto all = read_triggers(game, error);
    if (!error.empty())
        return error;
    if (!all.triggers.erase(name))
        return "there's no trigger called '" + name + "'";
    all.notes.erase(name);
    return write_file_atomic(game_dir(game) / "triggers.json", write_triggers(all.triggers, all.notes));
}

std::vector<std::string> Library::recipes_using_trigger(const GameId &game, const std::string &name) const
{
    std::vector<std::string> out;
    for (auto &entry : list_recipes(game))
        if (entry.recipe && uses_trigger(*entry.recipe, name))
            out.push_back(entry.name);
    return out;
}

RegionChange Library::rename_trigger(const GameId &game, const std::string &from, const std::string &to) const
{
    RegionChange change;
    auto all = read_triggers(game, change.error);
    if (!change.error.empty())
        return change;
    auto it = all.triggers.find(from);
    if (auto err = validate_region_name(to))
        change.error = "A trigger's name follows the rules of an area's: " + *err;
    else if (it == all.triggers.end())
        change.error = "there's no trigger called '" + from + "'";
    else if (all.triggers.count(to))
        change.error = "there's already a trigger called '" + to + "'";
    if (!change.error.empty())
        return change;
    all.triggers[to] = it->second;
    all.triggers.erase(from);
    if (auto note = all.notes.find(from); note != all.notes.end())
    {
        all.notes[to] = note->second;
        all.notes.erase(from);
    }
    change.error = write_file_atomic(game_dir(game) / "triggers.json", write_triggers(all.triggers, all.notes));
    if (!change.error.empty())
        return change;
    for (auto &entry : list_recipes(game))
    {
        if (!entry.recipe || !uses_trigger(*entry.recipe, from))
            continue;
        Recipe recipe = *entry.recipe;
        rename_trigger_in(recipe, from, to);
        if (auto err = write_file_atomic(entry.path, write_recipe(recipe)); !err.empty())
        {
            change.error = err;
            return change;
        }
        change.recipes.push_back(entry.path);
    }
    return change;
}

TriggerImport Library::import_triggers(const GameId &game, const MemoryTriggers &brought, Recipe &recipe) const
{
    TriggerImport done;
    if (brought.empty())
        return done;
    auto all = read_triggers(game, done.error);
    if (!done.error.empty())
        return done;
    LargestMemory nominal;
    for (auto &[name, t] : brought)
        if (validate_region_name(name) || validate_memory_trigger(t, nominal))
        {
            done.error = "its trigger '" + name + "' is broken";
            return done;
        }
    auto own = script_triggers(recipe);
    for (auto &[name, t] : brought)
    {
        // Its own name, or "name 2", "name 3"...: free, or with this very condition already. Never
        // one the recipe uses for something else, so the renames can't run into each other.
        std::string as = name;
        for (int n = 2;; n++)
        {
            auto there = all.triggers.find(as);
            bool other = as != name && (brought.count(as) || uses_trigger(recipe, as) || std::count(own.begin(), own.end(), as));
            if (!other && (there == all.triggers.end() || same_condition(there->second, t)))
                break;
            std::string number = " " + std::to_string(n);
            as = name.substr(0, 40 - number.size()) + number; // a name's longest is 40
        }
        if (all.triggers.emplace(as, t).second)
            done.added.push_back(as);
        if (as != name)
        {
            rename_trigger_in(recipe, name, as);
            done.renamed.emplace_back(name, as);
        }
    }
    if (done.added.empty())
        return done;
    done.error = ensure_game_dir(game);
    if (done.error.empty())
        done.error = write_file_atomic(game_dir(game) / "triggers.json", write_triggers(all.triggers, all.notes));
    return done;
}

std::vector<std::string> Library::recipes_using_region(const GameId &game, const std::string &name) const
{
    std::vector<std::string> out;
    for (auto &entry : list_recipes(game))
        if (entry.recipe)
            for (auto &rule : entry.recipe->rules)
                if (rule.region == name)
                {
                    out.push_back(entry.name);
                    break;
                }
    return out;
}

// Renames region `from` to `to` in regions.json and in every recipe that uses it;
// an empty `to` deletes it, leaving those rules with its range and no name.
RegionChange Library::rewrite_region(const GameId &game, const std::string &from, const std::string &to) const
{
    RegionChange change;
    auto regions = read_regions(game, change.error);
    if (!change.error.empty())
        return change;
    auto it = regions.regions.find(from);
    if (it == regions.regions.end())
    {
        change.error = "there's no region called '" + from + "'";
        return change;
    }

    // Read the recipes while the old name still resolves.
    std::vector<std::pair<std::filesystem::path, Recipe>> rewrites;
    for (auto &entry : list_recipes(game))
    {
        if (!entry.recipe)
            continue;
        Recipe recipe = *entry.recipe;
        bool uses = false;
        for (auto &rule : recipe.rules)
            if (rule.region == from)
            {
                rule.region = to;
                uses = true;
            }
        if (uses)
            rewrites.emplace_back(entry.path, std::move(recipe));
    }

    // The triggers that read it, while the old name still resolves too (#90).
    auto triggers = read_triggers(game, change.error);
    if (!change.error.empty())
        return change;
    bool triggers_use = false;
    for (auto &[name, t] : triggers.triggers)
        if (t.region == from)
        {
            t.region = to;
            triggers_use = true;
        }

    Region range = it->second; // a rectangle, a shape or a bit stays one
    regions.regions.erase(it);
    auto notes = regions.notes.find(from);
    std::string note = notes == regions.notes.end() ? std::string() : notes->second;
    if (notes != regions.notes.end())
        regions.notes.erase(notes);
    if (!to.empty())
    {
        regions.regions[to] = range;
        if (!note.empty())
            regions.notes[to] = note;
    }
    if (auto err = write_regions_file(game, regions); !err.empty())
    {
        change.error = err;
        return change;
    }
    if (triggers_use)
        change.error = write_file_atomic(game_dir(game) / "triggers.json", write_triggers(triggers.triggers, triggers.notes));
    if (!change.error.empty())
        return change;
    for (auto &[path, recipe] : rewrites)
    {
        if (auto err = write_file_atomic(path, write_recipe(recipe)); !err.empty())
        {
            change.error = err;
            return change;
        }
        change.recipes.push_back(path);
    }
    return change;
}

RegionChange Library::rename_region(const GameId &game, const std::string &from, const std::string &to) const
{
    RegionChange change;
    if (auto err = validate_region_name(to))
        change.error = *err;
    else if (std::vector<std::string> ignored; load_regions(game, ignored).count(to))
        change.error = "there's already a region called '" + to + "'";
    if (!change.error.empty())
        return change;
    return rewrite_region(game, from, to);
}

RegionChange Library::delete_region(const GameId &game, const std::string &name) const
{
    return rewrite_region(game, name, {});
}

fs::path anchor_path(const fs::path &recipe_path)
{
    auto path = recipe_path;
    path.replace_extension(".anchor.frz");
    return path;
}

std::string save_anchor(const fs::path &path, const std::vector<uint8_t> &state)
{
    return write_file_atomic(path, std::string(state.begin(), state.end()));
}

std::optional<std::vector<uint8_t>> load_anchor(const fs::path &path, std::string &error)
{
    auto text = read_file(path);
    if (!text)
    {
        error = "couldn't read " + path.filename().string();
        return std::nullopt;
    }
    return std::vector<uint8_t>(text->begin(), text->end());
}

} // namespace corrupt
