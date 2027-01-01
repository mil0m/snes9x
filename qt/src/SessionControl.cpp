#include "SessionControl.hpp"
#include "CorruptionSession.hpp"
#include "EmuApplication.hpp"
#include "EmuConfig.hpp"
#include "RemoteControl.hpp"
#include "corrupt/remote_api.h"

using namespace corrupt;

namespace
{
CorruptionSession &session()
{
    return CorruptionSession::get();
}
} // namespace

SessionControl::SessionControl(EmuApplication &app, RemoteControl &remote) : app(app), remote_control(remote)
{
    if (app.config->corruption_remote_token.empty())
        app.config->corruption_remote_token = remote::new_token();
}

PanelStatus SessionControl::status()
{
    auto s = session().status();
    s.paused = s.game_loaded && app.isPaused();
    return s;
}
void SessionControl::setActive(bool on) { session().setActive(on); }
void SessionControl::backToNormal() { session().backToNormal(); }
void SessionControl::normalHere() { session().backToNormal(true); }
void SessionControl::resetRule(size_t index) { session().resetRule(index); }
void SessionControl::resetAndContinue() { session().resetAndContinue(); }
uint64_t SessionControl::reroll() { return session().reroll(); }
void SessionControl::setNewSeed(bool on) { session().setNewSeed(on); }
void SessionControl::setSeed(uint64_t seed) { session().setSeed(seed); }
void SessionControl::pressButton(int key) { session().pressHotkey(key); }
void SessionControl::setRuleEnabled(size_t index, bool on) { session().setRuleEnabled(index, on); }
void SessionControl::setRuleIntensity(size_t index, double intensity) { session().setRuleIntensity(index, intensity); }
std::string SessionControl::setResetInputs(const std::vector<corrupt::MapInput> &inputs)
{
    return session().setResetInputs(inputs);
}

std::string SessionControl::setStrengthMap(size_t index, const std::vector<corrupt::StrengthMapEntry> &map, int reset)
{
    return session().setStrengthMap(index, map, reset);
}
void SessionControl::setIntensity(double intensity) { session().setIntensity(intensity); }
void SessionControl::markCrash() { session().markCrash(); }
void SessionControl::markSoftLock() { session().markSoftLock(); }

std::vector<RecipeEntry> SessionControl::recipes()
{
    auto s = session().status();
    return s.game_loaded ? session().library().list_recipes(s.game) : std::vector<RecipeEntry>{};
}
std::vector<std::string> SessionControl::loadRecipe(const Recipe &recipe, const std::filesystem::path &path)
{
    return session().loadRecipe(recipe, path);
}
void SessionControl::newRecipe(const std::string &name) { session().newRecipe(name); }
SaveResult SessionControl::save() { return session().save(); }
SaveResult SessionControl::saveAs(const std::string &name, const std::string &notes)
{
    return session().saveRecipeAs(name, notes);
}
std::string SessionControl::shareRecipe(const std::filesystem::path &path) { return session().shareRecipe(path); }
std::string SessionControl::importRecipe(const std::filesystem::path &path, std::string &name, TriggerImport &triggers)
{
    return session().importRecipe(path, name, triggers);
}
void SessionControl::setSavedMoments(bool on)
{
    app.config->corruption_saved_moments = on;
    session().setSavedMoments(on);
}
Regions SessionControl::regions() { return session().regions(); }
std::vector<uint8_t> SessionControl::ramKinds() { return session().ramKinds(); }
std::vector<uint8_t> SessionControl::ramShowing() { return session().ramShowing(); }
std::vector<RecipeArea> SessionControl::areas() { return session().recipeAreas(); }
std::string SessionControl::addRule(const Rule &rule) { return session().addRule(rule); }
std::string SessionControl::replaceRule(size_t index, const Rule &rule) { return session().replaceRule(index, rule); }
std::string SessionControl::removeRule(size_t index) { return session().removeRule(index); }
std::string SessionControl::removeKept(const KeptItem &item) { return session().removeKept(item); }

void SessionControl::setDetectionEnabled(bool on) { session().setDetectionEnabled(on); }
void SessionControl::setResetAtStart(bool on) { session().setResetAtStart(on); }
void SessionControl::setTestFirstEnabled(bool on) { session().setTestFirstEnabled(on); }
void SessionControl::setTestFirstSeconds(double seconds) { session().setTestFirstSeconds(seconds); }
void SessionControl::setInstantEnabled(bool on) { session().setInstantEnabled(on); }
void SessionControl::setPolicyOverride(std::optional<PolicyKind> policy) { session().setPolicyOverride(policy); }
std::filesystem::path SessionControl::backupDir() { return session().backupDir(); }
std::vector<BackupInfo> SessionControl::backups() { return session().backups(); }
std::string SessionControl::restoreBackup(const std::filesystem::path &path)
{
    auto err = session().restoreBackup(path);
    if (err.empty())
        app.reset();
    return err;
}

