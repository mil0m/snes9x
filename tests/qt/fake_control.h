#pragma once
// A stand-in for the running session, for the cockpit and Workshop tests (#63): a status to
// show, and every call written down.
#include "CorruptionControl.hpp"
#include "MemoryViewer.hpp"
#include "SurvivorsPanel.hpp"

#include <cmath>
#include <string>
#include <vector>

struct FakeControl : CorruptionControl
{
    PanelStatus s;
    std::vector<std::string> calls;
    std::vector<corrupt::RecipeEntry> entries;
    std::vector<corrupt::Library::Player> people;
    std::vector<std::string> conflict_list;
    std::vector<corrupt::BackupInfo> backup_list;
    RemoteState remote_state;
    std::filesystem::path root = "/tmp/library";
    corrupt::Recipe last_loaded;

    FakeControl()
    {
        s.game_loaded = true;
        s.game = { "POCKY & ROCKY", "0123456789abcdef0123", "" };
        s.sizes[size_t(corrupt::Target::WRAM)] = 0x20000;
        s.sizes[size_t(corrupt::Target::ROM)] = 0x100000;
        s.rom_size = 0x100000;
        remote_state.status = "Off. Nobody can control this from a browser.";
        // A game starts with a blank Untitled recipe (#74), as the session does.
        s.has_recipe = true;
        s.untitled = true;
        s.blank = true;
        s.engine.recipe_name = "Untitled";
    }
    // A recipe with rules, running.
    void running(size_t rules = 3)
    {
        s.has_recipe = true;
        s.untitled = false;
        s.blank = false;
        s.engine.recipe_name = "Gravity mess";
        s.engine.active = true;
        s.engine.seed = 1007;
        s.engine.frame = 600;
        s.recipe_path = "/tmp/library/recipes/gravity-mess.json";
        s.rules.clear();
        for (size_t i = 0; i < rules; i++)
        {
            corrupt::Rule r;
            r.name = "rule " + std::to_string(i + 1);
            r.range = { corrupt::Target::WRAM, 0, 0x1FFF };
            s.rules.push_back(r);
        }
        s.rule_crashes.assign(rules, 0);
        s.recipe_generation++;
        s.rules_generation++;
    }
    void call(const std::string &what) { calls.push_back(what); }

    PanelStatus status() override { return s; }
    corrupt::MemoryTriggers game_triggers; // #90, #92
    corrupt::MemoryTriggers triggers() override
    {
        calls.push_back("triggers");
        return game_triggers;
    }
    void setActive(bool on) override
    {
        s.engine.active = on;
        call(on ? "on" : "off");
    }
    void backToNormal() override { call("back to normal"); }
    void normalHere() override { call("normal here"); }
    void resetRule(size_t i) override { call("reset rule " + std::to_string(i)); }
    void resetAndContinue() override { call("reset and continue"); }
    uint64_t reroll() override
    {
        call("reroll");
        return ++s.engine.seed;
    }
    void setSeed(uint64_t seed) override
    {
        call("seed " + std::to_string(seed));
        s.engine.seed = seed;
        s.new_seed = false;
    }
    void setNewSeed(bool on) override
    {
        call(on ? "new seed on" : "new seed off");
        s.new_seed = on;
    }
    void pressButton(int key) override { call("button " + std::to_string(key)); }
    void setRuleEnabled(size_t i, bool on) override { call("rule " + std::to_string(i) + (on ? " on" : " off")); }
    void setRuleIntensity(size_t i, double v) override
    {
        call("strength " + std::to_string(i) + " " + std::to_string(int(v * 100)));
    }
    std::string setResetInputs(const std::vector<corrupt::MapInput> &inputs) override
    {
        call("reset inputs " + std::to_string(inputs.size()));
        s.reset_on = inputs;
        return {};
    }
    std::string setStrengthMap(size_t i, const std::vector<corrupt::StrengthMapEntry> &map, int reset) override
    {
        call("strength map " + std::to_string(i) + " " + std::to_string(map.size()));
        if (i < s.rules.size())
        {
            s.rules[i].strength_map = map;
            s.rules[i].strength_reset = reset;
        }
        s.rules_generation++;
        return {};
    }
    void setIntensity(double v) override { call("chaos " + std::to_string(int(v * 100))); }
    void markCrash() override { call("mark crash"); }
    void markSoftLock() override { call("mark soft lock"); }

