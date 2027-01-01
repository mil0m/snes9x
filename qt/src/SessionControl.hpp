#pragma once
#include "CorruptionControl.hpp"

class EmuApplication;
class RemoteControl;

// The panel's and the Workshop's way to the running session (#63): CorruptionSession, the
// app's settings (library folder, saved moments, remote control) and the remote server.
class SessionControl : public CorruptionControl
{
  public:
    SessionControl(EmuApplication &app, RemoteControl &remote);

    PanelStatus status() override;
    void setActive(bool on) override;
    void backToNormal() override;
    void normalHere() override;
    void resetRule(size_t index) override;
    void resetAndContinue() override;
    uint64_t reroll() override;
    void setSeed(uint64_t seed) override;
    void setNewSeed(bool on) override;
    void pressButton(int key) override;
    void setRuleEnabled(size_t index, bool on) override;
    void setRuleIntensity(size_t index, double intensity) override;
    std::string setResetInputs(const std::vector<corrupt::MapInput> &inputs) override;
    std::string setStrengthMap(size_t index, const std::vector<corrupt::StrengthMapEntry> &map, int reset) override;
    void setIntensity(double intensity) override;
    void markCrash() override;
    void markSoftLock() override;

    std::vector<corrupt::RecipeEntry> recipes() override;
    std::vector<std::string> loadRecipe(const corrupt::Recipe &recipe, const std::filesystem::path &path) override;
    void newRecipe(const std::string &name) override;
    corrupt::SaveResult save() override;
    corrupt::SaveResult saveAs(const std::string &name, const std::string &notes) override;
    std::string shareRecipe(const std::filesystem::path &path) override;
    std::string importRecipe(const std::filesystem::path &path, std::string &name, corrupt::TriggerImport &triggers) override;
    void setSavedMoments(bool on) override;
    corrupt::Regions regions() override;
    std::vector<uint8_t> ramKinds() override;
    std::vector<uint8_t> ramShowing() override;
    std::vector<corrupt::RecipeArea> areas() override;
    std::string addRule(const corrupt::Rule &rule) override;
    std::string replaceRule(size_t index, const corrupt::Rule &rule) override;
    std::string removeRule(size_t index) override;
    std::string removeKept(const corrupt::KeptItem &item) override;

    void setDetectionEnabled(bool on) override;
    void setResetAtStart(bool on) override;
    void setTestFirstEnabled(bool on) override;
    void setTestFirstSeconds(double seconds) override;
    void setInstantEnabled(bool on) override;
    void setPolicyOverride(std::optional<corrupt::PolicyKind> policy) override;
    std::filesystem::path backupDir() override;
    std::vector<corrupt::BackupInfo> backups() override;
    std::string restoreBackup(const std::filesystem::path &path) override;

    void restoreCleanRom() override;
    void clearPatches() override;
    std::string exportRom(const std::filesystem::path &path) override;
    std::string exportPatch(const std::filesystem::path &path) override;

    std::filesystem::path libraryRoot() override;
    void setLibraryRoot(const std::filesystem::path &root) override;
    std::filesystem::path gameFolder() override;
    std::vector<corrupt::Library::Player> players() override;
    std::vector<std::string> conflicts() override;
    std::string me() override;

    FindState findState(size_t max_hits) override;
    std::string findStart(int width) override;
    std::string findAnswer(corrupt::ValueTest test, uint32_t number, int width) override;
    std::string findSteered(corrupt::SteerAxis axis, int width) override;
    CastState castState() override;
    std::string castLook() override;
    std::string castDo(size_t who, corrupt::CastDo what) override;
    CastScene castScene() override;
    std::string castGrab(size_t who) override;
    void castDrag(double dx, double dy) override;
    void castDrop(double vx, double vy) override;
    std::string castSelves(size_t who, bool more) override;
    void stopSelves() override;
    FindsState selves() override;
    std::string mixMoment(const std::filesystem::path &path, bool more) override;
    void stopMix() override;
    FindsState mixes() override;
    std::string mixIn(size_t i) override;
    std::string mixOut() override;
    std::string findLooks(Lens lens, bool more) override;
    void stopLooks(Lens lens) override;
    FindsState looks(Lens lens) override;
    std::string lookLike(Lens lens, size_t i) override;
    std::string lookBack(Lens lens) override;
    std::string turnSum(int off, bool done) override;
    std::string castBecome(size_t i, bool keep) override;
    std::string castWasBefore() override;
    bool findUndo() override;
    void findStop() override;
    std::string findSet(uint32_t offset, int bit, uint32_t value) override;
    std::string findName(const std::string &name, uint32_t offset, int bit) override;
    std::string findMakeTrigger(const std::string &name, uint32_t offset, int bit, corrupt::TriggerTest test,
                                uint32_t value) override;
    corrupt::MemoryTriggers triggers() override;
    ScriptLook lookAtScript() override;
    std::optional<corrupt::ScriptError> setScript(const std::string &text) override;
    std::vector<TriggerLook> lookAtTriggers() override;
    std::optional<uint32_t> triggerReads(const corrupt::MemoryTrigger &trigger) override;
    std::string saveTrigger(const std::string &was, const std::string &name, const corrupt::MemoryTrigger &trigger) override;
    std::string deleteTrigger(const std::string &name) override;
    std::vector<std::string> triggerUsers(const std::string &name) override;

    void keepMoment() override;
    void keepLeft() override;
    std::vector<corrupt::MomentInfo> moments() override;
    std::string playMoment(const std::filesystem::path &path) override;
    void stopMoment() override;
    corrupt::SaveResult importMoment(const std::filesystem::path &file) override;
    std::string renameMoment(const std::filesystem::path &path, const std::string &name, std::filesystem::path &now) override;
    std::string deleteMoment(const std::filesystem::path &path) override;
    std::vector<corrupt::Library::ExplorationEntry> explorations() override;
    corrupt::SaveResult keepExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                                     const std::string &moment) override;
    corrupt::SaveResult keepMomentAsRecipe(const std::filesystem::path &path) override;
    corrupt::SaveResult keepCause(const std::filesystem::path &dir, const corrupt::CauseAnswer &a) override;
    std::string deleteExploration(const std::filesystem::path &dir) override;
    std::string rateExplored(const std::filesystem::path &dir, const corrupt::Candidate &c,
                             std::optional<bool> good) override;
    std::string rater() override;

    SoundState sound() override;
    std::string setSound(uint32_t offset, uint8_t value, bool done) override;
    std::string setSoundSwaps(std::vector<corrupt::SoundSwap> swaps) override;
    std::string mixSounds() override;
    void soundBack() override;
    void soundUndo() override;

    ViewersControl *viewers() override { return viewers_control; }
    void setViewersControl(ViewersControl *v) { viewers_control = v; }
    RemoteState remote() override;
    std::string setRemote(bool on) override;
    void setRemoteAddress(const std::string &address) override;
    std::string remoteLink() override;
    void newRemoteKey() override;

  private:
    EmuApplication &app;
    RemoteControl &remote_control;
    ViewersControl *viewers_control = nullptr;
    std::string remote_error;
};