void SessionControl::restoreCleanRom() { session().restoreCleanRom(); }
void SessionControl::clearPatches() { session().clearPatches(); }
std::string SessionControl::exportRom(const std::filesystem::path &path) { return session().exportRom(path); }
std::string SessionControl::exportPatch(const std::filesystem::path &path) { return session().exportPatch(path); }

std::filesystem::path SessionControl::libraryRoot() { return app.config->corruption_library_root; }
void SessionControl::setLibraryRoot(const std::filesystem::path &root)
{
    app.config->corruption_library_root = root.string();
    session().setLibraryRoot(root);
}
std::filesystem::path SessionControl::gameFolder()
{
    auto s = session().status();
    return s.game_loaded ? session().library().game_dir(s.game) : std::filesystem::path{};
}
std::vector<Library::Player> SessionControl::players()
{
    auto s = session().status();
    return s.game_loaded ? session().library().players(s.game) : std::vector<Library::Player>{};
}
std::vector<std::string> SessionControl::conflicts()
{
    auto s = session().status();
    return s.game_loaded ? session().library().conflict_copies(s.game) : std::vector<std::string>{};
}
std::string SessionControl::me() { return CorruptionSession::playerName(); }

FindState SessionControl::findState(size_t max_hits) { return session().findState(max_hits); }
std::string SessionControl::findStart(int width) { return session().findStart(width); }
std::string SessionControl::findAnswer(ValueTest test, uint32_t number, int width)
{
    return session().findAnswer(test, number, width);
}
std::string SessionControl::findSteered(SteerAxis axis, int width) { return session().findSteered(axis, width); }
CastState SessionControl::castState() { return session().castState(); }
std::string SessionControl::castLook() { return session().castLook(); }
std::string SessionControl::castDo(size_t who, CastDo what) { return session().castDo(who, what); }
CastScene SessionControl::castScene() { return session().castScene(); }
std::string SessionControl::castGrab(size_t who) { return session().castGrab(who); }
void SessionControl::castDrag(double dx, double dy) { session().castDrag(dx, dy); }
void SessionControl::castDrop(double vx, double vy) { session().castDrop(vx, vy); }
std::string SessionControl::castSelves(size_t who, bool more) { return session().castSelves(who, more); }
void SessionControl::stopSelves() { session().stopSelves(); }
FindsState SessionControl::selves() { return session().selves(); }
std::string SessionControl::mixMoment(const std::filesystem::path &path, bool more) { return session().mixMoment(path, more); }
void SessionControl::stopMix() { session().stopMix(); }
FindsState SessionControl::mixes() { return session().mixes(); }
std::string SessionControl::mixIn(size_t i) { return session().mixIn(i); }
std::string SessionControl::findLooks(Lens lens, bool more) { return session().findLooks(lens, more); }
void SessionControl::stopLooks(Lens lens) { session().stopLooks(lens); }
FindsState SessionControl::looks(Lens lens) { return session().looks(lens); }
std::string SessionControl::lookLike(Lens lens, size_t i) { return session().lookLike(lens, i); }
std::string SessionControl::turnSum(int off, bool done) { return session().turnSum(off, done); }
std::string SessionControl::lookBack(Lens lens) { return session().lookBack(lens); }
std::string SessionControl::mixOut() { return session().mixOut(); }
std::string SessionControl::castBecome(size_t i, bool keep) { return session().castBecome(i, keep); }
std::string SessionControl::castWasBefore() { return session().castWasBefore(); }
bool SessionControl::findUndo() { return session().findUndo(); }
void SessionControl::findStop() { session().findStop(); }
std::string SessionControl::findSet(uint32_t offset, int bit, uint32_t value) { return session().findSet(offset, bit, value); }
std::string SessionControl::findName(const std::string &name, uint32_t offset, int bit)
{
    return session().findName(name, offset, bit);
}
std::string SessionControl::findMakeTrigger(const std::string &name, uint32_t offset, int bit, TriggerTest test, uint32_t value)
{
    return session().findMakeTrigger(name, offset, bit, test, value);
}
MemoryTriggers SessionControl::triggers() { return session().triggers(); }
ScriptLook SessionControl::lookAtScript() { return session().lookAtScript(); }
std::optional<ScriptError> SessionControl::setScript(const std::string &text) { return session().setScript(text); }
std::vector<TriggerLook> SessionControl::lookAtTriggers() { return session().lookAtTriggers(); }
std::optional<uint32_t> SessionControl::triggerReads(const MemoryTrigger &trigger) { return session().triggerReads(trigger); }
std::string SessionControl::saveTrigger(const std::string &was, const std::string &name, const MemoryTrigger &trigger)
{
    return session().saveTrigger(was, name, trigger);
}
std::string SessionControl::deleteTrigger(const std::string &name) { return session().deleteTrigger(name); }
std::vector<std::string> SessionControl::triggerUsers(const std::string &name) { return session().triggerUsers(name); }

