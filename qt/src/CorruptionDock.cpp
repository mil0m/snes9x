#include "CorruptionDock.hpp"
#include "AreasList.hpp"
#include "PixelView.hpp"
#include "Cockpit.hpp"
#include "CorruptionSession.hpp"
#include "EmuApplication.hpp"
#include "EmuMainWindow.hpp"
#include "EmuConfig.hpp"
#include "FindPage.hpp"
#include "ScriptPage.hpp"
#include "StrengthMapDialog.hpp"
#include "TriggersPage.hpp"
#include "CastPage.hpp"
#include "FunctionsPage.hpp"
#include "GuideWindow.hpp"
#include "MemoryViewer.hpp"
#include "RecipeActions.hpp"
#include "RemoteControl.hpp"
#include "crowd/CrowdGame.hpp"
#include "crowd/CrowdHub.hpp"
#include "RuleEditor.hpp"
#include "RuleTryer.hpp"
#include "FindsWindow.hpp"
#include "SessionControl.hpp"
#include "Starters.hpp"
#include "SurvivorsPanel.hpp"
#include "UiKit.hpp"
#include "SoundPage.hpp"
#include "StandInWindow.hpp"
#include "WhatIfWindow.hpp"
#include "KnobsWindow.hpp"
#include "ShowWindow.hpp"
#include "Workshop.hpp"
#include "WorkshopPages.hpp"
#include "GifRunner.hpp"
#include "MomentPictures.hpp"
#include "ExploreRunner.hpp"
#include "corrupt/rule_text.h"

#include <QElapsedTimer>
#include <QFileInfo>
#include <QPlainTextEdit>
#include <QApplication>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QListWidget>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QSlider>
#include <QTableWidget>
#include <QToolButton>
#include <QTimer>

#include <functional>
#include <fstream>

using namespace corrupt;

namespace
{

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

// The rule editor's Try, in the running game (UX-28).
struct SessionTryer : RuleTryer
{
    EmuApplication &app;
    explicit SessionTryer(EmuApplication &app) : app(app) {}
    void tryRule(const Rule &rule) override
    {
        if (app.window)
            app.window->runUnfocused(true); // a game paused only for losing the focus shows nothing
        error = qs(CorruptionSession::get().tryRule(rule));
    }
    void endTry() override
    {
        CorruptionSession::get().endTry();
        if (app.window)
            app.window->runUnfocused(false);
    }
    News news() override
    {
        if (!error.isEmpty())
            return { error, true };
        auto n = CorruptionSession::get().tryNews();
        return { qs(n.text), n.crashed };
    }
    QString error;
};

// The memory viewer's window onto the running game.
struct SessionMemorySource : MemorySource
{
    CorruptionSession &s = CorruptionSession::get();
    void watch(Target t) override { s.watchMemory(t); }
    void stop() override { s.stopWatching(); }
    void clearHits() override { s.clearHits(); }
    MemorySnapshot snapshot() override { return s.memorySnapshot(); }
    std::vector<CopyRun> findCopies(Target of) override { return s.findCopies(of); }
    std::vector<MapArea> memoryMap(Target t) override { return s.memoryMap(t); }
    std::vector<uint8_t> palette() override { return s.palette(); }
    std::array<size_t, kTargetCount> sizes() override { return s.status().sizes; }
    Regions regions() override { return s.regions(); }
    std::vector<uint8_t> ramKinds() override { return s.ramKinds(); }
    std::vector<uint8_t> ramShowing() override { return s.ramShowing(); }
    std::string findBytes(uint32_t first, uint32_t last) override { return s.findBytes(first, last); }
    void stopFindingBytes() override { s.stopFindingBytes(); }
    std::string tryBytes(uint32_t first, uint32_t last) override { return s.tryBytes(first, last); }
    BytesState bytesFound() override { return s.bytesFound(); }
    MemoryTriggers triggers() override { return s.triggers(); }
    std::vector<std::string> scriptTriggers() override { return s.status().script_triggers; }
    std::vector<std::pair<uint32_t, std::string>> scriptChoices() override { return s.status().script_choices; }
    corrupt::WordsKnown wordsKnown() override { return s.status().words; }
    std::vector<std::pair<uint32_t, std::string>> stateChoices() override { return s.status().state_choices; }
    RuleTryer *tryer = nullptr;
    RuleTryer *ruleTryer() override { return tryer; }
    std::string addRule(const Rule &rule) override { return s.addRule(rule); }
    std::string paint(Target t, const std::vector<uint32_t> &offsets, uint8_t value) override
    {
        return s.paint(t, offsets, value);
    }
    std::string setBytes(Target t, const std::vector<std::pair<uint32_t, uint8_t>> &bytes) override
    {
        return s.setBytes(t, bytes);
    }
    std::string saveRegion(const std::string &name, const Region &where) override { return s.saveRegion(name, where); }
    std::vector<AreaRow> areaRows(Target t) override { return s.areaRows(t); }
    std::string freeAreaName() override { return s.freeAreaName(); }
    std::string saveArea(const RecipeArea &area) override { return s.saveArea(area); }
    std::string renameArea(const std::string &from, const std::string &to) override { return s.renameArea(from, to); }
    std::string deleteArea(const std::string &name) override { return s.deleteArea(name); }
    std::string nameRulesPlace(const std::vector<size_t> &rules, const std::string &name) override
    {
        return s.nameRulesPlace(rules, name);
    }
    std::string keepArea(const std::string &name) override { return s.keepArea(name); }
    std::string removePaintIn(const Region &where) override { return s.removePaintIn(where); }
    std::string removeLoosePaint(Target t) override { return s.removeLoosePaint(t); }
    std::vector<RecipeArea> areas() override { return s.recipeAreas(); }
    std::string replaceRule(size_t index, const Rule &rule) override { return s.replaceRule(index, rule); }
    std::string removeRule(size_t index) override { return s.removeRule(index); }
    std::string moveRule(size_t from, size_t to) override { return s.moveRule(from, to); }
    std::string moveArea(const std::string &name, size_t to) override { return s.moveArea(name, to); }
    void setRuleEnabled(size_t index, bool on) override { s.setRuleEnabled(index, on); }
    void setRuleIntensity(size_t index, double intensity) override { s.setRuleIntensity(index, intensity); }
    std::string renameRegion(const std::string &from, const std::string &to) override { return s.renameRegion(from, to); }
    std::string deleteRegion(const std::string &name) override { return s.deleteRegion(name); }
    std::vector<std::string> regionUsers(const std::string &name) override { return s.regionUsers(name); }
    void endStroke() override { s.endStroke(); }
    std::string applyPaint() override { return s.applyPaint(); }
    bool undoPaint() override { return s.undoPaint(); }
    bool redoPaint() override { return s.redoPaint(); }
    void goToPaint(size_t count) override { s.goToPaint(count); }
    void discardDraft() override { s.discardDraft(); }
    std::vector<PaintHistory::Row> paintRows() override { return s.paintRows(); }
    bool canUndoPaint() override { return s.canUndoPaint(); }
    bool canRedoPaint() override { return s.canRedoPaint(); }
    size_t draftSize() override { return s.draftSize(); }
    std::string erasePaint(Target t, const std::vector<uint32_t> &offsets) override { return s.erasePaint(t, offsets); }
    std::vector<uint32_t> paintedOffsets(Target t) override { return s.paintedOffsets(t); }
    bool paintWatching() override { return s.paintWatching(); }
    std::string paintNews() override { return s.paintNews(); }
};

struct SessionSurvivors : SurvivorSource
{
    CorruptionSession &s = CorruptionSession::get();
    std::vector<Survivor> survivors() override { return s.survivors(); }
    std::vector<Pin> pins() override { return s.pins(); }
    std::string pin(const std::vector<uint32_t> &offsets, const std::string &note) override { return s.pin(offsets, note); }
    void unpin(const std::vector<uint32_t> &offsets) override { s.unpin(offsets); }
};

struct SessionFunctions : FunctionSource
{
    CorruptionSession &s = CorruptionSession::get();
    std::vector<FunctionRow> functions() override { return s.functions(); }
    bool running() override { return s.corruptionOn(); }
    std::string flip(uint32_t entry) override { return s.flipFunction(entry); }
    std::string holdOff(std::optional<uint32_t> entry) override { return s.holdFunctionOff(entry); }
    bool paused() override { return s.is_paused && s.is_paused(); }
    std::string keep(uint32_t entry, int hotkey, bool start_off, const std::string &note, uint32_t every,
                     uint32_t for_frames, const Gate &gate) override
    {
        return s.keepSwitch(entry, hotkey, start_off, note, every, for_frames, gate);
    }
    TriggerList triggers() override { return { s.triggers(), s.status().script_triggers }; }
    std::string findEffects() override { return s.findEffects(); }
    EffectsState effects() override { return s.effects(); }
    std::string skip(uint32_t entry, int percent) override { return s.skipFunction(entry, percent); }
    void forget(uint32_t entry) override { s.forgetSwitch(entry); }
    std::string protect(uint32_t entry, bool on, bool deep) override { return s.protectFunction(entry, on, deep); }
    std::string setName(uint32_t entry, const std::string &name) override { return s.setFunctionName(entry, name); }
    std::vector<ChangeOption> changeOptions(uint32_t entry) override { return s.changeOptions(entry); }
    std::vector<FeedReading> changeFeeds(uint32_t entry) override { return s.changeFeeds(entry); }
    std::optional<Change> repeatChange(uint32_t entry, int times, std::string &why) override
    {
        return s.repeatChange(entry, times, why);
    }
    int runsNow(uint32_t entry) override { return s.runsNow(entry); }
    std::vector<StandIn> standIns(uint32_t entry, uint64_t seed, size_t most, std::string &why) override { return s.standIns(entry, seed, most, why); }
    std::vector<uint8_t> romNow(uint32_t at, size_t n) override { return s.romBytes(at, n, false); }
    std::vector<uint8_t> romClean(uint32_t at, size_t n) override { return s.romBytes(at, n, true); }
    std::optional<std::vector<uint8_t>> redirectBytes(const ChangeOption &o, uint32_t entry) override
    {
        return s.redirectBytes(o, entry);
    }
    std::string applyChange(const Change &c, bool on) override { return s.applyChange(c, on); }
    std::string keepChange(const Change &c) override { return s.keepChange(c); }
    void forgetChange(uint32_t at) override { s.forgetChange(at); }
    std::string tryChange(const Change &c) override { return s.tryChange(c); }
    std::optional<TriedChange> lastTry() override { return s.lastTry(); }
    std::string tryEach(std::vector<FunctionToTry> patches) override { return s.tryEach(std::move(patches)); }
    TriesState triedEach() override { return s.triedEach(); }
    void stopTrying() override { s.stopTrying(); }
    std::string surprise() override { return s.surprise(); }
    SurpriseState surprised() override { return s.surprised(); }
    std::string whatIf(bool more) override { return s.whatIf(more); }
    std::string whatIfAbout(std::optional<size_t> who) override { return s.whatIfAbout(who); }
    void stopWhatIf() override { s.stopWhatIf(); }
    WhatIfState whatIfs() override { return s.whatIfs(); }
    std::string pickWhatIf(size_t i) override { return s.pickWhatIf(i); }
    std::string undoWhatIf() override { return s.undoWhatIf(); }
    std::string gameKey() override { return s.gameKey(); }
    std::string justPlayed(const std::filesystem::path &file, JustPlayed &out) override { return s.justPlayed(file, out); }
    std::vector<KnobShown> knobs() override { return s.knobs(); }
    std::string foundKnob(const Knob &k, const std::filesystem::path &picture) override { return s.foundKnob(k, picture); }
    std::string nameKnob(const std::vector<uint32_t> &at, const std::string &name) override { return s.nameKnob(at, name); }
    std::string forgetKnob(const std::vector<uint32_t> &at) override { return s.forgetKnob(at); }
    std::vector<uint8_t> romSoon(uint32_t at, size_t n) override { return s.romSoon(at, n); }
    std::set<uint32_t> keptChanges() override { return s.keptChanges(); }
    std::string turnTo(const std::vector<Change> &changes) override { return s.turnTo(changes); }
    std::string rot(int seconds) override { return s.rot(seconds); }
    std::string mendRot(bool all) override { return s.mendRot(all); }
    std::string watchWrites(uint32_t first, uint32_t last) override { return s.watchWrites(first, last); }
    void stopWatchingWrites() override { s.stopWatchingWrites(); }
    WritesState writes() override { return s.writes(); }
    std::optional<FunctionRow> functionAt(uint32_t at) override { return s.functionAt(at); }
};

// The tour's trigger: wram 0x00100 below `value`.
MemoryTrigger low_trigger(uint32_t value)
{
    MemoryTrigger t;
    t.where = { Target::WRAM, 0x100, 0x100 };
    t.test = TriggerTest::Below;
    t.value = value;
    return t;
}

} // namespace