    std::vector<corrupt::RecipeEntry> recipes() override { return entries; }
    std::vector<std::string> loadRecipe(const corrupt::Recipe &recipe, const std::filesystem::path &path) override
    {
        last_loaded = recipe;
        call("load " + recipe.name + (path.empty() ? "" : " from " + path.filename().string()));
        return {};
    }
    void newRecipe(const std::string &name) override { call("new " + name); }
    corrupt::SaveResult save() override
    {
        call("save");
        return { s.recipe_path, {} };
    }
    corrupt::SaveResult saveAs(const std::string &name, const std::string &) override
    {
        call("save as " + name);
        return { "/tmp/library/recipes/" + name + ".json", {} };
    }
    std::string shareRecipe(const std::filesystem::path &path) override
    {
        call("share " + path.filename().string());
        return {};
    }
    corrupt::TriggerImport brought; // what an import says it did with the recipe's triggers (UX-26)
    std::string importRecipe(const std::filesystem::path &path, std::string &name, corrupt::TriggerImport &triggers) override
    {
        call("import " + path.filename().string());
        name = "Imported";
        triggers = brought;
        return {};
    }
    void setSavedMoments(bool on) override { call(on ? "moments on" : "moments off"); }
    corrupt::Regions regions() override { return {}; }
    std::string addRule(const corrupt::Rule &rule) override
    {
        call("add rule " + rule.name);
        return {};
    }
    std::string replaceRule(size_t i, const corrupt::Rule &rule) override
    {
        call("replace rule " + std::to_string(i) + " " + rule.name);
        return {};
    }
    std::string removeRule(size_t i) override
    {
        call("remove rule " + std::to_string(i));
        return {};
    }
    std::string removeKept(const corrupt::KeptItem &item) override
    {
        call("remove kept " + item.what);
        return {};
    }

    void setDetectionEnabled(bool on) override { call(on ? "detect on" : "detect off"); }
    void setTestFirstSeconds(double s) override
    {
        call("look ahead " + std::to_string(int(std::lround(s * 10))));
        this->s.test_first_seconds = s;
    }
    void setTestFirstEnabled(bool on) override { call(on ? "test first on" : "test first off"); }
    void setResetAtStart(bool on) override
    {
        call(on ? "reset at start on" : "reset at start off");
        s.reset_at_start = on;
    }
    void setInstantEnabled(bool on) override { call(on ? "instant on" : "instant off"); }
    void setPolicyOverride(std::optional<corrupt::PolicyKind> p) override
    {
        call(p ? std::string("policy ") + corrupt::policy_name(*p) : std::string("policy recipe"));
    }
    std::filesystem::path backupDir() override { return "/tmp/backups"; }
    std::vector<corrupt::BackupInfo> backups() override { return backup_list; }
    std::string restoreBackup(const std::filesystem::path &path) override
    {
        call("restore " + path.filename().string());
        return {};
    }

    void restoreCleanRom() override { call("restore clean rom"); }
    void clearPatches() override { call("clear paint"); }
    std::string exportRom(const std::filesystem::path &path) override
    {
        call("export " + path.filename().string());
        return {};
    }

    std::string exportPatch(const std::filesystem::path &path) override
    {
        call("patch " + path.filename().string());
        return {};
    }

    std::filesystem::path libraryRoot() override { return root; }
    void setLibraryRoot(const std::filesystem::path &r) override
    {
        root = r;
        call("library " + r.string());
    }
    std::filesystem::path gameFolder() override { return s.game_loaded ? root / "POCKY" : std::filesystem::path{}; }
    std::vector<corrupt::Library::Player> players() override { return people; }
    std::vector<std::string> conflicts() override { return conflict_list; }
    std::string me() override { return "mikael"; }

    std::vector<corrupt::MomentInfo> moment_list;
    void keepMoment() override { call("keep"); }
    void keepLeft() override { call("keep left"); }
    std::vector<corrupt::MomentInfo> moments() override { return moment_list; }
    std::string playMoment(const std::filesystem::path &path) override
    {
        call("play " + path.filename().string());
        return {};
    }
    void stopMoment() override { call("stop moment"); }
    std::string import_error;
    corrupt::SaveResult importMoment(const std::filesystem::path &file) override
    {
        call("import moment " + file.filename().string());
        if (!import_error.empty())
            return { {}, import_error };
        auto path = root / "POCKY" / "moments" / "sent.s9xmoment";
        moment_list.insert(moment_list.begin(), { path, "Sent", "", "erbl", "2027-01-01 00:00:00", "", 12.0, {} });
        return { path, {} };
    }
    std::string renameMoment(const std::filesystem::path &path, const std::string &name, std::filesystem::path &now) override
    {
        now = path.parent_path() / (name + ".s9xmoment");
        call("rename " + path.filename().string() + " to " + name);
        for (auto &m : moment_list)
            if (m.path == path)
                m.name = name, m.path = now;
        return {};
    }
    std::string deleteMoment(const std::filesystem::path &path) override
    {
        call("delete " + path.filename().string());
        std::erase_if(moment_list, [&](const corrupt::MomentInfo &m) { return m.path == path; });
        return {};
    }