void SessionControl::keepMoment() { session().keepMoment(); }
void SessionControl::keepLeft() { session().keepLeft(); }
std::vector<MomentInfo> SessionControl::moments() { return session().moments(); }
std::string SessionControl::playMoment(const std::filesystem::path &path) { return session().playMoment(path); }
void SessionControl::stopMoment() { session().stopMoment(); }
corrupt::SaveResult SessionControl::importMoment(const std::filesystem::path &file) { return session().importMoment(file); }

std::string SessionControl::renameMoment(const std::filesystem::path &path, const std::string &name, std::filesystem::path &now)
{
    return session().renameMoment(path, name, now);
}
std::string SessionControl::deleteMoment(const std::filesystem::path &path) { return session().deleteMoment(path); }
std::vector<corrupt::Library::ExplorationEntry> SessionControl::explorations() { return session().explorations(); }
corrupt::SaveResult SessionControl::keepExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                                 const std::string &moment)
{
    return session().keepExplored(dir, c, moment);
}
corrupt::SaveResult SessionControl::keepMomentAsRecipe(const std::filesystem::path &path)
{
    return session().keepMomentAsRecipe(path);
}
corrupt::SaveResult SessionControl::keepCause(const std::filesystem::path &dir, const corrupt::CauseAnswer &a)
{
    return session().keepCause(dir, a);
}
std::string SessionControl::deleteExploration(const std::filesystem::path &dir) { return session().deleteExploration(dir); }
std::string SessionControl::rateExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                         std::optional<bool> good)
{
    return session().rateExplored(dir, c, good);
}
std::string SessionControl::rater() { return session().rater(); }

SoundState SessionControl::sound()
{
    auto s = session().sound();
    s.muted = app.config->mute_audio;
    return s;
}
std::string SessionControl::setSound(uint32_t offset, uint8_t value, bool done) { return session().setSound(offset, value, done); }
std::string SessionControl::setSoundSwaps(std::vector<SoundSwap> swaps) { return session().setSoundSwaps(std::move(swaps)); }
std::string SessionControl::mixSounds() { return session().mixSounds(); }
void SessionControl::soundBack() { session().chipBack(Target::SOUND); }
void SessionControl::soundUndo() { session().soundUndo(); }

RemoteState SessionControl::remote()
{
    RemoteState r;
    auto &srv = remote_control.server();
    r.enabled = srv.running();
    r.address = app.config->corruption_remote_address;
    if (!remote_error.empty())
        r.status = remote_error;
    else if (!srv.running())
        r.status = "Off. Nobody can control this from a browser.";
    else
    {
        auto who = srv.clients();
        r.status = "Listening on this computer, port " + std::to_string(srv.port()) + ". " +
                   (who.isEmpty() ? std::string("Nobody connected.")
                                  : "Connected: " + who.join(", ").toStdString() + ".");
    }
    return r;
}

std::string SessionControl::setRemote(bool on)
{
    remote_error.clear();
    app.config->corruption_remote_enabled = on;
    remote_control.stop();
    if (on && !remote_control.start(quint16(app.config->corruption_remote_port), app.config->corruption_remote_token))
    {
        app.config->corruption_remote_enabled = false;
        remote_error = "Couldn't listen on port " + std::to_string(app.config->corruption_remote_port) +
                       ": something else uses it. Change RemotePort in the settings file.";
        return remote_error;
    }
    return {};
}

void SessionControl::setRemoteAddress(const std::string &address) { app.config->corruption_remote_address = address; }

std::string SessionControl::remoteLink()
{
    std::string base = app.config->corruption_remote_address;
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    if (base.empty())
        base = "http://127.0.0.1:" + std::to_string(app.config->corruption_remote_port);
    return base + "/#" + app.config->corruption_remote_token;
}

void SessionControl::newRemoteKey()
{
    app.config->corruption_remote_token = remote::new_token();
    if (remote_control.server().running())
        setRemote(true); // restarts with the new key, dropping everyone
}