CorruptionDock::CorruptionDock(EmuApplication &app, QWidget *parent) : QDockWidget(tr("Corruption"), parent), app(app)
{
    setObjectName("CorruptionDock");
    ui::leaveFieldsOnClickAway(); // UX-6, for every window
    remote = new RemoteControl(this);
    control = std::make_unique<SessionControl>(app, *remote);
    // Viewers (#54): what they may do is the remote page's list, done the same way.
    crowd = new CrowdHub(std::make_unique<CrowdGame>(remote->actions(), &SessionRemote::status, [&app] { return app.isPaused(); }),
                         { [&app](const std::string &line) { app.config->corruption_viewers = line; },
                           [](const std::string &what) { CorruptionSession::get().remoteNote("Viewers: " + what); } },
                         this);
    control->setViewersControl(crowd);
    actions = std::make_unique<RecipeActions>(*control, this, bundled_starters());
    actions->say = [this](const QString &text, bool error) { say(text, error); };
    actions->changed = [this] { refreshRecipes(); };
    function_source = std::make_unique<SessionFunctions>();
    survivor_source = std::make_unique<SessionSurvivors>();
    auto source = std::make_unique<SessionMemorySource>();
    tryer = std::make_unique<SessionTryer>(app);
    actions->tryer = source->tryer = tryer.get();
    memory_source = std::move(source);
    // Apply Paint takes its restore point at once while the emulation thread is idle (#66).
    CorruptionSession::get().is_paused = [&app] { return app.isPaused(); };
    CorruptionSession::get().on_emulation = [&app](std::function<void()> work) { app.emu_thread->runOnThread(work); };

    // The cockpit scrolls when the window is short, instead of holding the window tall.
    auto scroll = new QScrollArea(this);
    scroll->setObjectName("panel_scroll");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    cockpit = new Cockpit(*control, *actions, scroll);
    cockpit->setToggleKey(toggleKey());
    cockpit->setKeepKey(keepKey());
    cockpit->setPauseKey(pauseKey());
    // Strength maps (UX-19): listening for a key as Settings > Shortcuts does, and every input
    // that goes down or up told to the session.
    cockpit->listenForInput = [&app](std::function<void(QString)> heard) {
        app.binding_callback = [&app, heard](EmuBinding b) {
            auto tell = heard; // the closure ends when binding_callback is cleared
            bool escape = b.type == EmuBinding::Keyboard && b.keycode == Qt::Key_Escape;
            QString name = escape ? QString() : QString::fromStdString(b.to_config_string());
            app.binding_callback = nullptr;
            tell(name);
        };
    };
    cockpit->stopListening = [&app] { app.binding_callback = nullptr; };
    app.input_observer = [](EmuBinding b, bool down) { CorruptionSession::get().setKeyHeld(b.to_config_string(), down); };
    // The main window's pause, the one Emulation > Pause and Run use (UX-18).
    cockpit->setPaused = [&app](bool paused) {
        if (app.window)
            app.window->setPaused(paused);
    };
    cockpit->openWorkshop = [this](WorkshopPage page) { openWorkshop(page); };
    cockpit->openWorkshopAgain = [this] { openWorkshopAgain(); };
    cockpit->openGuide = [this] { openGuide({}); };
    scroll->setWidget(cockpit);
    // A scroll area doesn't pass its contents' minimum width on: without this the dock
    // could narrow until the buttons are cut off at the right.
    scroll->setMinimumWidth(cockpit->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width());
    setWidget(scroll);

    connect(&remote->server(), &RemoteServer::clientsChanged, this, [this] {
        if (workshop && workshop->isVisible())
            workshop->refresh();
    });
    if (app.config->corruption_remote_enabled)
        control->setRemote(true);
    crowd->start(app.config->corruption_viewers);

    if (auto dir = qgetenv("SNES9X_UI_TOUR"); !dir.isEmpty())
        QTimer::singleShot(4000, this, [this, dir] { tour(QString::fromLocal8Bit(dir)); });
}

CorruptionDock::~CorruptionDock() = default;

QString CorruptionDock::toggleKey() const
{
    for (int i = 0; i < EmuConfig::allowed_bindings; i++)
    {
        auto b = app.config->binding.shortcuts[EmuConfig::eCorruptionToggle * EmuConfig::allowed_bindings + i];
        if (b.type != EmuBinding::None)
            return qs(b.to_string());
    }
    return {};
}

QString CorruptionDock::keepKey() const
{
    for (int i = 0; i < EmuConfig::allowed_bindings; i++)
    {
        auto b = app.config->binding.shortcuts[EmuConfig::eCorruptionKeep * EmuConfig::allowed_bindings + i];
        if (b.type != EmuBinding::None)
            return qs(b.to_string());
    }
    return {};
}

QString CorruptionDock::pauseKey() const
{
    for (int i = 0; i < EmuConfig::allowed_bindings; i++)
    {
        auto b = app.config->binding.shortcuts[EmuConfig::ePauseContinue * EmuConfig::allowed_bindings + i];
        if (b.type != EmuBinding::None)
            return qs(b.to_string());
    }
    return {};
}

void CorruptionDock::refreshKeys()
{
    cockpit->setToggleKey(toggleKey());
    cockpit->setKeepKey(keepKey());
    cockpit->setPauseKey(pauseKey());
    cockpit->refresh();
}

void CorruptionDock::say(const QString &text, bool error)
{
    cockpit->showMessage(text, error);
    if (workshop && workshop->isVisible() && workshop->page() == WorkshopPage::Recipe)
        workshop->recipePage()->say(text, error);
}

void CorruptionDock::refreshRecipes()
{
    cockpit->refreshRecipes();
}

void CorruptionDock::openWorkshop(WorkshopPage page)
{
    if (!workshop)
    {
        workshop = new Workshop(*control, *actions, *function_source, *survivor_source, *memory_source, this);
        workshop->momentsPage()->momentPictures()->setFolder(
            QString::fromStdString((std::filesystem::path(EmuConfig::findConfigDir()) / "corruption-moment-pictures").string()));
        // Keep Game on Top (UX-7): made while it is on, the Workshop is on top too.
        ui::keepOnTop(workshop, app.config->main_window_on_top);
        workshop->sharingPage()->libraryChanged = [this] { refreshRecipes(); };
        workshop->castPage()->onPlay = workshop->momentsPage()->onPlay = workshop->exploredPage()->onPlay = [this](bool on) {
            if (app.window)
                app.window->runUnfocused(on);
        };
        workshop->functionsPage()->onWorn = [this](bool one) {
            auto &window = one ? one_sum : worn;
            if (!window)
                window = one ? oneSumWindow(*control, workshop->functionsPage()) : wornWindow(*control, workshop->functionsPage());
            window->onPlay = workshop->castPage()->onPlay;
            window->look(one ? tr("Which sum is wrong?") : tr("Which places go wrong?"));
            window->show();
            window->raise();
        };
        workshop->castPage()->onWhatIf = [this](size_t who) { workshop->functionsPage()->openWhatIf(who); };
        workshop->sharingPage()->lookForRecipes = [this] { refreshRecipes(); };
        // As big as it was last time, never smaller than its pages need.
        auto &config = *app.config;
        QSize size(std::max(config.corruption_workshop_width, workshop->width()),
                   std::max(config.corruption_workshop_height, 480));
        workshop->resize(size);
        // The Memory page shows the way it last did (UX-11).
        workshop->memoryPage()->setViewMode(QString::fromStdString(config.corruption_memory_view));
        workshop->memoryPage()->onViewModeChanged = [this](const QString &mode) {
            app.config->corruption_memory_view = mode.toStdString();
        };
        workshop->onClosed = [this](WorkshopPage page, QSize size) {
            app.config->corruption_workshop_page = int(page);
            app.config->corruption_workshop_width = size.width();
            app.config->corruption_workshop_height = size.height();
        };
    }
    workshop->showPage(page);
}

void CorruptionDock::openWorkshopAgain()
{
    int page = app.config->corruption_workshop_page;
    openWorkshop(page >= 0 && page <= int(WorkshopPage::Cast) ? WorkshopPage(page) : WorkshopPage::Recipe);
}

void CorruptionDock::openGuide(const QString &section)
{
    if (!guide)
    {
        guide = new GuideWindow(this);
        ui::keepOnTop(guide, app.config->main_window_on_top);
    }
    guide->showSection(section);
    guide->show();
    guide->raise();
    guide->activateWindow();
}