    std::vector<corrupt::Library::ExplorationEntry> exploration_list;
    std::vector<corrupt::Library::ExplorationEntry> explorations() override { return exploration_list; }
    corrupt::SaveResult keepExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                     const std::string &moment) override
    {
        call("keep explored " + dir.filename().string() + " " + c.moment_file + " from " + moment);
        return { root / "POCKY" / "recipes" / "kept.json", {} };
    }
    corrupt::SaveResult keepMomentAsRecipe(const std::filesystem::path &path) override
    {
        call("keep moment " + path.filename().string());
        return { root / "POCKY" / "recipes" / "kept.json", {} };
    }
    corrupt::SaveResult keepCause(const std::filesystem::path &, const corrupt::CauseAnswer &a) override
    {
        call("keep cause " + a.recipe_file);
        return { root / "POCKY" / "recipes" / "cause.json", {} };
    }
    std::string deleteExploration(const std::filesystem::path &dir) override
    {
        call("delete exploration " + dir.filename().string());
        std::erase_if(exploration_list, [&](const corrupt::Library::ExplorationEntry &e) { return e.dir == dir; });
        return {};
    }

    // #83: ratings kept in the list, as the library would list them.
    std::string rater_name = "mikael";
    std::string rateExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                             std::optional<bool> good) override
    {
        call("rate " + dir.filename().string() + " " + std::to_string(c.id) + " " +
             (good ? (*good ? "good" : "not") : "none"));
        for (auto &e : exploration_list)
            if (e.dir == dir)
                corrupt::set_rating(e.ratings[rater_name], c, good, "t");
        return {};
    }
    std::string rater() override { return rater_name; }

    // The sound settings (#93): kept as set, one undo step for each done change.
    SoundState sound_state;
    std::vector<corrupt::SoundBytes> sound_steps;
    bool sound_open = false;
    SoundState sound() override
    {
        auto st = sound_state;
        st.game_loaded = s.game_loaded;
        st.can_undo = !sound_steps.empty();
        return st;
    }
    std::string setSound(uint32_t offset, uint8_t value, bool done) override
    {
        if (!sound_open)
            sound_steps.push_back(sound_state.now);
        sound_open = !done;
        sound_state.now[offset] = value;
        sound_state.kept[offset] = value != 0;
        call("sound " + std::to_string(offset) + " " + std::to_string(value) + (done ? "" : " ..."));
        return {};
    }
    std::string setSoundSwaps(std::vector<corrupt::SoundSwap> swaps) override
    {
        sound_state.swaps = swaps;
        sound_state.recipe_swaps = swaps.size();
        call("sound swaps " + std::to_string(swaps.size()));
        return {};
    }
    std::string mixSounds() override
    {
        call("mix sounds");
        return {};
    }
    void soundBack() override
    {
        sound_steps.push_back(sound_state.now);
        sound_state.now = {};
        sound_state.kept = {};
        call("sound back");
    }
    void soundUndo() override
    {
        call("sound undo");
        if (sound_steps.empty())
            return;
        sound_state.now = sound_steps.back();
        sound_steps.pop_back();
    }

    RemoteState remote() override { return remote_state; }
    std::string setRemote(bool on) override
    {
        remote_state.enabled = on;
        call(on ? "remote on" : "remote off");
        return {};
    }
    void setRemoteAddress(const std::string &a) override
    {
        remote_state.address = a;
        call("remote address " + a);
    }
    std::string remoteLink() override { return "http://127.0.0.1:8095/#key"; }
    void newRemoteKey() override { call("new key"); }
};

// The memory viewer and survivors list with nothing to show: enough for the Workshop.
struct EmptyMemory : MemorySource
{
    void watch(corrupt::Target) override {}
    void stop() override {}
    void clearHits() override {}
    corrupt::MemorySnapshot snapshot() override { return {}; }
    std::vector<corrupt::CopyRun> findCopies(corrupt::Target) override { return {}; }
    std::vector<corrupt::MapArea> memoryMap(corrupt::Target) override { return {}; }
    std::vector<uint8_t> palette() override { return {}; }
    std::array<size_t, corrupt::kTargetCount> sizes() override { return {}; }
    corrupt::Regions regions() override { return {}; }
    std::string addRule(const corrupt::Rule &) override { return {}; }
    std::string paint(corrupt::Target, const std::vector<uint32_t> &, uint8_t) override { return {}; }
    std::string setBytes(corrupt::Target, const std::vector<std::pair<uint32_t, uint8_t>> &) override { return {}; }
    std::string saveRegion(const std::string &, const corrupt::Region &) override { return {}; }
    std::string renameRegion(const std::string &, const std::string &) override { return {}; }
    std::string deleteRegion(const std::string &) override { return {}; }
    std::vector<std::string> regionUsers(const std::string &) override { return {}; }
};

struct EmptySurvivors : SurvivorSource
{
    std::vector<corrupt::Survivor> survivors() override { return {}; }
    std::vector<corrupt::Pin> pins() override { return {}; }
    std::string pin(const std::vector<uint32_t> &, const std::string &) override { return {}; }
    void unpin(const std::vector<uint32_t> &) override {}
};