void CorruptionDock::tour(const QString &dir)
{
    QDir().mkpath(dir);
    auto shot = [dir](QWidget *w, const QString &name) {
        QApplication::processEvents();
        w->grab().save(QString("%1/%2.png").arg(dir, name));
    };
    auto choose = [](QWidget *root, const char *name, const QString &data) {
        if (auto c = root->findChild<QComboBox *>(name))
            if (int i = c->findData(data); i >= 0)
                c->setCurrentIndex(i);
    };
    auto load = [](const char *resource) {
        QFile file(resource);
        if (file.open(QIODevice::ReadOnly))
            if (auto parsed = parse_recipe(file.readAll().toStdString(), {}); parsed.recipe)
            {
                CorruptionSession::get().loadRecipe(*parsed.recipe);
                CorruptionSession::get().setActive(true);
            }
    };
    auto log = [dir](const QString &line) {
        QFile file(dir + "/flows.txt");
        if (file.open(QIODevice::Append | QIODevice::Text))
            file.write((line + "\n").toUtf8());
    };
    // Each step waits for the game to run a little, so the pictures show live data.
    auto steps = std::make_shared<std::vector<std::function<void()>>>();
    auto next = std::make_shared<std::function<void()>>();
    *next = [steps, next] {
        if (steps->empty())
            return;
        auto step = steps->front();
        steps->erase(steps->begin());
        step();
        QTimer::singleShot(500, *next); // some thirty frames
    };
    // In three parts that need nothing of each other, so ui_tour.sh plays them side by side:
    // SNES9X_UI_TOUR_PART=1, 2 or 3; without it all of them, in order.
    auto parts = std::make_shared<std::vector<std::pair<size_t, int>>>();
    auto part = [=](int n) { parts->push_back({ steps->size(), n }); };
    part(1);
    steps->push_back([=, this] {
        setVisible(true);
        shot(window(), "01-window");
        shot(cockpit, "02-cockpit-no-recipe");
        // Always a recipe (#74): the game started with a blank Untitled one, and a rule
        // added straight away lands in it (no "make a recipe first").
        auto describe = [](const char *when) {
            auto st = CorruptionSession::get().status();
            return QString("untitled %1: \"%2\" untitled=%3 blank=%4 edited=%5 rules=%6")
                .arg(when, qs(st.engine.recipe_name))
                .arg(int(st.untitled))
                .arg(int(st.blank))
                .arg(int(st.edited))
                .arg(st.rules.size());
        };
        log(describe("at load"));
        openWorkshop(WorkshopPage::Recipe);
        workshop->refresh();
        shot(workshop, "02a-workshop-untitled");
        auto added = CorruptionSession::get().addRule(default_rule());
        log(describe("after Add Rule") + (added.empty() ? "" : " error " + qs(added)));
        workshop->refresh();
        cockpit->refresh();
        shot(workshop, "02b-workshop-untitled-rule");
        shot(cockpit, "02c-cockpit-untitled-rule");
        workshop->hide();
    });
    steps->push_back([=] { load(":/corruption-examples/low-wram-roulette.json"); });
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "03-cockpit-running");
        auto status = CorruptionSession::get().status();
        if (!status.rules.empty())
        {
            SizedMemory sizes;
            sizes.sizes = status.sizes;
            RuleEditor editor(status.rules[0], CorruptionSession::get().regions(), sizes, this);
            editor.show();
            editor.adjustSize();
            shot(&editor, "04-rule-editor");
        }
        // Share and import, end to end.
        auto share = CorruptionSession::get().shareRecipe((dir + "/tour.s9xrecipe").toStdString());
        std::string name;
        TriggerImport brought;
        auto import = CorruptionSession::get().importRecipe((dir + "/tour.s9xrecipe").toStdString(), name, brought);
        log(QString("share: %1\nimport: %2 as %3")
                .arg(qs(share.empty() ? "ok" : share), qs(import.empty() ? "ok" : import), qs(name)));
        refreshRecipes();
        CorruptionSession::get().setActive(true);
        openWorkshop(WorkshopPage::Recipe);
    });
    steps->push_back([=, this] {
        workshop->refresh();
        shot(workshop, "05-workshop-recipe");
        openWorkshop(WorkshopPage::Memory);
    });
    steps->push_back([=, this] { shot(workshop, "06-workshop-memory-wram"); });
    // Areas (UX-12 to UX-15): a place drawn on the picture with its name open, then named,
    // with a rule on it (the short editor) and a second place beside it.
    steps->push_back([=, this] {
        auto page = workshop->memoryPage();
        auto pixels = page->findChild<PixelView *>("pixels");
        auto row = page->findChild<QSpinBox *>("row_width");
        if (!pixels || !row)
            return;
        row->setValue(256);
        pixels->selectRect(0x2020, 96, 40);
        page->areasList()->editName();
    });
    steps->push_back([=, this] {
        shot(workshop, "06a-workshop-memory-area-drawn");
        auto page = workshop->memoryPage();
        auto list = page->areasList();
        list->rename("status bar");
        SizedMemory sizes;
        sizes.sizes = CorruptionSession::get().status().sizes;
        RuleEditor editor(list->ruleFor(OpType::Shift), CorruptionSession::get().regions(), sizes, this);
        editor.setAreas(CorruptionSession::get().recipeAreas());
        editor.setOp(OpType::Shift);
        editor.setCompact(true);
        editor.setWindowTitle(tr("Shift on status bar"));
        editor.show();
        editor.adjustSize();
        shot(&editor, "06b-rule-on-an-area");
        list->addRule(editor.rule());
        list->pick("status bar");
        list->addRule(list->ruleFor(OpType::Random));
        if (auto pixels = page->findChild<PixelView *>("pixels"))
        {
            pixels->selectRect(0x8040, 64, 64);
            list->rename("enemy table");
            list->pick("status bar");
        }
        page->refresh();
    });
    steps->push_back([=, this] { shot(workshop, "06c-workshop-memory-areas"); });
    // The picture chip (#88): a starter on it, its rule in the editor with the setting's
    // name under Area, and the memory itself on the Memory page.
    steps->push_back([=] { load(":/corruption-examples/picture-slabs.json"); });
    steps->push_back([=, this] {
        auto status = CorruptionSession::get().status();
        cockpit->refresh();
        shot(cockpit, "06d-cockpit-picture-starter");
        if (!status.rules.empty())
        {
            SizedMemory sizes;
            sizes.sizes = status.sizes;
            RuleEditor editor(status.rules[0], CorruptionSession::get().regions(), sizes, this);
            editor.show();
            editor.adjustSize();
            shot(&editor, "06e-rule-editor-picture");
        }
        log(QString("picture starter: %1 rules, %2 crashes").arg(status.rules.size()).arg(status.crashes));
        if (auto memory = workshop->memoryPage()->findChild<QComboBox *>("target"))
        {
            int i = memory->findData("picture");
            if (i < 0)
                i = memory->findText("picture", Qt::MatchStartsWith);
            log(QString("picture on the Memory page: entry %1").arg(i));
            if (i >= 0)
            {
                memory->setCurrentIndex(i);
                emit memory->activated(i);
            }
        }
    });
    steps->push_back([=, this] {
        shot(workshop, "06f-workshop-memory-picture");
        shot(window(), "06g-window-picture");
        if (auto memory = workshop->memoryPage()->findChild<QComboBox *>("target"))
        {
            memory->setCurrentIndex(0);
            emit memory->activated(0);
        }
    });
    // The sound chip (#93): the Sound page as the game plays, with settings moved, and with a
    // starter's rules moving them; and one of those rules in the editor.
    steps->push_back([=] {
        CorruptionSession::get().newRecipe({});
        CorruptionSession::get().setActive(true);
    });
    steps->push_back([=, this] {
        openWorkshop(WorkshopPage::Sound);
        workshop->soundPage()->look();
    });
    steps->push_back([=, this] {
        shot(workshop, "06h-workshop-sound");
        auto &session = CorruptionSession::get();
        session.setSound(sound::Pitch, uint8_t(-20), true);
        session.setSound(sound::Muffled, 120, true);
        session.setSound(sound::Voice1Pitch + 2, 32, true);
        session.setSound(sound::Voice1Instrument + 2, 3, true);
        session.setSound(sound::EchoLoudness, 90, true);
        workshop->resize(workshop->width(), 1440);
    });
    steps->push_back([=, this] {
        shot(workshop, "06i-workshop-sound-changed");
        auto now = CorruptionSession::get().sound();
        log(QString("sound: %1 instruments loaded, %2 settings kept, voice 3 plays %3 where the game asked for %4")
                .arg(now.instruments)
                .arg(std::count(now.kept.begin(), now.kept.end(), true))
                .arg(now.playing.voices[2].instrument)
                .arg(now.playing.voices[2].own));
        openWorkshop(WorkshopPage::Recipe);
        workshop->refresh();
        shot(workshop, "06j-workshop-recipe-keeps-sound");
        CorruptionSession::get().setActive(true);
    });
    steps->push_back([] {}); // the guard needs somewhere to go back to
    steps->push_back([=] {
        // It crashed, right after the sliders moved: the game goes back, they stay (#93).
        CorruptionSession::get().setSound(sound::Robot, 30, true);
        CorruptionSession::get().markCrash();
    });
    steps->push_back([=] {
        auto after = CorruptionSession::get().sound();
        log(QString("sound after going back (%1): pitch %2, robot %3")
                .arg(qs(CorruptionSession::get().status().last_crash))
                .arg(int(int8_t(after.now[sound::Pitch])))
                .arg(after.now[sound::Robot]));
        CorruptionSession::get().soundUndo();
        log(QString("sound after Undo: robot %1").arg(CorruptionSession::get().sound().now[sound::Robot]));
        load(":/corruption-examples/sound-drunk-band.json");
        openWorkshop(WorkshopPage::Sound);
    });
    for (int i = 0; i < 3; i++)
        steps->push_back([] {}); // until its rules have fired
    steps->push_back([=, this] {
        shot(workshop, "06k-workshop-sound-rules");
        workshop->resize(workshop->width(), 720);
        auto status = CorruptionSession::get().status();
        log(QString("sound starter: %1 rules, %2 crashes").arg(status.rules.size()).arg(status.crashes));
        if (!status.rules.empty())
        {
            SizedMemory sizes;
            sizes.sizes = status.sizes;
            RuleEditor editor(status.rules[0], CorruptionSession::get().regions(), sizes, this);
            editor.show();
            editor.adjustSize();
            shot(&editor, "06l-rule-editor-sound");
        }
    });
    // The game's sounds change places (#136), stay so over a rollback, and are its own again after Back to Normal.
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto error = session.mixSounds();
        auto now = session.sound();
        log(QString("sounds asked for: %1, mixed: %2, kept: %3 %4").arg(now.orders.size()).arg(now.swaps.size()).arg(now.recipe_swaps.size()).arg(qs(error)));
        openWorkshop(WorkshopPage::Sound);
        workshop->resize(workshop->width(), 1500);
    });
    steps->push_back([] {});
    steps->push_back([=, this] {
        shot(workshop, "06m-workshop-sounds-mixed");
        workshop->resize(workshop->width(), 720);
        CorruptionSession::get().markCrash();
    });
    steps->push_back([=] {
        log(QString("sounds after going back: %1 mixed").arg(CorruptionSession::get().sound().swaps.size()));
        CorruptionSession::get().backToNormal();
    });
    steps->push_back([=] {
        auto now = CorruptionSession::get().sound();
        log(QString("sounds after Back to Normal: %1 mixed, %2 in the recipe").arg(now.swaps.size()).arg(now.recipe_swaps.size()));
    });
    // A live ROM recipe for a while: the instant revert catches what derails (#51).
    steps->push_back([=] { load(":/corruption-examples/rom-code-drip.json"); });
    for (int i = 0; i < 8; i++)
        steps->push_back([] {}); // 12 s of play
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "07-cockpit-code-drip");
        auto status = CorruptionSession::get().status();
        log(QString("code drip: %1 changed, %2 used, %3 put back at once, %4 crashes")
                .arg(status.rom_changed)
                .arg(status.rom_used)
                .arg(status.instant_reverts)
                .arg(status.crashes));
        openWorkshop(WorkshopPage::Rom);
    });
    steps->push_back([=, this] { shot(workshop, "08-workshop-rom"); });
    // Back to normal without stopping (UX-33), by the panel's own buttons: everything, then a rule.
    auto resets = [=, this](const char *when) {
        auto status = CorruptionSession::get().status();
        log(QString("reset, %1: %2 changed, frame %3, %4 changes made, %5, \"%6\"")
                .arg(when)
                .arg(status.rom_changed)
                .arg(status.engine.frame)
                .arg(status.engine.firings)
                .arg(status.engine.active ? "corrupting" : "stopped", QString::fromStdString(status.message)));
    };
    steps->push_back([=, this] {
        resets("before");
        if (auto all = cockpit->findChild<QPushButton *>("reset_and_continue"))
            all->click();
    });
    steps->push_back([=, this] {
        resets("everything");
        cockpit->refresh();
        shot(cockpit, "08a-cockpit-reset-and-on");
    });
    steps->push_back([] {}); // it changes some more
    steps->push_back([=, this] {
        resets("before the rule's");
        if (auto one = cockpit->findChild<QToolButton *>("reset_rule_0"))
            one->click();
    });
    steps->push_back([=] { resets("the rule's"); });
    // Corrupting without a reset (UX-34): a rule that changes the ROM at the start, the box
    // unticked, and most of the RAM as it was a moment before.
    auto ram_before = std::make_shared<std::vector<uint8_t>>();
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        session.setActive(false);
        Rule rule = default_rule();
        rule.name = "at the start";
        auto size = uint32_t(session.status().sizes[size_t(Target::ROM)]);
        rule.range = { Target::ROM, size - 0x100, size - 1 };
        rule.when.type = TriggerType::AtLoad;
        rule.count = 4;
        log(QString("rule at the start: %1").arg(qs(session.addRule(rule))));
        cockpit->refresh();
        if (auto box = cockpit->findChild<QCheckBox *>("reset_at_start"); box && !box->isHidden())
            box->click();
        cockpit->refresh();
        shot(cockpit, "08b-cockpit-start-without-reset");
        *ram_before = session.readMemory(Target::WRAM, 0, 0x20000);
        session.setActive(true);
    });
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto now = session.readMemory(Target::WRAM, 0, 0x20000);
        size_t differ = 0;
        for (size_t i = 0; i < std::min(now.size(), ram_before->size()); i++)
            differ += now[i] != (*ram_before)[i];
        auto status = session.status();
        log(QString("start without a reset: frame %1, %2 ROM bytes changed, %3 of %4 RAM bytes differ")
                .arg(status.engine.frame).arg(status.rom_changed).arg(differ).arg(now.size()));
        session.removeRule(status.rules.size() - 1);
        session.setResetAtStart(true);
        // A new seed every start (UX-42): off, two starts have the same one; on, others. A run's own
        // seed doesn't make the recipe look edited; one typed is kept.
        auto start = [&session] {
            session.setActive(false);
            session.setActive(true);
            return session.status().engine.seed;
        };
        auto was = session.status().engine.seed;
        auto one = start(), two = start();
        session.setNewSeed(true);
        auto edited = session.status().edited;
        auto three = start(), four = start();
        bool same_mark = session.status().edited == edited;
        session.setSeed(was);
        auto five = start();
        log(QString("new seed every start: off %1, on %2, edited mark %3, typed seed %4")
                .arg(one == two ? "same" : "DIFFERENT", three != four && three != one ? "different" : "SAME",
                     same_mark ? "unmoved" : "MOVED", five == was && !session.status().new_seed ? "kept" : "LOST"));
    });
    steps->push_back([=] { CorruptionSession::get().backToNormal(); });
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "09-cockpit-back-to-normal");
        openWorkshop(WorkshopPage::Memory);
        choose(workshop->memoryPage(), "target", "rom");
        choose(workshop->memoryPage(), "mode", "pixels");
        choose(workshop->memoryPage(), "overlay", "code");
    });
    steps->push_back([=, this] { shot(workshop, "10-workshop-memory-rom-code"); });
    // The Workshop as narrow as it goes (#68): nothing cut off.
    steps->push_back([=, this] {
        workshop->resize(workshop->minimumSizeHint());
    });
    steps->push_back([=, this] {
        shot(workshop, "10a-workshop-memory-narrow");
        log(QString("narrowest Workshop: %1 x %2").arg(workshop->width()).arg(workshop->height()));
        workshop->resize(std::max(1000, workshop->minimumSizeHint().width()), 720);
    });
    // Paint (#66): a stroke of STP over the first 1 KB of the ROM, drafted, then applied: the
    // game runs into it, the watch rolls back and the stroke is back in the draft.
    steps->push_back([=, this] {
        auto memory_page = workshop->memoryPage();
        // Paint is done to an area (UX-15): the ROM's first kilobyte.
        if (auto pixels = memory_page->findChild<PixelView *>("pixels"))
        {
            pixels->select(0, 0x3FF);
            memory_page->areasList()->rename("first kilobyte");
        }
        if (auto paint = memory_page->findChild<QPushButton *>("paint"); paint && !paint->isChecked())
            paint->click();
        std::vector<uint32_t> offsets;
        for (uint32_t o = 0; o < 0x400; o++)
            offsets.push_back(o);
        auto &session = CorruptionSession::get();
        session.paint(Target::ROM, offsets, 0xDB);
        session.endStroke();
        memory_page->refresh();
    });
    steps->push_back([=, this] {
        shot(workshop, "10b-workshop-memory-paint-draft");
        if (auto apply = workshop->memoryPage()->findChild<QPushButton *>("apply_paint"))
            apply->click();
    });
    steps->push_back([] {}); // the frames after Apply
    steps->push_back([=, this] {
        workshop->memoryPage()->refresh();
        shot(workshop, "10c-workshop-memory-paint-taken-back");
        auto status = CorruptionSession::get().status();
        log(QString("paint: %1 / %2; draft %3, ROM changed %4")
                .arg(QString::fromStdString(status.message), QString::fromStdString(status.message_detail))
                .arg(CorruptionSession::get().draftSize())
                .arg(status.rom_changed));
        cockpit->refresh();
        shot(cockpit, "10d-cockpit-paint-taken-back");
    });
    // The eraser: half of the drafted stroke rubbed out again.
    steps->push_back([=, this] {
        auto memory_page = workshop->memoryPage();
        if (auto eraser = memory_page->findChild<QPushButton *>("eraser"); eraser && eraser->isVisible())
            eraser->setChecked(true);
        std::vector<uint32_t> offsets;
        for (uint32_t o = 0x200; o < 0x400; o++)
            offsets.push_back(o);
        auto &session = CorruptionSession::get();
        session.erasePaint(Target::ROM, offsets);
        session.endStroke();
        memory_page->refresh();
    });
    steps->push_back([=, this] {
        shot(workshop, "10e-workshop-memory-eraser");
        log(QString("eraser: draft %1").arg(CorruptionSession::get().draftSize()));
        if (auto eraser = workshop->memoryPage()->findChild<QPushButton *>("eraser"))
            eraser->setChecked(false);
    });
    steps->push_back([=, this] {
        choose(workshop->memoryPage(), "target", "vram");
        choose(workshop->memoryPage(), "mode", "tiles");
    });
    steps->push_back([=, this] {
        shot(workshop, "11-workshop-memory-vram-tiles");
        openWorkshop(WorkshopPage::Functions);
    });
    steps->push_back([=, this] {
        auto page = workshop->functionsPage();
        page->refresh();
        shot(workshop, "12-workshop-functions");
        // The busiest one selected and protected.
        if (auto table = page->findChild<QTableWidget *>("functions"); table && table->rowCount())
            table->selectRow(0);
        if (auto protect = page->findChild<QCheckBox *>("protect"); protect && protect->isEnabled())
            protect->setChecked(true);
        // Skipped in half its frames (#105): a rule, until the picture is taken.
        if (auto skip = page->findChild<QSlider *>("skip"); skip && skip->isEnabled())
            skip->setValue(50);
    });
    steps->push_back([=, this] {
        auto page = workshop->functionsPage();
        shot(workshop, "13-workshop-functions-selected");
        if (auto skip = page->findChild<QSlider *>("skip"))
            skip->setValue(0);
        if (auto change = page->findChild<QPushButton *>("change"); change && change->isEnabled())
            change->click();
    });
    steps->push_back([=, this] {
        if (auto editor = workshop->functionsPage()->findChild<QDialog *>("function_editor"))
        {
            if (auto lines = editor->findChild<QTableWidget *>("lines"); lines && lines->rowCount())
                lines->selectRow(0);
            QApplication::processEvents();
            shot(editor, "14-function-editor");
            if (QFile audit(dir + "/audit-editor.txt"); audit.open(QIODevice::Append | QIODevice::Text))
                for (auto &issue : ui::audit(editor))
                    audit.write(QString("change it: %1\n").arg(issue).toUtf8());
        }
        // Trying ahead (#78) needs corruption on: a gentle recipe, then the first line.
        load(":/corruption-examples/gentle-wram-noise.json");
    });
    steps->push_back([=, this] {
        if (auto editor = workshop->functionsPage()->findChild<QDialog *>("function_editor"))
            if (auto try_button = editor->findChild<QPushButton *>("try"); try_button && try_button->isEnabled())
                try_button->click(); // the answer comes between frames
    });
    steps->push_back([=, this] {
        if (auto editor = workshop->functionsPage()->findChild<QDialog *>("function_editor"))
        {
            QApplication::processEvents();
            shot(editor, "14a-function-editor-tried");
            if (auto line = static_cast<ui::StatusLine *>(editor->findChild<QWidget *>("try_line")); line)
                if (QFile out(dir + "/try.txt"); out.open(QIODevice::WriteOnly | QIODevice::Text))
                    out.write((line->isVisible() ? line->text() : QString("(hidden)")).toUtf8());
            editor->close();
        }
        CorruptionSession::get().backToNormal();
        if (auto show = workshop->functionsPage()->findChild<QPushButton *>("show"); show && show->isEnabled())
            show->click();
    });
    steps->push_back([=, this] {
        shot(workshop, "15-workshop-memory-functions");
        // The game's scripts (#43), where the busiest engine's commands start, when one is known.
        choose(workshop->memoryPage(), "mode", "hex"); // a script's bytes are few: numbers show them
        choose(workshop->memoryPage(), "overlay", "scripts");
        if (auto first = CorruptionSession::get().firstScriptPlace())
            if (auto go = workshop->memoryPage()->findChild<QLineEdit *>("goto"))
            {
                go->setText(QString("0x%1").arg(*first, 6, 16, QChar('0')));
                emit go->returnPressed();
            }
    });
    steps->push_back([=, this] {
        shot(workshop, "15a-workshop-memory-scripts");
        // Work RAM's state variables (#28), at the busiest one's first place.
        choose(workshop->memoryPage(), "target", "wram");
        choose(workshop->memoryPage(), "overlay", "states");
        if (auto first = CorruptionSession::get().firstStatePlace())
            if (auto go = workshop->memoryPage()->findChild<QLineEdit *>("goto"))
            {
                go->setText(QString("0x%1").arg(*first, 5, 16, QChar('0')));
                emit go->returnPressed();
            }
    });
    steps->push_back([=, this] {
        shot(workshop, "15b-workshop-memory-states");
        // A range pasted from a RAM map (UX-35).
        if (auto go = workshop->memoryPage()->findChild<QLineEdit *>("goto"))
        {
            go->setText("$7E160E-$7E1619");
            emit go->returnPressed();
        }
        workshop->memoryPage()->refresh();
        shot(workshop, "15c-workshop-memory-go-to");
        // The selection's size typed (UX-37).
        log(QString("resize: \"%1\"").arg(workshop->memoryPage()->areasList()->resizeTo("64")));
        workshop->memoryPage()->refresh();
        shot(workshop, "15d-workshop-memory-resized");
        choose(workshop->memoryPage(), "target", "rom");
        openWorkshop(WorkshopPage::Safety);
    });
    steps->push_back([=, this] {
        shot(workshop, "16-workshop-safety");
        openWorkshop(WorkshopPage::Sharing);
    });
    // Find a value (#89): Start, then two answers while the game runs.
    auto find_click = [=, this](const char *name) {
        if (auto b = workshop->findPage()->findChild<QPushButton *>(name); b && b->isEnabled())
            b->click();
    };
    steps->push_back([=, this] { shot(workshop, "17-workshop-sharing"); });
    part(2);
    steps->push_back([=, this] {
        openWorkshop(WorkshopPage::Find);
        find_click("find_start");
    });
    steps->push_back([=, this] {
        find_click("find_changed");
        workshop->refresh();
    });
    steps->push_back([=, this] {
        find_click("find_changed"); // places that go on changing
        workshop->refresh();
        shot(workshop, "17e-workshop-find");
        // Who sets it (#112)? Of the first place left: nothing yet, then what the next half second shows.
        if (auto table = workshop->findPage()->findChild<QTableWidget *>("find_places"); table && table->rowCount())
            for (int r = table->rowCount() - 1; r >= 0; r--)
                if (r == 0 || table->item(r, 1)->text() != table->item(r, 2)->text())
                    {
                    if (r || table->selectedItems().isEmpty())
                        table->selectRow(r); // the first that moves
                }
        find_click("find_who");
    });
    steps->push_back([=, this] {
        if (auto window = workshop->findChild<QDialog *>("writers_window"))
        {
            shot(window, "17h3-who-sets-it");
            auto found = CorruptionSession::get().writes();
            for (auto &w : found.writers)
                log(QString("who sets it: %1 in %2, %3 times, %4 lines before").arg(qs(w.line.text), qs(w.line.in)).arg(w.w.times).arg(w.before.size()));
            if (auto change = window->findChild<QPushButton *>("change"); change && change->isEnabled())
            {
                change->click();
                if (auto editor = window->findChild<QDialog *>("function_editor"))
                {
                    shot(editor, "17h4-who-sets-it-change");
                    editor->close();
                }
            }
            window->close();
        }
        else
            log("who sets it: no window");
        CorruptionSession::get().findStop();
        // One bit (#90): the same search for a flag.
        if (auto size = workshop->findPage()->findChild<QComboBox *>("find_size"))
            size->setCurrentIndex(2);
        find_click("find_start");
    });
    steps->push_back([=, this] {
        find_click("find_changed");
        workshop->refresh();
    });
    steps->push_back([=, this] {
        find_click("find_same");
        workshop->refresh();
        if (auto table = workshop->findPage()->findChild<QTableWidget *>("find_places"); table && table->rowCount())
            table->selectRow(0);
        shot(workshop, "17f-workshop-find-bit");
        // Make a Trigger…: its dialog, then a trigger of the first bit left, and a rule that
        // waits for it on that bit's own byte.
        auto state = CorruptionSession::get().findState(1);
        QTimer::singleShot(0, this, [=, this] {
            if (auto dialog = workshop->findPage()->findChild<QDialog *>("find_trigger_dialog"))
            {
                if (auto name = dialog->findChild<QLineEdit *>("trigger_name"))
                    name->setText("Airborne");
                shot(dialog, "17g-find-make-trigger");
                dialog->reject();
            }
        });
        find_click("find_trigger");
        if (!state.hits.empty())
        {
            auto &hit = state.hits[0];
            log(QString("make trigger: %1")
                    .arg(qs(CorruptionSession::get().findMakeTrigger("Airborne", hit.offset, hit.bit, TriggerTest::Is, 1))));
            Rule rule = default_rule();
            rule.name = "only in the air";
            rule.range = { Target::WRAM, hit.offset, hit.offset };
            rule.bits = hit.bit >= 0 ? uint8_t(1u << hit.bit) : uint8_t(0xFF);
            rule.op = { .type = OpType::Fill, .value = 0 };
            rule.when = { .type = TriggerType::EveryFrames, .every = 1 };
            rule.when.only_while = "Airborne";
            SizedMemory sizes;
            sizes.sizes = CorruptionSession::get().status().sizes;
            RuleEditor editor(rule, CorruptionSession::get().regions(), sizes, this);
            editor.setTriggers(CorruptionSession::get().triggers());
            editor.show();
            editor.adjustSize();
            shot(&editor, "17h-rule-editor-trigger");
        }
        if (auto size = workshop->findPage()->findChild<QComboBox *>("find_size"))
            size->setCurrentIndex(0);
        CorruptionSession::get().findStop();
        find_click("find_across"); // #103: asked now, answered between two frames
    });
    steps->push_back([=, this] {
        workshop->refresh();
        auto state = CorruptionSession::get().findState(5);
        log(QString("d-pad: %1, %2 places; %3").arg(state.steering ? "still asking" : "answered").arg(state.left).arg(qs(state.steer_news)));
        shot(workshop, "17h2-workshop-find-steer");
        CorruptionSession::get().findStop();
        // Keep a golden moment (#47): from the cockpit, as a player would.
        if (auto keep = cockpit->findChild<QPushButton *>("keep_moment"); keep && keep->isEnabled())
            keep->click();
        // The Triggers page (UX-25), with the one just made and another on a number.
        log(QString("new trigger: %1").arg(qs(CorruptionSession::get().saveTrigger({}, "Tour number", low_trigger(200)))));
        openWorkshop(WorkshopPage::Triggers);
    });
    steps->push_back([=, this] {
        workshop->refresh();
        shot(workshop, "17i-workshop-triggers");
        QTimer::singleShot(0, this, [=, this] {
            if (auto dialog = workshop->triggersPage()->findChild<QDialog *>("trigger_dialog"))
            {
                shot(dialog, "17j-edit-trigger");
                dialog->reject();
            }
        });
        if (auto edit = workshop->triggersPage()->findChild<QPushButton *>("edit_trigger"); edit && edit->isEnabled())
            edit->click();
        auto &session = CorruptionSession::get();
        log(QString("rename trigger: %1").arg(qs(session.saveTrigger("Tour number", "Tour number 2", session.triggers()["Tour number"]))));
        QStringList names;
        for (auto &l : session.lookAtTriggers())
            names << qs(l.name) + (l.reads ? "" : " (no such place)");
        log("triggers: " + names.join(", "));
        // A recipe shared with its trigger, taken back in once the trigger is gone, and once it
        // means something else (UX-26); then the panel's notice for one that's missing.
        auto before = session.status().rules.size();
        Rule waits = default_rule();
        waits.name = "waits";
        waits.when.only_while = "Tour number 2";
        log(QString("rule on a trigger: %1").arg(qs(session.addRule(waits))));
        auto file = (dir + "/tour-trigger.s9xrecipe").toStdString();
        log(QString("share with a trigger: %1").arg(qs(session.shareRecipe(file))));
        log(QString("delete trigger: %1").arg(qs(session.deleteTrigger("Tour number 2"))));
        cockpit->refresh();
        shot(cockpit, "17k-cockpit-missing-trigger");
        for (int time = 0; time < 2; time++)
        {
            std::string as;
            TriggerImport brought;
            auto err = session.importRecipe(file, as, brought);
            QStringList got;
            for (auto &a : brought.added)
                got << qs(a);
            for (auto &[was, now] : brought.renamed)
                got << qs(was) + " as " + qs(now);
            log(QString("import with a trigger: %1 (%2), missing now: %3")
                    .arg(qs(err), got.join(", ")).arg(session.status().missing_triggers.size()));
            auto other = low_trigger(150);
            log(QString("change it: %1").arg(qs(session.saveTrigger("Tour number 2", "Tour number 2", other))));
        }
        log(QString("rules: %1, then %2").arg(before).arg(session.status().rules.size()));
    });
    // The Script page (UX-41): an example in use, then with a mistake; its trigger picked in a rule
    // (UX-38), a trigger on several values (UX-39), and what resets everything (UX-40).
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        MemoryTrigger several = low_trigger(0);
        several.test = TriggerTest::AnyOf;
        several.values = { { 11, 12 }, { 15, 19 } };
        log(QString("trigger on several values: %1").arg(qs(session.saveTrigger({}, "Jumping", several))));
        openWorkshop(WorkshopPage::Script);
        workshop->scriptPage()->insertExample(0);
        log(QString("script triggers: %1").arg(session.status().script_triggers.size()));
    });
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        workshop->refresh();
        shot(workshop, "17n-workshop-script");
        auto text = workshop->scriptPage()->findChild<QPlainTextEdit *>("script_text");
        auto worked = text->toPlainText();
        text->setPlainText(QString(worked).replace("count += 1", "cuont += 1"));
        workshop->scriptPage()->apply();
        shot(workshop, "17o-workshop-script-mistake");
        text->setPlainText(worked);
        workshop->scriptPage()->apply();
        Rule rule = default_rule();
        rule.name = "every third jump";
        rule.when = { .type = TriggerType::TurnsTrue, .turns = "Every third" };
        SizedMemory sizes;
        sizes.sizes = session.status().sizes;
        RuleEditor editor(rule, session.regions(), sizes, this);
        editor.setTriggers(session.triggers(), session.status().script_triggers);
        editor.show();
        editor.adjustSize();
        shot(&editor, "17p-rule-editor-turns");
        TriggerDialog values(*control, "Jumping", session.triggers()["Jumping"], this);
        values.show();
        shot(&values, "17q-trigger-several-values");
        StrengthMapDialog resets(std::vector<MapInput>{ { .trigger = "Every third" } }, this);
        resets.setTriggers(session.triggers(), session.status().script_triggers);
        resets.show();
        shot(&resets, "17r-reset-inputs");
        session.setScript({});
        session.deleteTrigger("Jumping");
    });
    // Try (UX-28), on the ROM: changed once, and put back when the editor closes.
    steps->push_back([=, this] {
        Rule rule = default_rule();
        rule.name = "tried";
        auto size = uint32_t(CorruptionSession::get().status().sizes[size_t(Target::ROM)]);
        rule.range = { Target::ROM, size - 0x100, size - 1 };
        rule.op = { .type = OpType::Bitflip, .mask = 0xFF };
        rule.count = 4;
        SizedMemory sizes;
        sizes.sizes = CorruptionSession::get().status().sizes;
        auto editor = new RuleEditor(rule, CorruptionSession::get().regions(), sizes, this);
        editor->setObjectName("tour_try");
        editor->setTryer(tryer.get());
        editor->show();
        log(QString("try: ROM changed before %1").arg(CorruptionSession::get().status().rom_changed));
        if (auto button = editor->findChild<QPushButton *>("try"))
            button->click();
    });
    steps->push_back([=, this] {
        auto editor = findChild<QDialog *>("tour_try");
        if (!editor)
            return;
        log(QString("try: \"%1\" ROM changed %2").arg(tryer->news().text).arg(CorruptionSession::get().status().rom_changed));
        shot(editor, "17k2-rule-editor-try");
        editor->reject();
        editor->deleteLater();
        log(QString("try: ROM changed after %1").arg(CorruptionSession::get().status().rom_changed));
    });
    // The Viewers page (#54), and a stand-in backend's viewers reaching the real session.
    steps->push_back([=, this] {
        crowd::Settings s;
        s.backend_url = qgetenv("SNES9X_UI_TOUR_BACKEND").toStdString();
        s.backend = !s.backend_url.empty();
        s.gap_s = 0;
        log(QString("viewers: %1 %2").arg(s.backend ? "on" : "off", qs(crowd->setViewers(s))));
        openWorkshop(WorkshopPage::Viewers);
    });
    steps->push_back([=, this] {
        workshop->refresh();
        shot(workshop, "17l-workshop-viewers");
        auto v = crowd->viewers();
        auto s = CorruptionSession::get().status();
        log(QString("viewers: %1 last \"%2\" chaos %3 first rule %4")
                .arg(qs(v.backend.words), qs(v.news.last)).arg(s.intensity)
                .arg(s.rules.empty() ? "none" : s.rules[0].enabled ? "on" : "off"));
        cockpit->refresh();
        shot(cockpit, "17m-cockpit-viewers");
        CorruptionSession::get().setIntensity(1.0);
        CorruptionSession::get().setRuleEnabled(0, true);
        crowd->setViewers({});
    });
    part(3);
    // Who is on the screen (#104). With SNES9X_UI_TOUR_STATE, a saved state to look at: a title
    // screen has nobody.
    auto cast_click = [=, this](const char *name) {
        auto b = workshop->castPage()->findChild<QPushButton *>(name);
        if (b && b->isEnabled())
            b->click();
        return b && b->isEnabled();
    };
    for (int i = 0; i < 4; i++)
        steps->push_back([] {});
    steps->push_back([] { CorruptionSession::get().keepMoment(); }); // to mix into the scene to come (#132)
    steps->push_back([] {});
    steps->push_back([=, this] {
        if (auto file = getenv("SNES9X_UI_TOUR_STATE"))
            app.loadState(std::string(file));
        openWorkshop(WorkshopPage::Cast);
    });
    steps->push_back([=, this] { cast_click("cast_look"); });
    steps->push_back([=, this] { shot(workshop, "17n-workshop-characters-looking"); });
    steps->push_back([] {});
    steps->push_back([] {});
    steps->push_back([] {});
    steps->push_back([=, this] {
        workshop->refresh();
        auto state = CorruptionSession::get().castState();
        log(QString("characters: %1, %2 found; %3").arg(state.looking ? "still looking" : "answered").arg(state.cast.size()).arg(qs(state.news)));
        size_t rules = CorruptionSession::get().status().rules.size();
        cast_click("cast_mirrors");
        shot(workshop, "17o-workshop-characters");
        log(QString("characters: %1 rules more").arg(CorruptionSession::get().status().rules.size() - rules));
        while (CorruptionSession::get().status().rules.size() > rules)
            CorruptionSession::get().removeRule(CorruptionSession::get().status().rules.size() - 1);
    });
    // One of them in hand (#129): held elsewhere, then thrown.
    auto hand_from = std::make_shared<CastScene>();
    auto who_held = std::make_shared<size_t>(0);
    auto hand_says = [=, this](const char *when) {
        auto now = CorruptionSession::get().castScene();
        if (*who_held < now.spots.size() && *who_held < hand_from->spots.size())
            log(QString("hand: %1, %2 across and %3 down from where it stood%4").arg(when).arg(now.spots[*who_held].left - hand_from->spots[*who_held].left)
                    .arg(now.spots[*who_held].top - hand_from->spots[*who_held].top).arg(now.spots[*who_held].shown ? "" : ", NOT THERE"));
    };
    steps->push_back([=, this] {
        auto cast = CorruptionSession::get().castState().cast;
        while (*who_held < cast.size() && (cast[*who_held].you || cast[*who_held].x.empty() || cast[*who_held].y.empty()))
            ++*who_held;
        *hand_from = CorruptionSession::get().castScene();
        log(QString("hand: takes %1 of %2 %3").arg(*who_held + 1).arg(cast.size()).arg(qs(CorruptionSession::get().castGrab(*who_held))));
        CorruptionSession::get().castDrag(48, 40);
    });
    steps->push_back([=, this] {
        hand_says("held");
        shot(workshop, "17o2-workshop-characters-held");
        for (auto &issue : ui::audit(workshop->castPage()))
            log("characters audit: " + issue);
        CorruptionSession::get().castDrop(3, -1);
    });
    auto looking_since = std::make_shared<QElapsedTimer>();
    steps->push_back([=, this] {
        hand_says("thrown");
        workshop->castPage()->findChild<QTableWidget *>("cast")->selectRow(int(*who_held));
        cast_click("cast_selves");
        looking_since->start();
    });
    // What else could that one be (#130)?
    auto self_looks = std::make_shared<int>(0);
    auto until_selves = std::make_shared<std::function<void()>>();
    *until_selves = [=, this] {
        if (CorruptionSession::get().selves().looking && ++*self_looks < 160)
            steps->insert(steps->begin(), *until_selves);
    };
    steps->push_back(*until_selves);
    steps->push_back([=, this] {
        auto w = workshop->castPage()->findChild<QDialog *>("selves_window");
        auto s = CorruptionSession::get().selves();
        log(QString("selves: %1 tried, %2 pictures, %3 s %4").arg(s.tried).arg(s.found.size()).arg(looking_since->elapsed() / 1000.0).arg(qs(s.news)));
        if (!w)
            return log("selves: NO WINDOW");
        if (auto list = w->findChild<QListWidget *>("finds"); list->count())
            list->setCurrentRow(list->count() / 2);
    });
    steps->push_back([=, this] {
        auto w = workshop->castPage()->findChild<QDialog *>("selves_window");
        shot(w, "17o3-selves");
        for (auto &issue : ui::audit(w))
            log("selves audit: " + issue);
        w->findChild<QPushButton *>("keep")->click();
        log(QString("selves: kept, %1 rules").arg(CorruptionSession::get().status().rules.size()));
    });
    steps->push_back([=, this] {
        shot(workshop, "17o4-characters-became");
        auto w = workshop->castPage()->findChild<QDialog *>("selves_window");
        w->findChild<QPushButton *>("undo")->click();
        log(QString("selves: taken back, %1 rules, %2 in").arg(CorruptionSession::get().status().rules.size()).arg(CorruptionSession::get().selves().in));
        w->close();
        cast_click("cast_looks");
        looking_since->start();
        *self_looks = 0;
    });
    // Everybody drawn as something else (#137): one put in, and taken back.
    auto until_looks = std::make_shared<std::function<void()>>();
    *until_looks = [=, this] {
        if (CorruptionSession::get().looks(Lens::Drawn).looking && ++*self_looks < 160)
            steps->insert(steps->begin(), *until_looks);
    };
    steps->push_back(*until_looks);
    steps->push_back([=, this] {
        auto w = workshop->castPage()->findChild<QDialog *>("looks_window");
        auto s = CorruptionSession::get().looks(Lens::Drawn);
        log(QString("looks: %1 tried, %2 pictures, %3 s %4").arg(s.tried).arg(s.found.size()).arg(looking_since->elapsed() / 1000.0).arg(qs(s.news)));
        if (auto list = w ? w->findChild<QListWidget *>("finds") : nullptr; list && list->count())
            list->setCurrentRow(list->count() / 2);
    });
    steps->push_back([=, this] {
        if (auto w = workshop->castPage()->findChild<QDialog *>("looks_window"))
        {
            shot(w, "17o4b-looks");
            for (auto &issue : ui::audit(w))
                log("looks audit: " + issue);
            w->findChild<QPushButton *>("once")->click();
        }
    });
    steps->push_back([=, this] {
        if (auto w = workshop->castPage()->findChild<QDialog *>("looks_window"))
        {
            log(QString("looks: %1 in").arg(CorruptionSession::get().looks(Lens::Drawn).in));
            w->findChild<QPushButton *>("undo")->click();
        }
    });
    steps->push_back([=, this] {
        if (auto w = workshop->castPage()->findChild<QDialog *>("looks_window"))
        {
            log(QString("looks: taken back, %1 in").arg(CorruptionSession::get().looks(Lens::Drawn).in));
            w->close();
        }
        cast_click("cast_does");
        looking_since->start();
        *self_looks = 0;
    });
    // And what could it do (#131)?
    auto until_does = std::make_shared<std::function<void()>>();
    *until_does = [=, this] {
        if (CorruptionSession::get().whatIfs().looking && ++*self_looks < 160)
            steps->insert(steps->begin(), *until_does);
    };
    steps->push_back(*until_does);
    steps->push_back([=, this] {
        auto w = workshop->functionsPage()->findChild<QDialog *>("what_if_window");
        auto s = CorruptionSession::get().whatIfs();
        log(QString("does: about %1, %2 tried, %3 pictures, %4 s %5").arg(qs(s.about)).arg(s.tried).arg(s.found.size()).arg(looking_since->elapsed() / 1000.0).arg(qs(s.news)));
        if (!w)
            return log("does: NO WINDOW");
        if (auto list = w->findChild<QListWidget *>("pictures"); list->count())
            list->setCurrentRow(list->count() / 2);
    });
    steps->push_back([=, this] {
        if (auto w = workshop->functionsPage()->findChild<QDialog *>("what_if_window"))
        {
            shot(w, "17o5-does");
            w->close();
        }
        openWorkshop(WorkshopPage::Moments);
        workshop->refresh();
    });
    // A kept moment mixed into this one (#132).
    steps->push_back([=, this] {
        shot(workshop, "17o6-workshop-moments");
        auto mix = workshop->momentsPage()->findChild<QPushButton *>("mix_moment");
        if (!mix || !mix->isEnabled())
            return log("mix: NOT THERE");
        mix->click();
        looking_since->start();
        *self_looks = 0;
    });
    auto until_mix = std::make_shared<std::function<void()>>();
    *until_mix = [=, this] {
        if (CorruptionSession::get().mixes().looking && ++*self_looks < 160)
            steps->insert(steps->begin(), *until_mix);
    };
    steps->push_back(*until_mix);
    steps->push_back([=, this] {
        auto w = workshop->momentsPage()->findChild<QDialog *>("mix_window");
        auto s = CorruptionSession::get().mixes();
        log(QString("mix: %1 tried, %2 pictures, %3 s %4").arg(s.tried).arg(s.found.size()).arg(looking_since->elapsed() / 1000.0).arg(qs(s.news)));
        if (auto list = w ? w->findChild<QListWidget *>("finds") : nullptr; list && list->count())
            list->setCurrentRow(list->count() / 2);
    });
    steps->push_back([=, this] {
        if (auto w = workshop->momentsPage()->findChild<QDialog *>("mix_window"))
        {
            shot(w, "17o7-mix");
            for (auto &issue : ui::audit(w))
                log("mix audit: " + issue);
            w->findChild<QPushButton *>("once")->click();
            size_t in = CorruptionSession::get().mixes().in;
            w->findChild<QPushButton *>("undo")->click();
            log(QString("mix: %1 in, then %2").arg(in).arg(CorruptionSession::get().mixes().in));
            w->close();
        }
        openWorkshop(WorkshopPage::Functions);
    });
    // What the processor gets wrong (#138): the same.
    auto worn_steps = [=, this](Lens lens) {
    const QString called = lens == Lens::Worn ? "worn" : "one sum";
    auto window = [this, lens] { return lens == Lens::Worn ? worn : one_sum; };
    auto until_worn = std::make_shared<std::function<void()>>();
    *until_worn = [=, this] {
        if (CorruptionSession::get().looks(lens).looking && ++*self_looks < 400)
            steps->insert(steps->begin(), *until_worn);
    };
        steps->push_back([=, this] {
            workshop->functionsPage()->findChild<QAction *>(lens == Lens::Worn ? "worn_many" : "worn_one")->trigger();
            looking_since->start();
            *self_looks = 0;
        });
        steps->push_back(*until_worn);
        steps->push_back([=, this] {
            auto s = CorruptionSession::get().looks(lens);
            log(called + QString(": %1 tried, %2 pictures, %3 s %4").arg(s.tried).arg(s.found.size()).arg(looking_since->elapsed() / 1000.0).arg(qs(s.news)));
            if (auto list = window()->findChild<QListWidget *>("finds"); list && list->count())
                list->setCurrentRow(list->count() / 2);
        });
        steps->push_back([=, this] {
            shot(window(), lens == Lens::Worn ? "17o4c-worn" : "17o4d-one-sum");
            for (auto &issue : ui::audit(window()))
                log(called + " audit: " + issue);
            window()->findChild<QPushButton *>("once")->click();
        });
        steps->push_back([=, this] {
            log(called + QString(": %1 in, wrong by %2").arg(CorruptionSession::get().looks(lens).in).arg(int(CorruptionSession::get().readMemory(Target::CPU, lens == Lens::Worn ? 0 : uint32_t(cpu::OnePlaces), 1).at(0))));
            if (auto slider = window()->findChild<QSlider *>("turn"))
            {
                slider->setValue(20);
                log(called + QString(": turned to %1").arg(int(CorruptionSession::get().readMemory(Target::CPU, uint32_t(cpu::OnePlaces), 1).at(0))));
                shot(window(), "17o4e-one-sum-turned");
            }
            if (lens != Lens::OneSum)
                return window()->findChild<QPushButton *>("undo")->click();
            // Another on top, then a crash: the guard takes that one out, and the first can still be turned and taken back.
            auto list = window()->findChild<QListWidget *>("finds");
            list->setCurrentRow(0);
            window()->findChild<QPushButton *>("once")->click();
        });
        if (lens == Lens::OneSum)
        {
            auto say = [=](const char *when) {
                auto s = CorruptionSession::get().looks(lens);
                auto b = CorruptionSession::get().readMemory(Target::CPU, uint32_t(cpu::OnePlaces), 8);
                log(called + QString(": %1: %2 in, off %3; places wrong by %4 and %5; %6").arg(when).arg(s.in).arg(s.off ? QString::number(*s.off) : "none").arg(int(b.at(0))).arg(int(b.at(4))).arg(qs(CorruptionSession::get().status().last_crash)));
            };
            for (int i = 0; i < 4; i++)
                steps->push_back([] {});
            steps->push_back([=] {
                say("two");
                CorruptionSession::get().markCrash();
            });
            steps->push_back([] {});
            steps->push_back([=, this] {
                say("after a crash, a rule's doing");
                CorruptionSession::get().markCrash();
            });
            steps->push_back([] {});
            steps->push_back([=, this] {
                say("after the next");
                window()->findChild<QPushButton *>("undo")->click();
            });
        }
        steps->push_back([=, this] {
            log(called + QString(": taken back, %1 in, wrong by %2").arg(CorruptionSession::get().looks(lens).in).arg(int(CorruptionSession::get().readMemory(Target::CPU, lens == Lens::Worn ? 0 : uint32_t(cpu::OnePlaces), 1).at(0))));
            window()->close();
        });
    };
    worn_steps(Lens::OneSum); // first: a worn processor can leave the game standing still
    worn_steps(Lens::Worn);
    // A rule that picks from the functions that show finds them out by itself (#107).
    steps->push_back([=] { load(":/corruption-examples/rom-skipped-beats.json"); });
    for (int i = 0; i < 12; i++)
        steps->push_back([] {});
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "17r-cockpit-skipped-beats");
        auto status = CorruptionSession::get().status();
        auto e = CorruptionSession::get().effects();
        size_t showing = 0;
        for (auto &r : CorruptionSession::get().functions())
            showing += r.effect && shows_and_goes_on(*r.effect);
        log(QString("skipped beats: %1 bytes changed now, %2 crashes, %3 functions show, finding %4 (%5 of %6)")
                .arg(status.rom_changed)
                .arg(status.crashes)
                .arg(showing)
                .arg(e.looking ? "on" : "done")
                .arg(e.tried)
                .arg(e.of));
        if (!status.rules.empty())
        {
            SizedMemory sizes;
            sizes.sizes = status.sizes;
            RuleEditor editor(status.rules[0], CorruptionSession::get().regions(), sizes, this);
            editor.show();
            editor.adjustSize();
            shot(&editor, "17s-rule-editor-showing");
        }
        load(":/corruption-examples/gentle-wram-noise.json");
    });
    // What does each function do (#106), in the same scene.
    steps->push_back([=, this] {
        workshop->functionsPage()->refresh();
        if (auto look = workshop->functionsPage()->findChild<QPushButton *>("effects"); look && look->isEnabled())
            look->click();
    });
    steps->push_back([=, this] { shot(workshop, "17p-workshop-effects-looking"); });
    for (int i = 0; i < 18; i++) // 9 s: it takes two to five
        steps->push_back([] {});
    steps->push_back([=, this] {
        auto page = workshop->functionsPage();
        page->updateRows();
        auto e = CorruptionSession::get().effects();
        auto rows = CorruptionSession::get().functions();
        log(QString("effects: %1, %2 of %3 tried; %4").arg(e.looking ? "still looking" : "answered").arg(e.tried).arg(e.of).arg(qs(e.news)));
        if (auto show = page->findChild<QComboBox *>("show_filter"))
            show->setCurrentText(tr("Does something"));
        auto table = page->findChild<QTableWidget *>("functions");
        for (int i = 0, n = 0; table && i < table->rowCount(); i++)
            if (!table->isRowHidden(i) && ++n <= 2)
                table->selectRow(i);
        QApplication::processEvents();
        shot(workshop, "17q-workshop-effects");
        // What does each line of it do (#108).
        if (auto change = page->findChild<QPushButton *>("change"); change && change->isEnabled())
            change->click();
        if (auto editor = page->findChild<QDialog *>("function_editor"))
            if (auto lines = editor->findChild<QPushButton *>("try_lines"))
                lines->click();
        if (auto show = page->findChild<QComboBox *>("show_filter"))
            show->setCurrentIndex(0);
    });
    auto tried = std::make_shared<int>(0);
    auto until_tried = std::make_shared<std::function<void()>>();
    *until_tried = [=, this] {
        if (CorruptionSession::get().triedEach().looking && ++*tried < 60)
            steps->insert(steps->begin(), *until_tried);
    };
    steps->push_back(*until_tried);
    steps->push_back([] {}); // the window looks twice a second
    steps->push_back([=, this] {
        auto t = CorruptionSession::get().triedEach();
        log(QString("lines: %1, %2 of %3 tried; %4").arg(t.looking ? "still looking" : "answered").arg(t.found.size()).arg(t.of).arg(qs(t.news)));
        if (auto editor = workshop->functionsPage()->findChild<QDialog *>("function_editor"))
        {
            if (auto lines = editor->findChild<QTableWidget *>("lines"); lines && lines->rowCount())
            {
                lines->sortByColumn(4, Qt::AscendingOrder);
                lines->selectRow(0);
            }
            QApplication::processEvents();
            shot(editor, "17t-function-editor-lines");
            if (QFile audit(dir + "/audit-editor.txt"); audit.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Append))
                for (auto &issue : ui::audit(editor))
                    audit.write(QString("change it, tried: %1\n").arg(issue).toUtf8());
            editor->close();
        }
    });
    // Surprise Me (#109).
    auto surprised = std::make_shared<int>(0);
    auto looked_for = std::make_shared<double>(0);
    steps->push_back([=, this] {
        openWorkshop(WorkshopPage::Functions);
        if (auto surprise = workshop->functionsPage()->findChild<QPushButton *>("surprise"); surprise && surprise->isEnabled())
            surprise->click();
        looking_since->start();
    });
    steps->push_back([=, this] {
        workshop->functionsPage()->updateRows();
        shot(workshop, "17u-workshop-surprise-looking");
    });
    auto until_surprised = std::make_shared<std::function<void()>>();
    *until_surprised = [=, this] {
        *looked_for = looking_since->elapsed() / 1000.0; // to a step
        auto s = CorruptionSession::get().surprised();
        if (*surprised % 5 == 4)
            log(QString("surprise at %1 s: %2").arg(*looked_for).arg(qs(s.doing)));
        if (s.looking && ++*surprised < 100)
            steps->insert(steps->begin(), *until_surprised);
    };
    steps->push_back(*until_surprised);
    steps->push_back([=, this] {
        auto s = CorruptionSession::get().surprised();
        QStringList what;
        for (auto &w : s.what)
            what << qs(w);
        auto status = CorruptionSession::get().status();
        log(QString("surprise: %1 after %2 s; %3; %4 bytes of the ROM changed, %5 crashes")
                .arg(s.looking ? "still looking" : s.what.empty() ? qs(s.news) : "found").arg(*looked_for).arg(what.join(", "))
                .arg(status.rom_changed).arg(status.crashes));
        workshop->functionsPage()->updateRows();
        shot(workshop, "17v-workshop-surprise");
    });
    // Slow Rot (#113), faster than its menu has it: three lines, one back, then all of them.
    auto rot_looks = std::make_shared<int>(0);
    steps->push_back([=, this] {
        log(QString("slow rot: start %1").arg(qs(CorruptionSession::get().rot(3))));
        looking_since->start();
    });
    auto until_rotted = std::make_shared<std::function<void()>>();
    *until_rotted = [=, this] {
        workshop->functionsPage()->updateRows();
        if (CorruptionSession::get().surprised().rotted < 3 && ++*rot_looks < 100)
            steps->insert(steps->begin(), *until_rotted);
    };
    steps->push_back(*until_rotted);
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto report = [&](const char *when) {
            auto s = session.surprised();
            log(QString("slow rot, %1: %2 lines, every %3 s, %4 bytes of the ROM changed, %5 crashes")
                    .arg(when).arg(s.rotted).arg(s.rot).arg(session.status().rom_changed).arg(session.status().crashes));
        };
        report(qPrintable(QString("after %1 s").arg(looking_since->elapsed() / 1000)));
        shot(workshop, "17v2-workshop-slow-rot");
        if (auto button = workshop->functionsPage()->findChild<QPushButton *>("rot"))
        {
            button->menu()->popup(button->mapToGlobal(QPoint(0, button->height())));
            shot(button->menu(), "17v3-slow-rot-menu");
            button->menu()->hide();
        }
        session.mendRot(false);
        report("one back");
        session.mendRot(true);
        report("mended");
        session.rot(3); // and Back to Normal ends it
        session.backToNormal();
    });
    steps->push_back([=, this] {
        auto s = CorruptionSession::get().surprised();
        log(QString("slow rot, back to normal: every %1 s, %2").arg(s.rot).arg(qs(s.news)));
    });
    // Another function in its place (#116): for one that shows when it's off, then one of them put in.
    auto stand_in = std::make_shared<QPointer<StandInWindow>>();
    auto stand_in_looks = std::make_shared<int>(0);
    steps->push_back([=, this] {
        openWorkshop(WorkshopPage::Functions);
        auto page = workshop->functionsPage();
        page->refresh();
        FunctionRow best;
        for (auto &r : CorruptionSession::get().functions())
            if (r.effect && shows_and_goes_on(*r.effect) && r.f.type != CallType::Mixed && !r.off && r.changes.empty() &&
                (!best.effect || r.effect->apart > best.effect->apart))
                best = r;
        if (!best.effect)
            return log("stand in: no function to try");
        CorruptionSession::get().setActive(true);
        *stand_in = new StandInWindow(*function_source, best, workshop);
        (*stand_in)->show();
        looking_since->start();
    });
    auto until_stand_in = std::make_shared<std::function<void()>>();
    *until_stand_in = [=, this] {
        if (*stand_in && CorruptionSession::get().triedEach().looking && ++*stand_in_looks < 160)
            steps->insert(steps->begin(), *until_stand_in);
    };
    steps->push_back(*until_stand_in);
    steps->push_back([=, this] {
        if (!*stand_in)
            return;
        auto w = stand_in->data();
        w->refresh();
        auto pictures = w->findChild<QListWidget *>("pictures");
        log(QString("stand in: %1 pictures after %2 s: %3").arg(pictures->count()).arg(looking_since->elapsed() / 1000.0)
                .arg(dynamic_cast<ui::StatusLine *>(w->findChild<QWidget *>("news"))->text()));
        if (pictures->count())
        {
            pictures->setCurrentRow(0);
            w->findChild<QPushButton *>("use")->click();
        }
        for (auto &issue : ui::audit(w))
            log("stand in audit: " + issue);
    });
    steps->push_back([=, this] {
        if (!*stand_in)
            return;
        auto w = stand_in->data();
        w->refresh();
        shot(w, "17x-stand-in");
        auto text = [&] { return dynamic_cast<ui::StatusLine *>(w->findChild<QWidget *>("message"))->text(); };
        QString in = text();
        auto now = CorruptionSession::get().functions();
        in += QString(" %1 runs as another.").arg(std::count_if(now.begin(), now.end(), [](auto &r) { return r.stand_in.has_value(); }));
        w->findChild<QPushButton *>("back")->click();
        log(QString("stand in: %1 Then: %2").arg(in, text()));
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->close();
    });
    // What could happen here (#117): the pictures, two picked one on top of the other, and one of them out again.
    auto what_if = std::make_shared<QPointer<WhatIfWindow>>();
    auto what_if_looks = std::make_shared<int>(0);
    auto until_what_if = std::make_shared<std::function<void()>>();
    *until_what_if = [=, this] {
        if (*what_if && CorruptionSession::get().whatIfs().looking && ++*what_if_looks < 160)
            steps->insert(steps->begin(), *until_what_if);
    };
    auto what_if_says = [=, this] {
        auto w = what_if->data();
        w->refresh();
        auto line = [&](const char *name) { return dynamic_cast<ui::StatusLine *>(w->findChild<QWidget *>(name))->text(); };
        log(QString("what if, after %1 s: %2 | %3 | %4").arg(looking_since->elapsed() / 1000.0).arg(line("news"), line("message"), w->findChild<QLabel *>("in")->text()));
        for (auto &issue : ui::audit(w))
            log("what if audit: " + issue);
    };
    steps->push_back([=, this] {
        workshop->functionsPage()->openWhatIf({});
        *what_if = dynamic_cast<WhatIfWindow *>(workshop->functionsPage()->findChild<QDialog *>("what_if_window"));
        looking_since->start();
    });
    for (int round = 0; round < 2; round++)
    {
        steps->push_back([=] { *what_if_looks = 0; });
        steps->push_back(*until_what_if);
        steps->push_back([=, this] {
            what_if_says();
            (*what_if)->findChild<QListWidget *>("pictures")->setCurrentRow(1);
        });
        steps->push_back([=, this] {
            auto w = what_if->data();
            shot(w, round ? "17y2-what-if-on-top" : "17y-what-if");
            looking_since->start();
            w->findChild<QPushButton *>("pick")->click();
        });
    }
    steps->push_back([=, this] {
        what_if_says();
        (*what_if)->findChild<QPushButton *>("undo")->click();
        what_if_says();
        (*what_if)->setAttribute(Qt::WA_DeleteOnClose);
        (*what_if)->close();
        log(QString("what if: %1 in, looking %2").arg(CorruptionSession::get().whatIfs().in.size()).arg(CorruptionSession::get().whatIfs().looking));
    });
    // Knobs (#126): the search on what the tour just played, and one turned.
    auto knobs = std::make_shared<QPointer<KnobsWindow>>();
    auto knob_waits = std::make_shared<int>(0);
    auto until_knobs = std::make_shared<std::function<void()>>();
    *until_knobs = [=, this] {
        if (*knobs && (*knobs)->knobRunner()->running() && ++*knob_waits < 200)
            steps->insert(steps->begin(), *until_knobs);
    };
    steps->push_back([=, this] {
        *knobs = new KnobsWindow(*function_source, workshop);
        (*knobs)->show();
        (*knobs)->findChild<QPushButton *>("find")->click();
        looking_since->start();
    });
    steps->push_back(*until_knobs);
    steps->push_back([=, this] {
        auto w = knobs->data();
        w->refresh();
        if (auto places = w->findChild<QCheckBox *>("places"); places->isVisible() && w->knobRunner()->found().size() < 60)
            places->setChecked(true);
        log(QString("knobs, after %1 s: %2").arg(looking_since->elapsed() / 1000.0).arg(dynamic_cast<ui::StatusLine *>(w->findChild<QWidget *>("news"))->text()));
        for (auto row : w->findChildren<QWidget *>("knob_row"))
            if (row->isVisible())
            {
                row->findChild<QSlider *>()->setValue(4);
                break;
            }
    });
    steps->push_back([=, this] {
        auto w = knobs->data();
        shot(w, "17z-knobs");
        for (auto &issue : ui::audit(w))
            log("knobs audit: " + issue);
        for (auto l : w->findChildren<QLabel *>())
            if (l->isVisible() && l->text().contains("→"))
                log("knobs: turned " + l->text());
        w->findChild<QPushButton *>("all_back")->click();
    });
    steps->push_back([=, this] {
        auto w = knobs->data();
        w->refresh();
        log(QString("knobs: all back, %1").arg(w->findChild<QPushButton *>("all_back")->isEnabled() ? "BUT ONE IS STILL TURNED" : "none turned"));
        w->findChild<QPushButton *>("surprise")->click();
    });
    steps->push_back([=, this] { // turned, then corruption off: they go back all the same (#128)
        auto w = knobs->data();
        w->refresh();
        shot(w, "17z2-knobs-surprise");
        log("knobs: surprise: " + dynamic_cast<ui::StatusLine *>(w->findChild<QWidget *>("message"))->text() + QString(" %1 in the recipe").arg(CorruptionSession::get().keptChanges().size()));
        CorruptionSession::get().setActive(false);
    });
    steps->push_back([=, this] {
        auto w = knobs->data();
        w->refresh();
        w->findChild<QPushButton *>("all_back")->click();
        w->refresh();
        log(QString("knobs: stopped, then all back: %1, %2 in the recipe").arg(w->findChild<QPushButton *>("all_back")->isEnabled() ? "BUT ONE IS STILL TURNED" : "none turned").arg(CorruptionSession::get().keptChanges().size()));
        CorruptionSession::get().setActive(true);
        w->setAttribute(Qt::WA_DeleteOnClose);
        w->close();
    });
    // What the bytes do (#114): the first 8 KB, then one of those that show.
    auto bytes_looks = std::make_shared<int>(0);
    steps->push_back([=, this] {
        openWorkshop(WorkshopPage::Memory);
        auto viewer = workshop->memoryPage();
        viewer->showRange(Target::WRAM, 0, 0x1FFF, "effect");
        log(QString("bytes: start %1").arg(qs(CorruptionSession::get().findBytes(0, 0x1FFF))));
        looking_since->start();
    });
    auto until_bytes = std::make_shared<std::function<void()>>();
    *until_bytes = [=, this] {
        auto s = CorruptionSession::get().bytesFound();
        if (++*bytes_looks == 12)
        {
            workshop->memoryPage()->refresh();
            shot(workshop, "17w-workshop-memory-effect-looking");
        }
        if (s.looking && *bytes_looks < 160)
            steps->insert(steps->begin(), *until_bytes);
    };
    steps->push_back(*until_bytes);
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto s = session.bytesFound();
        auto shows = session.ramShowing();
        log(QString("bytes: %1 of %2 after %3 s, %4 may be picked, %5").arg(s.settled).arg(s.of).arg(looking_since->elapsed() / 1000)
                .arg(std::count(shows.begin(), shows.end(), 1)).arg(qs(s.news)));
        auto viewer = workshop->memoryPage();
        viewer->showRange(Target::WRAM, 0, 0, "effect");
        for (int i = 0; i < 2; i++)
            if (auto in = viewer->findChild<QPushButton *>("zoom_in"))
                in->click();
        viewer->refresh();
        shot(workshop, "17w2-workshop-memory-effect");
        auto one = std::find(shows.begin(), shows.end(), 1);
        if (one == shows.end())
            return;
        auto at = uint32_t(one - shows.begin());
        viewer->showRange(Target::WRAM, at, at, "effect");
        log(QString("bytes: try $%1 %2").arg(at, 0, 16).arg(qs(session.tryBytes(at, at))));
    });
    steps->push_back([] {});
    steps->push_back([=, this] {
        auto viewer = workshop->memoryPage();
        viewer->refresh();
        if (auto w = viewer->findChild<QDialog *>("tried_window"); w && w->isVisible())
        {
            shot(w, "17w3-byte-shown");
            w->close();
        }
        else
            log("bytes: nothing shown yet");
        openWorkshop(WorkshopPage::Functions);
    });
    part(2);
    steps->push_back([=, this] {
        if (QFile out(dir + "/keep.txt"); out.open(QIODevice::WriteOnly | QIODevice::Text))
            out.write(qs(CorruptionSession::get().status().keep_news).toUtf8());
        openWorkshop(WorkshopPage::Moments);
        workshop->refresh();
    });
    steps->push_back([=, this] {
        shot(workshop, "17a-workshop-moments");
        if (auto why = workshop->momentsPage()->findChild<QPushButton *>("cause_moment"); why && why->isEnabled())
            why->click(); // #98: its answer is in 17c2
        if (auto play = workshop->momentsPage()->findChild<QPushButton *>("play_moment"); play && play->isEnabled())
            play->click();
    });
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "17b-cockpit-moment-playing");
        log(QString("moment playing=%1 at %2 of %3")
                .arg(int(CorruptionSession::get().status().moment_playing))
                .arg(CorruptionSession::get().status().moment_at)
                .arg(CorruptionSession::get().status().moment_seconds));
        // A GIF of it, then that GIF opened as a friend would, without having the moment (#120).
        if (auto kept = CorruptionSession::get().moments(); !kept.empty())
        {
            auto &page = *workshop->momentsPage();
            auto file = dir + "/sent.gif";
            auto error = page.gifRunner()->start(CorruptionSession::get().status().rom_file, kept.front().path, file, false);
            QElapsedTimer t;
            t.start();
            while (page.gifRunner()->running() && t.elapsed() < 30000)
                QApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 50);
            log(QString("sent gif: %1 bytes in %2 s %3").arg(QFileInfo(file).size()).arg(t.elapsed() / 1000.0).arg(error));
            std::ifstream one(kept.front().path, std::ios::binary);
            std::string was((std::istreambuf_iterator<char>(one)), std::istreambuf_iterator<char>());
            auto again = CorruptionSession::get().importMoment(file.toStdString());
            log(QString("sent gif, had it: %1 %2").arg(again.path == kept.front().path ? "the one kept" : "ANOTHER", qs(again.error)));
            CorruptionSession::get().stopMoment();
            CorruptionSession::get().deleteMoment(kept.front().path);
            page.open(file);
            auto now = CorruptionSession::get().moments();
            std::ifstream two(now.empty() ? kept.front().path : now.front().path, std::ios::binary);
            std::string is((std::istreambuf_iterator<char>(two)), std::istreambuf_iterator<char>());
            log(QString("sent gif, opened: %1 moments, the same %2, plays %3").arg(now.size()).arg(!was.empty() && is == was)
                    .arg(now.empty() ? "" : qs(CorruptionSession::get().playMoment(now.front().path))));
            shot(workshop, "17b2-workshop-moment-sent");
            // Kept as a recipe (#124): the last in the list, which with a library of your own is one of yours.
            if (!now.empty())
            {
                auto r = CorruptionSession::get().keepMomentAsRecipe(now.back().path);
                std::ifstream saved(r.path, std::ios::binary);
                std::string text((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
                auto parsed = corrupt::parse_recipe(text, {});
                size_t later = 0, off = 0;
                if (parsed.recipe)
                {
                    for (auto &c : parsed.recipe->changes)
                        later += c.after > 0;
                    for (auto &rule : parsed.recipe->rules)
                        off += !rule.enabled;
                }
                log(QString("kept as a recipe: %1 changes, %2 of them later, %3 of %4 rules off %5")
                        .arg(parsed.recipe ? parsed.recipe->changes.size() : 0).arg(later).arg(off)
                        .arg(parsed.recipe ? parsed.recipe->rules.size() : 0).arg(qs(r.error)));
                if (r.error.empty())
                    std::filesystem::remove(r.path); // the pictures after this are of the tour's own recipe
            }
        }
        // Explore that moment (#45): 15 s of the real explorer, in the background.
        CorruptionSession::get().stopMoment();
        auto moments = CorruptionSession::get().moments();
        auto runner = workshop->exploreRunner();
        QString started = moments.empty() ? QString("no moment to explore")
                                          : runner->start(CorruptionSession::get().status().rom_file, moments.front().path,
                                                          qs(moments.front().name), CorruptionSession::get().libraryRoot(),
                                                          "tour", 0.25);
        log(QString("explore started: %1").arg(started.isEmpty() ? QString("yes") : started));
        CorruptionSession::get().setActive(true); // something to leave behind (#125)
        openWorkshop(WorkshopPage::Explored);
        workshop->refresh();
    });
    steps->push_back([=, this] {
        workshop->refresh();
        shot(workshop, "17c-workshop-explored-running");
        openWorkshop(WorkshopPage::Moments);
        workshop->refresh();
    });
    steps->push_back([=, this] {
        shot(workshop, "17c2-workshop-moments-cause");
        openWorkshop(WorkshopPage::Explored);
    });
    // Until it's done (at most a minute).
    auto waited = std::make_shared<int>(0);
    auto wait = std::make_shared<std::function<void()>>();
    *wait = [=, this] {
        workshop->refresh();
        if (workshop->exploreRunner()->state().running && ++*waited < 40)
            steps->insert(steps->begin(), *wait);
    };
    steps->push_back(*wait);
    steps->push_back([=, this] {
        workshop->exploredPage()->reload();
        workshop->refresh();
        shot(workshop, "17d-workshop-explored");
        auto &st = workshop->exploreRunner()->state();
        log(QString("explore done: %1 %2").arg(st.done, st.error));
        workshop->exploredPage()->openShow(); // the show (#135), of what that found
    });
    auto show_said = [=, this](const char *when) {
        auto w = workshop->exploredPage()->openShow();
        auto text = [&](const char *name) { return w->findChild<QLabel *>(name)->text(); };
        auto s = CorruptionSession::get().status();
        log(QString("show, %1: %2; %3; playing %4, %5 of %6 s").arg(when, text("show_heading"), text("show_search")).arg(s.moment_playing)
                .arg(s.moment_at, 0, 'f', 1).arg(s.moment_seconds, 0, 'f', 1));
        shot(w, QString("17d2-show-%1").arg(when).toUtf8().constData());
    };
    steps->push_back([] {});
    steps->push_back([=] { show_said("first"); });
    steps->push_back([=, this] { workshop->exploredPage()->openShow()->findChild<QPushButton *>("show_next")->click(); });
    steps->push_back([] {});
    steps->push_back([=, this] {
        show_said("next");
        workshop->exploredPage()->openShow()->close();
    });
    steps->push_back([=, this] {
        log(QString("show over: playing %1").arg(CorruptionSession::get().status().moment_playing));
        openWorkshop(WorkshopPage::Recipe);
        CorruptionSession::get().backToNormal();
    });
    steps->push_back([=, this] {
        cockpit->refresh();
        shot(cockpit, "17e-cockpit-keep-what-you-left");
        auto left = cockpit->findChild<QPushButton *>("keep_left");
        log(QString("left behind: %1").arg(left && left->isVisible() ? left->text() + " / " + left->toolTip() : "NOTHING"));
        if (left && left->isVisible())
            left->click();
    });
    steps->push_back([=, this] {
        log(QString("left behind, kept: %1").arg(qs(CorruptionSession::get().status().keep_news)));
    });
    steps->push_back([=, this] {
        shot(workshop, "18-workshop-recipe-at-the-end");
        workshop->close();
        openGuide({});
    });
    steps->push_back([=, this] {
        shot(guide, "19-guide");
        openGuide(tr("Getting back to normal"));
    });
    steps->push_back([=, this] {
        shot(guide, "20-guide-section");
        guide->close();
        cockpit->refresh();
        shot(cockpit, "21-cockpit-at-the-end");
        // What a screen reader would miss, window by window (empty when all is well).
        QFile audit(dir + "/audit.txt");
        if (audit.open(QIODevice::Append | QIODevice::Text))
            for (auto [name, w] : std::initializer_list<std::pair<const char *, QWidget *>>{
                     { "cockpit", cockpit }, { "workshop", workshop } })
                if (w)
                    for (auto &issue : ui::audit(w))
                        audit.write(QString("%1: %2\n").arg(name, issue).toUtf8());
    });
    part(3);
    steps->push_back([=] {
        // Surprise Me as it is right after a game loads: nothing in the recipe, corruption off (#109).
        auto &session = CorruptionSession::get();
        session.backToNormal();
        session.newRecipe({});
    });
    steps->push_back([=, this] {
        CorruptionSession::get().surprise();
        *surprised = 0;
        looking_since->start();
    });
    steps->push_back(*until_surprised);
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto s = session.surprised();
        log(QString("surprise from nothing: %1 lines after %2 s, corrupting=%3 %4").arg(s.what.size()).arg(*looked_for).arg(int(session.status().engine.active)).arg(qs(s.news)));
        // One of its lines gets a button and is yours now: the next surprise leaves it alone.
        for (auto &row : session.functions())
            if (!row.changes.empty())
            {
                auto mine = row.changes.front();
                mine.hotkey = 3;
                log(QString("a surprise's line kept with button 3: $%1 %2").arg(mine.at, 0, 16).arg(qs(session.keepChange(mine))));
                break;
            }
        session.surprise();
        *surprised = 0;
        looking_since->start();
    });
    steps->push_back(*until_surprised);
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto s = session.surprised();
        QStringList kept;
        size_t bytes = 0;
        for (auto &row : session.functions())
            for (auto &c : row.changes)
            {
                kept << QString("$%1%2").arg(c.at, 0, 16).arg(c.hotkey ? QString(" (button %1)").arg(c.hotkey) : QString());
                for (size_t i = 0; i < c.value.size(); i++)
                    bytes += c.value[i] != c.was[i];
            }
        log(QString("the next surprise: %1 lines after %2 s, in the recipe %3, %4 bytes; %5 bytes of the ROM changed; %6")
                .arg(s.what.size()).arg(*looked_for).arg(kept.join(", ")).arg(bytes).arg(session.status().rom_changed).arg(qs(s.news)));
        session.surprise(); // and one that Back to Normal ends
    });
    steps->push_back([=, this] { CorruptionSession::get().backToNormal(); });
    steps->push_back([=, this] {
        auto &session = CorruptionSession::get();
        auto s = session.surprised();
        log(QString("surprise, then back to normal: looking=%1 corrupting=%2 %3").arg(int(s.looking)).arg(int(session.status().engine.active)).arg(qs(s.news)));
    });
    if (int only = qgetenv("SNES9X_UI_TOUR_PART").toInt())
    {
        std::vector<std::function<void()>> mine;
        if (only != 1) // the first part's begins as the app does, these with the panel open and a recipe running
        {
            mine.push_back([this] { setVisible(true); });
            mine.push_back([=] { load(":/corruption-examples/low-wram-roulette.json"); });
        }
        for (size_t i = 0; i < parts->size(); i++)
            if ((*parts)[i].second == only)
                mine.insert(mine.end(), steps->begin() + long((*parts)[i].first),
                            i + 1 < parts->size() ? steps->begin() + long((*parts)[i + 1].first) : steps->end());
        *steps = std::move(mine);
    }
    steps->push_back([=] {
        QFile done(dir + "/done" + qgetenv("SNES9X_UI_TOUR_PART"));
        done.open(QIODevice::WriteOnly);
    });
    (*next)();
}
