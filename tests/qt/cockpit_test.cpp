#include "doctest/doctest.h"
#include "ButtonsBar.hpp"
#include "Cockpit.hpp"
#include "IntensitySlider.hpp"
#include "RecipeActions.hpp"
#include "StrengthMapDialog.hpp"
#include "UiKit.hpp"
#include "fake_control.h"
#include "corrupt/rule_text.h"

#include <QApplication>
#include <algorithm>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QSpinBox>
#include <QToolButton>

using namespace corrupt;

namespace
{

template <typename W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

std::vector<Starter> starters()
{
    Starter gentle;
    gentle.resource = ":/x/gentle.json";
    gentle.recipe.name = "Gentle noise";
    Rule all_rom;
    all_rom.name = "everywhere";
    all_rom.range = { Target::ROM, 0, 0x7FFFFF }; // "the whole game"
    gentle.recipe.rules.push_back(all_rom);
    return { gentle };
}

struct Fixture
{
    FakeControl control;
    QWidget parent;
    RecipeActions actions{ control, &parent, starters() };
    std::unique_ptr<Cockpit> cockpit;
    std::vector<WorkshopPage> opened;
    int reopened = 0; // the Workshop button: the page it was on last
    std::vector<std::pair<QString, bool>> said;

    Fixture()
    {
        actions.say = [this](const QString &t, bool e) { said.push_back({ t, e }); };
        actions.confirm = [](const QString &, const QString &) { return true; };
        build();
    }
    void build()
    {
        cockpit = std::make_unique<Cockpit>(control, actions);
        cockpit->openWorkshop = [this](WorkshopPage p) { opened.push_back(p); };
        cockpit->openWorkshopAgain = [this] { reopened++; };
        cockpit->setToggleKey("F7");
        cockpit->setKeepKey("F8");
        cockpit->resize(360, 700);
        cockpit->refresh();
    }
    void shot(const char *name)
    {
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            QDir().mkpath(QString::fromLocal8Bit(dir));
            cockpit->show();
            cockpit->grab().save(QString("%1/%2.png").arg(QString::fromLocal8Bit(dir), name));
        }
    }
};

} // namespace

TEST_SUITE("cockpit")
{
    TEST_CASE("with no recipe: where to start, and nothing to press yet")
    {
        Fixture f;
        auto &c = *f.cockpit;
        CHECK(dynamic_cast<ui::ElidedLabel *>(child<QLabel>(c, "game"))->fullText().contains("POCKY"));
        CHECK_FALSE(child<QLabel>(c, "start_here")->isHidden());
        CHECK(child<QLabel>(c, "start_here")->text().contains("F7"));
        CHECK_FALSE(child<QPushButton>(c, "corrupt")->isEnabled());
        // The blank Untitled recipe: its Rules section shows, so + Rule can start one (UX-8).
        CHECK_FALSE(child<QWidget>(c, "rules_section")->isHidden());
        CHECK_FALSE(child<QLabel>(c, "rules_empty")->isHidden());
        CHECK(child<QWidget>(c, "buttons_section")->isHidden());
        CHECK(ui::audit(&c).isEmpty());
        f.shot("cockpit-no-recipe");
    }

    TEST_CASE("Keep This Moment (#47): with or without corruption; says how far back; Stop Playing while one plays")
    {
        Fixture f;
        auto &c = *f.cockpit;
        auto keep = child<QPushButton>(c, "keep_moment");
        CHECK(!keep->isHidden()); // no recipe needed: a clean game is worth keeping too
        CHECK(keep->text() == "Keep This Moment (F8)");
        CHECK(keep->toolTip().contains("once the game has run"));
        f.control.s.keep_seconds = 14.2;
        c.refresh();
        CHECK(keep->toolTip().contains("Keep the last 14 s"));
        keep->click();
        CHECK(f.control.calls.back() == "keep");
        f.control.s.keep_pending = true; // waiting for the next frame
        c.refresh();
        CHECK(!keep->isEnabled());
        f.control.s.keep_pending = false;

        f.control.s.moment_playing = true;
        f.control.s.moment_at = 6.1;
        f.control.s.moment_seconds = 14.2;
        c.refresh();
        CHECK(keep->text() == "Stop Playing");
        CHECK(child<QLabel>(c, "state")->text() == "Playing a kept moment · 6.1 of 14.2 s · any button takes over");
        CHECK(ui::audit(&c).isEmpty());
        f.shot("cockpit-moment-playing");
        keep->click();
        CHECK(f.control.calls.back() == "stop moment");
        f.control.s.game_loaded = false;
        c.refresh();
        CHECK(keep->isHidden());
    }

    TEST_CASE("running: Stop, Back to Normal and the dice act on the session")
    {
        Fixture f;
        f.control.running();
        f.cockpit->refresh();
        auto &c = *f.cockpit;
        CHECK(child<QLabel>(c, "start_here")->isHidden());
        auto corrupt = child<QPushButton>(c, "corrupt");
        CHECK(corrupt->text() == "Stop (F7)");
        corrupt->click();
        CHECK(f.control.calls.back() == "off");
        CHECK(corrupt->text() == "Corrupt (F7)");
        CHECK_FALSE(child<QPushButton>(c, "back_to_normal")->isEnabled()); // nothing to undo yet
        f.control.s.can_go_back = true;
        f.cockpit->refresh();
        child<QPushButton>(c, "back_to_normal")->click();
        CHECK(f.control.calls.back() == "back to normal");
        child<QPushButton>(c, "reroll")->click();
        CHECK(f.control.calls.back() == "reroll");
        auto seed = child<QLineEdit>(c, "seed");
        CHECK(seed->text() == "1008");
        CHECK_FALSE(seed->hasFrame()); // a quiet number you can click and type over
        child<QPushButton>(c, "mark_crash")->click();
        CHECK(f.control.calls.back() == "mark crash");
    }

    TEST_CASE("It Soft Locked sits beside It Crashed, goes back the same way, and says so (UX-9)")
    {
        Fixture f;
        auto &c = *f.cockpit;
        auto crashed = child<QPushButton>(c, "mark_crash");
        auto soft = child<QPushButton>(c, "mark_soft_lock");
        CHECK(soft->text() == "It Soft Locked");
        CHECK_FALSE(soft->icon().isNull());
        CHECK(soft->toolTip().contains("still draws"));
        CHECK(soft->toolTip().contains("as It Crashed does"));
        // No recipe, nothing to go back from: neither is offered.
        CHECK(crashed->isHidden());
        CHECK(soft->isHidden());
        f.control.running(2);
        c.refresh();
        CHECK_FALSE(crashed->isHidden());
        CHECK_FALSE(soft->isHidden());
        CHECK(soft->isEnabled() == crashed->isEnabled());
        // Beside each other, on one line, and inside the narrow panel.
        c.show();
        QApplication::processEvents();
        CHECK(soft->geometry().top() == crashed->geometry().top());
        CHECK(soft->geometry().left() > crashed->geometry().right());
        CHECK(soft->geometry().right() <= c.width());
        CHECK(c.minimumSizeHint().width() <= 360);
        soft->click();
        CHECK(f.control.calls.back() == "mark soft lock");
        CHECK(ui::audit(&c).isEmpty());
        f.shot("cockpit-soft-lock");
    }

    TEST_CASE("rules: on and strength only, and unticking one turns it off")
    {
        Fixture f;
        f.control.running(3);
        f.cockpit->refresh();
        auto table = child<QTableWidget>(*f.cockpit, "rules");
        REQUIRE(table->rowCount() == 3);
        CHECK(table->columnCount() == 6); // Map (UX-19), its reset (UX-33), then each rule's bin (UX-5)
        child<QPushButton>(*f.cockpit, "remove_rule_1")->click();
        QApplication::processEvents();
        CHECK(f.control.calls.back() == "remove rule 1"); // asked first by RecipeActions
        CHECK(child<QPushButton>(*f.cockpit, "remove_rule_1")->toolTip().contains("rule 2"));
        CHECK(table->item(1, 1)->text() == "rule 2");
        CHECK(table->item(1, 1)->toolTip().contains("wram")); // what it does, on hover
        table->item(1, 0)->setCheckState(Qt::Unchecked);
        CHECK(f.control.calls.back() == "rule 1 off");
    }

    TEST_CASE("always a recipe (#74): a blank Untitled is as good as none; with something in it, it runs")
    {
        Fixture f; // a game just loaded: a blank Untitled recipe
        auto &c = *f.cockpit;
        auto combo = child<QComboBox>(c, "recipe");
        CHECK_FALSE(child<QLabel>(c, "start_here")->isHidden());
        CHECK_FALSE(child<QPushButton>(c, "corrupt")->isEnabled());
        CHECK(child<QWidget>(c, "run_controls")->isHidden());
        CHECK(combo->currentText() == "Choose a recipe…");
        // A function turned off: the Untitled recipe has something in it now.
        f.control.s.blank = false;
        f.control.s.edited = true;
        f.cockpit->refresh();
        CHECK(child<QLabel>(c, "start_here")->isHidden());
        CHECK(child<QPushButton>(c, "corrupt")->isEnabled());
        CHECK(combo->currentText() == "Untitled (not saved)");
        CHECK(child<QPushButton>(c, "save")->isEnabled());
        // A fresh seed is long: the field shows its start.
        f.control.s.engine.seed = 15215831168ULL * 1000000000ULL;
        f.cockpit->refresh();
        CHECK(child<QLineEdit>(c, "seed")->cursorPosition() == 0);
    }

    TEST_CASE("Strength, all rules: named like each rule's Strength, and every rule slider says what it means (#73)")
    {
        Fixture f;
        f.control.running(2);
        f.control.s.rules[0].op = { .type = OpType::Add, .min = -2, .max = 2 };
        f.control.s.rules[0].count = 8;
        f.cockpit->refresh();
        auto &c = *f.cockpit;
        auto all = child<QWidget>(c, "chaos");
        CHECK(all->accessibleName() == "Strength, all rules");
        auto labels = c.findChildren<QLabel *>();
        CHECK(std::any_of(labels.begin(), labels.end(), [](QLabel *l) { return l->text() == "Strength, all rules"; }));
        CHECK_FALSE(std::any_of(labels.begin(), labels.end(), [](QLabel *l) { return l->text().contains("Chaos"); }));
        CHECK(all->toolTip().contains("50% with this at 50% hits at 25%"));

        auto table = child<QTableWidget>(c, "rules");
        auto rule = dynamic_cast<IntensitySlider *>(table->cellWidget(0, 2));
        REQUIRE(rule);
        CHECK(rule->toolTip() == "At 100%: changes 8 bytes each time it fires, adding -2..2.");
        // Moving the all-rules slider: the rule's words follow at once.
        all->findChild<QSlider *>()->setValue(50);
        CHECK(f.control.calls.back() == "chaos 50");
        CHECK(rule->toolTip().startsWith("At 50% (100% × 50% for all rules): changes 4 of its 8 bytes"));
        // The session moving it (the remote page): the words follow on the next refresh.
        f.control.s.intensity = 0.25;
        f.cockpit->refresh();
        CHECK(rule->toolTip().startsWith("At 25% (100% × 25% for all rules): changes 2 of its 8 bytes"));
        // Moving the rule's own slider.
        rule->findChild<QSlider *>()->setValue(50);
        CHECK(rule->toolTip().startsWith("At 12.5% (50% × 25% for all rules): changes 1 of its 8 bytes"));
        CHECK(rule->findChild<QSlider *>()->accessibleDescription() == rule->toolTip());
    }

    TEST_CASE("the recipe's buttons show, named, and a press reaches the session")
    {
        Fixture f;
        f.control.running();
        f.control.s.buttons = { { 2, "gravity off", "gravity off", true, false }, { 5, "Burst", "Burst", false, false } };
        f.cockpit->refresh();
        CHECK_FALSE(child<QWidget>(*f.cockpit, "buttons_section")->isHidden());
        child<QPushButton>(*f.cockpit, "button_2")->click();
        CHECK(f.control.calls.back() == "button 2");
        CHECK(child<QPushButton>(*f.cockpit, "button_5")->text() == "Burst");
    }

    TEST_CASE("the recipe list: the game's recipes, then the starters; choosing one loads it")
    {
        Fixture f;
        RecipeEntry mine;
        mine.path = "/tmp/library/recipes/moon-jump.json";
        mine.name = "Moon jump";
        mine.recipe = Recipe{};
        mine.recipe->name = "Moon jump";
        f.control.entries = { mine };
        f.build();
        auto combo = child<QComboBox>(*f.cockpit, "recipe");
        int moon = combo->findData("mine:0");
        int gentle = combo->findData("starter:0");
        REQUIRE(moon > 0);
        REQUIRE(gentle > moon);
        CHECK(combo->itemText(moon) == "Moon jump");
        CHECK(combo->itemText(gentle) == "Starter: Gentle noise");
        combo->activated(gentle);
        CHECK(f.control.calls.back() == "load Gentle noise");
        CHECK(f.control.last_loaded.game.title == "POCKY & ROCKY");
        CHECK(f.control.last_loaded.rules[0].range.last == 0xFFFFF); // fitted to this ROM
        combo->activated(moon);
        CHECK(f.control.calls.back() == "load Moon jump from moon-jump.json");
    }

    TEST_CASE("one line each about the guard and the ROM, linking to their Workshop pages")
    {
        Fixture f;
        f.control.running();
        f.control.s.crashes = 2;
        f.control.s.rom_changed = 120;
        f.control.s.functions_off = 3;
        f.cockpit->refresh();
        auto guard = child<QLabel>(*f.cockpit, "guard_line");
        CHECK(guard->text().contains("2 crashes caught"));
        auto rom = child<QLabel>(*f.cockpit, "rom_line");
        CHECK(rom->text().contains("120 bytes changed"));
        CHECK(rom->text().contains("3 functions off"));
        guard->linkActivated("safety");
        rom->linkActivated("rom");
        child<QPushButton>(*f.cockpit, "recipe_page")->click();
        child<QPushButton>(*f.cockpit, "workshop")->click();
        CHECK(f.opened == std::vector<WorkshopPage>{ WorkshopPage::Safety, WorkshopPage::Rom, WorkshopPage::Recipe });
        CHECK(f.reopened == 1);
        // Whole lines are the links: no word repeated as a link after them.
        CHECK_FALSE(guard->text().contains(">Safety<"));
        CHECK_FALSE(rom->text().contains(">ROM<"));
        CHECK(guard->accessibleName().contains("Safety"));

        f.control.s.detection_enabled = false;
        f.cockpit->refresh();
        CHECK(guard->text().contains("Crash guard off"));
    }

    TEST_CASE("a trigger the recipe waits for and the game lacks is named, with a way to make it (UX-26)")
    {
        Fixture f;
        f.control.running();
        f.cockpit->refresh();
        auto line = child<QLabel>(*f.cockpit, "missing_triggers");
        CHECK_FALSE(line->isVisibleTo(f.cockpit.get()));

        f.control.s.missing_triggers = { "Airborne" };
        f.cockpit->refresh();
        CHECK(line->isVisibleTo(f.cockpit.get()));
        CHECK(line->text().contains("No trigger called Airborne in this game"));
        CHECK(line->toolTip().contains("exactly this name"));
        line->linkActivated("triggers");
        CHECK(f.opened == std::vector<WorkshopPage>{ WorkshopPage::Triggers });
        f.shot("cockpit-missing-trigger");

        f.control.s.missing_triggers = { "Airborne", "Swimming" };
        f.cockpit->refresh();
        CHECK(line->text().contains("Airborne, Swimming"));
        CHECK(ui::audit(f.cockpit.get()).isEmpty());

        f.control.s.missing_triggers.clear(); // made, or the recipe stopped naming it
        f.cockpit->refresh();
        CHECK_FALSE(line->isVisibleTo(f.cockpit.get()));
    }

    TEST_CASE("Import says which triggers the recipe brought, and which got another name (UX-26)")
    {
        Fixture f;
        f.actions.askFile = [](bool, const QString &, const QString &, const QString &) { return QString("/tmp/a.s9xrecipe"); };
        f.actions.import();
        REQUIRE(!f.said.empty());
        CHECK_FALSE(f.said.back().first.contains("trigger"));

        f.control.brought.added = { "Airborne 2", "Low" };
        f.control.brought.renamed = { { "Airborne", "Airborne 2" } };
        f.actions.import();
        CHECK_FALSE(f.said.back().second);
        CHECK(f.said.back().first.contains("It brought the triggers Airborne 2, Low."));
        CHECK(f.said.back().first.contains("Your own Airborne means something else, so its Airborne is Airborne 2 here."));
    }

    TEST_CASE("+ Rule adds a rule from the panel, empty recipe or not (UX-8)")
    {
        Fixture f; // a blank Untitled recipe
        std::optional<Rule> made = default_rule();
        made->name = "my glitch";
        QString title;
        f.actions.editor = [&](const Rule &, const QString &t) { title = t; return made; };
        auto add = child<QPushButton>(*f.cockpit, "add_rule");
        CHECK(add->isVisibleTo(f.cockpit.get()));
        CHECK(add->toolTip().contains("rule"));
        add->click();
        CHECK(title == "Add Rule");
        CHECK(f.control.calls.back() == "add rule my glitch");
        // Cancelled: nothing added.
        made.reset();
        auto calls = f.control.calls.size();
        add->click();
        CHECK(f.control.calls.size() == calls);
        // With rules too.
        f.control.running(2);
        f.cockpit->refresh();
        CHECK(add->isVisibleTo(f.cockpit.get()));
    }

    TEST_CASE("beside Save, a menu with New Recipe, Save As, Share and Import (UX-8)")
    {
        Fixture f;
        f.control.running(1);
        f.cockpit->refresh();
        auto more = child<QPushButton>(*f.cockpit, "recipe_menu");
        CHECK(more->text().isEmpty()); // an icon: the row stays narrow
        CHECK_FALSE(more->accessibleName().isEmpty());
        CHECK_FALSE(more->toolTip().isEmpty());
        auto menu = more->findChild<QMenu *>("recipe_menu_list");
        REQUIRE(menu);
        QStringList names;
        for (auto a : menu->actions())
            if (!a->isSeparator())
            {
                names << a->objectName();
                CHECK_FALSE(a->toolTip().isEmpty());
            }
        CHECK(names == QStringList{ "menu_new_recipe", "menu_surprise", "menu_save_as", "menu_share", "menu_import" });
        // They are RecipeActions': New asks first (the fixture says yes), then starts Untitled.
        menu->findChild<QAction *>("menu_new_recipe")->trigger();
        CHECK(f.control.calls.back() == "new ");
        // Import, cancelled at the file dialog: nothing happens.
        f.actions.askFile = [](bool, const QString &, const QString &, const QString &) { return QString(); };
        auto calls = f.control.calls.size();
        menu->findChild<QAction *>("menu_import")->trigger();
        CHECK(f.control.calls.size() == calls);
    }

    TEST_CASE("Surprise Me: only starters that show something by themselves (UX-27)")
    {
        auto recipe = [](Target t, TriggerType when) {
            Recipe r;
            Rule rule;
            rule.range = { t, 0, 0xFF };
            rule.when.type = when;
            r.rules = { rule };
            return r;
        };
        CHECK(shows_by_itself(recipe(Target::VRAM, TriggerType::EveryFrames)));
        CHECK_FALSE(shows_by_itself(recipe(Target::VRAM, TriggerType::Hotkey)));
        CHECK_FALSE(shows_by_itself(recipe(Target::ROM, TriggerType::EveryFrames)));
        CHECK_FALSE(shows_by_itself(recipe(Target::WRAM, TriggerType::EveryFrames)));
        CHECK_FALSE(shows_by_itself(recipe(Target::ARAM, TriggerType::EveryFrames)));
        CHECK(shows_by_itself(recipe(Target::SOUND, TriggerType::EveryFrames)));
        CHECK_FALSE(shows_by_itself(Recipe{}));
        int fit = 0;
        for (auto &s : bundled_starters())
            fit += shows_by_itself(s.recipe);
        CHECK(fit >= 8); // enough that it stays a surprise
    }

    TEST_CASE("Surprise Me on the start card loads a starter and starts it, never the same twice running (UX-27)")
    {
        FakeControl control;
        QWidget parent;
        std::vector<Starter> list;
        for (auto name : { "One", "Two", "On a key" })
        {
            Starter s;
            s.recipe.name = name;
            Rule r;
            r.range = { Target::VRAM, 0, 0xFF };
            r.when.type = std::string(name) == "On a key" ? TriggerType::Hotkey : TriggerType::EveryFrames;
            s.recipe.rules = { r };
            list.push_back(s);
        }
        RecipeActions actions(control, &parent, list);
        std::vector<QString> said;
        actions.say = [&](const QString &t, bool) { said.push_back(t); };
        actions.confirm = [](const QString &, const QString &) { return true; };
        actions.pick = [](size_t) { return size_t(0); };
        Cockpit cockpit(control, actions);
        cockpit.refresh();
        auto surprise = child<QPushButton>(cockpit, "surprise");
        CHECK_FALSE(surprise->isHidden());
        CHECK_FALSE(surprise->toolTip().isEmpty());
        surprise->click();
        CHECK(control.last_loaded.name == "One");
        CHECK(control.calls.back() == "on");
        CHECK(said.back().contains("One"));
        CHECK(actions.surprise());
        CHECK(control.last_loaded.name == "Two");
        CHECK(actions.surprise());
        CHECK(control.last_loaded.name == "One");
        // Unsaved changes: Cancel leaves everything alone.
        control.running(1);
        control.s.edited = true;
        actions.askUnsaved = [](const QString &, const QString &) { return RecipeActions::Unsaved::Cancel; };
        auto calls = control.calls.size();
        CHECK_FALSE(actions.surprise());
        CHECK(control.calls.size() == calls);
        // With a recipe loaded the button is gone; the menu beside Save still has it.
        cockpit.refresh();
        CHECK(surprise->isHidden());
    }

    TEST_CASE("at its narrowest the recipe row still fits the list, Save and the menu (UX-8)")
    {
        Fixture f;
        f.control.running(3);
        f.cockpit->refresh();
        f.cockpit->resize(f.cockpit->minimumSizeHint().width(), 700);
        f.cockpit->show();
        QApplication::processEvents();
        auto combo = child<QComboBox>(*f.cockpit, "recipe");
        auto more = child<QPushButton>(*f.cockpit, "recipe_menu");
        CHECK(f.cockpit->minimumSizeHint().width() <= 360);
        CHECK(combo->width() >= combo->fontMetrics().horizontalAdvance("Starter: Gentle"));
        CHECK(more->mapTo(f.cockpit.get(), QPoint(more->width(), 0)).x() <= f.cockpit->width());
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
        f.shot("cockpit-narrowest");
    }

    TEST_CASE("it fits: three rules and four buttons need no scrolling in a short window")
    {
        Fixture f;
        f.control.running(3);
        f.control.s.buttons = { { 1, "gravity off", "", true, true },
                                { 2, "jump +3", "", true, false },
                                { 3, "Burst", "", false, false },
                                { 4, "scroll changed", "", true, false } };
        f.control.s.rom_changed = 12;
        f.cockpit->refresh();
        f.cockpit->adjustSize();
        CHECK(f.cockpit->sizeHint().height() <= 680); // 640 before the row of UX-33
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
        f.shot("cockpit-running");
    }

    TEST_CASE("the state bar says what's going on, in the accent colour while corrupting")
    {
        Fixture f;
        auto state = child<QLabel>(*f.cockpit, "state");
        CHECK(state->text().contains("Pick a recipe"));
        CHECK(state->property("state").toString() == "idle");
        f.control.running();
        f.cockpit->refresh();
        CHECK(state->text() == "Corrupting · 0:10 · 0 changes");
        CHECK(state->property("state").toString() == "corrupting");
        CHECK(state->palette().color(QPalette::Window) == state->palette().color(QPalette::Highlight));
        f.control.s.engine.firings = 1;
        f.control.s.engine.frame = 60 * 75;
        f.cockpit->refresh();
        CHECK(state->text() == "Corrupting · 1:15 · 1 change");
        f.control.s.engine.active = false;
        f.control.s.can_go_back = true;
        f.cockpit->refresh();
        CHECK(state->text().startsWith("Stopped"));
        CHECK(state->text().contains("Back to Normal"));
        CHECK(state->property("state").toString() == "stopped");
        f.control.s.can_go_back = false;
        f.control.s.back_to_normal = true;
        f.cockpit->refresh();
        CHECK(state->text() == "Not corrupting · back to normal");
        CHECK(state->palette().color(QPalette::Window) != f.cockpit->palette().color(QPalette::Window)); // a bar
        f.control.s.game_loaded = false;
        f.cockpit->refresh();
        CHECK(state->text().contains("Load a game"));
        // The old run line's words are gone; only a note about the start moment is left.
        CHECK(f.cockpit->findChild<QLabel *>("run_status") == nullptr);
    }

    TEST_CASE("the start moment note: only when there is one to save or it started from one")
    {
        Fixture f;
        f.control.running();
        f.cockpit->refresh();
        auto note = child<QLabel>(*f.cockpit, "moment_note");
        CHECK(note->isHidden());
        f.control.s.new_moment = true;
        f.cockpit->refresh();
        CHECK_FALSE(note->isHidden());
        CHECK(note->text().contains("Save"));
    }

    TEST_CASE("messages: the short headline, the whole story on hover, and they fade without moving Corrupt")
    {
        Fixture f;
        f.control.running();
        f.cockpit->setMessageFade(30);
        f.cockpit->refresh();
        auto line = static_cast<ui::StatusLine *>(child<QWidget>(*f.cockpit, "message"));
        auto corrupt = child<QPushButton>(*f.cockpit, "corrupt");
        f.cockpit->show();
        QApplication::processEvents();
        int y = corrupt->y();
        f.control.s.message = "Tested ahead: drip would crash, so it picked again";
        f.control.s.message_detail = "Tested ahead: drip crashed the game (jumped into the middle of an instruction at "
                                     "$00:81D1 0.0 s in), so it rolled again";
        f.cockpit->refresh();
        QApplication::processEvents();
        CHECK(line->text() == "Tested ahead: drip would crash, so it picked again");
        CHECK(line->toolTip().contains("$00:81D1"));
        CHECK(corrupt->y() == y);
        QElapsedTimer t;
        t.start();
        while (!line->isHidden() && t.elapsed() < 2000)
            QApplication::processEvents(QEventLoop::AllEvents, 10);
        CHECK(line->isHidden());
        QApplication::processEvents();
        CHECK(corrupt->y() == y);
        f.cockpit->hide();
    }

    TEST_CASE("the title is the game's name from its file; the library folder is on hover")
    {
        Fixture f;
        auto game = dynamic_cast<ui::ElidedLabel *>(child<QLabel>(*f.cockpit, "game"));
        REQUIRE(game);
        CHECK(game->fullText() == "POCKY & ROCKY"); // no file name: the title in the ROM's header
        CHECK(game->toolTip().contains("[01234567]"));
        f.control.s.rom_name = "Pocky & Rocky (USA)";
        f.control.s.game.sha256 = "fedcba9876543210"; // another game: the label is set again
        f.cockpit->refresh();
        CHECK(game->fullText() == "Pocky & Rocky (USA)");
        CHECK(game->toolTip().startsWith("Pocky & Rocky (USA)\n")); // the whole name, when it's shortened
        CHECK(game->toolTip().contains("[fedcba98]"));
    }

    TEST_CASE("a recipe that isn't saved yet says (new), short enough to fit")
    {
        Fixture f;
        f.control.running();
        f.control.s.recipe_path.clear();
        f.control.s.recipe_generation++;
        f.cockpit->refresh();
        CHECK(child<QComboBox>(*f.cockpit, "recipe")->currentText() == "Gravity mess (new)");
    }

    TEST_CASE("a game opened paused says how to start it")
    {
        Fixture f;
        f.control.s.paused = true;
        f.cockpit->refresh();
        CHECK(child<QLabel>(*f.cockpit, "state")->text() == "Paused · Play starts it");
        f.cockpit->setPauseKey("P");
        f.cockpit->refresh();
        CHECK(child<QLabel>(*f.cockpit, "state")->text() == "Paused · Play (P) starts it");
    }

    TEST_CASE("Pause and Play at the top: the game's own pause, with its hotkey (UX-18)")
    {
        Fixture f;
        std::vector<bool> asked;
        f.cockpit->setPaused = [&](bool paused) { asked.push_back(paused); };
        f.cockpit->refresh();
        auto pause = child<QPushButton>(*f.cockpit, "pause");
        // At the top, beside the Workshop button, above the state bar.
        CHECK(pause->mapTo(f.cockpit.get(), QPoint(0, 0)).y() ==
              child<QPushButton>(*f.cockpit, "workshop")->mapTo(f.cockpit.get(), QPoint(0, 0)).y());
        CHECK(pause->isEnabled());
        CHECK(pause->text() == "Pause"); // no key set
        CHECK(pause->toolTip().contains("Settings > Shortcuts"));
        pause->click();
        CHECK(asked == std::vector<bool>{ true });

        f.cockpit->setPauseKey("P");
        f.cockpit->refresh();
        CHECK(pause->text() == "Pause (P)");
        CHECK(pause->toolTip().contains("P"));
        CHECK_FALSE(pause->toolTip().contains("Settings > Shortcuts"));

        f.control.s.paused = true; // the menu, the key or the button paused it
        f.cockpit->refresh();
        CHECK(pause->text() == "Play (P)");
        pause->click();
        CHECK(asked == std::vector<bool>{ true, false });
        f.shot("cockpit-paused");

        f.control.s.game_loaded = false;
        f.control.s.paused = false;
        f.cockpit->refresh();
        CHECK_FALSE(pause->isEnabled());
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
    }

    TEST_CASE("Back to Normal, or Normal Here: corruption off and the ROM clean, but the game stays where it is")
    {
        Fixture f;
        f.control.running();
        f.cockpit->refresh();
        auto here = child<QPushButton>(*f.cockpit, "normal_here");
        CHECK(here->isEnabled()); // while it runs
        CHECK(here->toolTip().contains("where you are"));
        here->click();
        CHECK(f.control.calls.back() == "normal here");
        f.control.s.engine.active = false;
        f.control.s.can_go_back = false;
        f.control.s.back_to_normal = true;
        f.control.s.normal_here = true;
        f.cockpit->refresh();
        CHECK(child<QLabel>(*f.cockpit, "state")->text() == "Not corrupting · ROM clean, playing on from here");
        CHECK_FALSE(here->isEnabled()); // nothing left to clean
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
    }

    TEST_CASE("Start by resetting the game: only for a recipe that changes the ROM as it starts (UX-34)")
    {
        Fixture f;
        f.control.running(1);
        f.cockpit->refresh();
        auto box = child<QCheckBox>(*f.cockpit, "reset_at_start");
        CHECK(box->isHidden());
        f.control.s.rom_at_start = true;
        f.cockpit->refresh();
        CHECK_FALSE(box->isHidden());
        CHECK(box->isChecked());
        CHECK_FALSE(box->toolTip().isEmpty());
        box->click();
        CHECK(f.control.calls.back() == "reset at start off");
        f.cockpit->refresh();
        CHECK_FALSE(box->isChecked());
        CHECK(child<QPushButton>(*f.cockpit, "corrupt")->isEnabled());
        box->click();
        CHECK(f.control.calls.back() == "reset at start on");
    }

    TEST_CASE("New seed every start: a tick beside the seed; typing a seed takes it off (UX-42)")
    {
        Fixture f;
        f.control.running(1);
        f.cockpit->refresh();
        auto box = child<QCheckBox>(*f.cockpit, "new_seed");
        CHECK_FALSE(box->isHidden());
        CHECK_FALSE(box->isChecked());
        CHECK_FALSE(box->toolTip().isEmpty());
        box->click();
        CHECK(f.control.calls.back() == "new seed on");
        f.cockpit->refresh();
        CHECK(box->isChecked());
        auto seed = child<QLineEdit>(*f.cockpit, "seed");
        seed->setText("77");
        emit seed->returnPressed();
        CHECK(f.control.calls.back() == "seed 77");
        f.cockpit->refresh();
        CHECK_FALSE(box->isChecked());
    }

    TEST_CASE("what resets the recipe by itself: a list of inputs beside the button (UX-40)")
    {
        Fixture f;
        f.control.running(1);
        MemoryTrigger loading;
        loading.where = { corrupt::Target::WRAM, 0x100, 0x100 };
        f.control.game_triggers = { { "Loading", loading } };
        f.cockpit->refresh();
        auto map = child<QToolButton>(*f.cockpit, "reset_inputs_button");
        CHECK(map->isEnabled());
        CHECK(map->icon().isNull());
        map->click();
        auto dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        CHECK(dialog->objectName() == "reset_inputs");
        CHECK(child<QWidget>(*dialog, "reset_on")->isHidden()); // a rule's strength is another window's
        auto table = child<QTableWidget>(*dialog, "inputs");
        CHECK(table->isColumnHidden(2));
        CHECK(table->isColumnHidden(3));
        child<QPushButton>(*dialog, "add_input")->click();
        CHECK(f.control.calls.back() == "reset inputs 1");
        dialog->triggerFor(0, "Loading");
        REQUIRE(f.control.s.reset_on.size() == 1);
        CHECK(f.control.s.reset_on[0].trigger == "Loading");
        child<QCheckBox>(*dialog, "not_held_0")->setChecked(true);
        CHECK(f.control.s.reset_on[0].not_held);
        CHECK(child<QCheckBox>(*dialog, "not_held_0")->toolTip().contains("turns false"));
        CHECK(ui::audit(dialog).isEmpty());
        f.cockpit->refresh();
        CHECK_FALSE(map->icon().isNull());
        CHECK(map->toolTip().contains("Loading"));
        child<QPushButton>(*dialog, "remove_input_0")->click();
        QApplication::processEvents();
        CHECK(f.control.s.reset_on.empty());
        dialog->close();
    }

    TEST_CASE("Reset to normal and keep corrupting: one rule in its row, or everything under Stay Here (UX-33)")
    {
        Fixture f;
        f.control.running(3);
        f.control.s.can_go_back = true;
        f.control.s.rules[0].range = { corrupt::Target::ROM, 0, 0xFF };
        f.control.s.rules[1].range = { corrupt::Target::PICTURE, 0, 0x2E };
        f.cockpit->refresh();
        auto all = child<QPushButton>(*f.cockpit, "reset_and_continue");
        CHECK(all->text() == "Reset to Normal and Continue Corrupting");
        CHECK(all->isEnabled());
        all->click();
        CHECK(f.control.calls.back() == "reset and continue");
        CHECK(f.control.s.engine.active);

        auto one = [&](int i) { return child<QToolButton>(*f.cockpit, qPrintable(QString("reset_rule_%1").arg(i))); };
        CHECK(one(0)->isEnabled());
        CHECK(one(1)->isEnabled());
        CHECK_FALSE(one(2)->isEnabled()); // RAM
        CHECK(one(2)->toolTip().contains("RAM"));
        one(1)->click();
        QApplication::processEvents();
        CHECK(f.control.calls.back() == "reset rule 1");

        // Stopped, its changes still in: a rule's can go back; there is nothing to continue.
        f.control.s.engine.active = false;
        f.cockpit->refresh();
        CHECK(one(0)->isEnabled());
        CHECK_FALSE(all->isEnabled());
        f.control.s.back_to_normal = true;
        f.cockpit->refresh();
        CHECK_FALSE(one(0)->isEnabled());
        f.control.s.back_to_normal = false;
        f.control.s.moment_playing = true;
        f.cockpit->refresh();
        CHECK_FALSE(one(0)->isEnabled());

        // Its whole name fits, also at the panel's narrowest, and so does a rule's.
        f.control.s.moment_playing = false;
        f.control.s.engine.active = true;
        f.cockpit->refresh();
        f.cockpit->resize(f.cockpit->minimumSizeHint().width(), 760);
        f.cockpit->show();
        QApplication::processEvents();
        CHECK(f.cockpit->minimumSizeHint().width() <= 360);
        CHECK(all->width() >= all->sizeHint().width());
        auto rules = child<QTableWidget>(*f.cockpit, "rules");
        CHECK(rules->columnWidth(1) >= rules->fontMetrics().horizontalAdvance("rule 1"));
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
        f.shot("cockpit-resets");
    }

    TEST_CASE("Map opens a rule's Strength Map: inputs that move its strength, applied as you go (UX-19)")
    {
        Fixture f;
        f.control.running(2);
        f.cockpit->refresh();
        auto table = child<QTableWidget>(*f.cockpit, "rules");
        CHECK(table->item(1, 1)->icon().isNull()); // no map yet
        auto map_button = child<QToolButton>(*f.cockpit, "map_rule_1");
        CHECK(map_button->text() == "Map");
        CHECK(map_button->toolTip().contains("Strength Map"));
        // The rule's row is as tall as before and Strength keeps its room.
        f.shot("cockpit-map-buttons");

        std::function<void(QString)> heard;
        bool stopped = false;
        f.cockpit->listenForInput = [&](std::function<void(QString)> h) { heard = h; };
        f.cockpit->stopListening = [&] { stopped = true; };
        map_button->click();
        QApplication::processEvents();
        auto dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        CHECK(dialog->windowTitle().contains("rule 2"));
        CHECK(child<QLabel>(*dialog, "") != nullptr);
        CHECK_FALSE(child<QTableWidget>(*dialog, "inputs")->isVisible()); // empty: the hint instead

        // + Input: Unassigned, Set while held, 100.
        child<QPushButton>(*dialog, "add_input")->click();
        CHECK(f.control.calls.back() == "strength map 1 1");
        auto input = child<QPushButton>(*dialog, "input_0");
        CHECK(input->text() == "Unassigned");
        auto change = child<QComboBox>(*dialog, "change_0");
        CHECK(change->count() == 8); // six for the strength, two Reverts (UX-21)
        CHECK(change->currentText() == "Set while held");
        for (int i = 0; i < change->count(); i++)
            CHECK_FALSE(change->itemData(i, Qt::ToolTipRole).toString().isEmpty());

        // Map to a Key or Button: it listens, then the key is the input.
        auto menu = input->menu();
        REQUIRE(menu);
        QAction *key = nullptr, *pad = nullptr;
        for (auto a : menu->actions())
        {
            if (a->objectName() == "map_key")
                key = a;
            if (a->objectName() == "map_pad")
                pad = a;
        }
        REQUIRE(key);
        REQUIRE(pad);
        CHECK(key->isEnabled());
        key->trigger();
        REQUIRE(heard);
        CHECK(child<QPushButton>(*dialog, "input_0")->text().startsWith("Press a key"));
        heard("Keyboard q");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK(child<QPushButton>(*dialog, "input_0")->text() == "Keyboard q");
        CHECK(f.control.s.rules[1].strength_map[0].input.key == "Keyboard q");

        // Escape while listening: the input stays as it was.
        dialog->listenFor(0);
        heard(QString());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK(child<QPushButton>(*dialog, "input_0")->text() == "Keyboard q");

        // The change and the value, with decimals; the rule gets them at once.
        child<QComboBox>(*dialog, "change_0")->setCurrentIndex(4); // Add while held
        child<QDoubleSpinBox>(*dialog, "value_0")->setValue(0.5);
        CHECK(child<QSlider>(*dialog, "value_slider_0")->value() == 5);
        auto &entry = f.control.s.rules[1].strength_map[0];
        CHECK(entry.change == corrupt::MapChange::AddWhileHeld);
        CHECK(entry.value == doctest::Approx(0.5));

        // Map to the Game Pad: its dialog's choice is the input.
        child<QPushButton>(*dialog, "add_input")->click();
        dialog->choosePad = [](corrupt::MapInput &in) {
            in.pad = 2;
            in.buttons = corrupt::kPadA;
            return true;
        };
        dialog->padFor(1);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK(child<QPushButton>(*dialog, "input_1")->text() == "P2: A");
        CHECK(f.control.s.rules[1].strength_map.size() == 2);

        // Not held (UX-20): ticked, the input counts while up; a new input keeps it.
        auto not_held = child<QCheckBox>(*dialog, "not_held_1");
        CHECK_FALSE(not_held->isChecked());
        not_held->setChecked(true);
        CHECK(f.control.s.rules[1].strength_map[1].input.not_held);
        CHECK(child<QPushButton>(*dialog, "input_1")->text() == "P2: A"); // the column says it
        // Change says it too (UX-22): each choice in words for an input that's up.
        auto change1 = child<QComboBox>(*dialog, "change_1");
        CHECK(change1->itemText(0) == "Set while not held");
        CHECK(change1->itemText(1) == "Set on release");
        CHECK(change1->itemText(4) == "Add every frame not held");
        CHECK(change1->itemText(5) == "Subtract every frame not held");
        CHECK(change1->itemData(4, Qt::ToolTipRole).toString().contains("isn't held"));
        CHECK(change1->currentText() == "Set while not held"); // the same choice, reworded
        not_held->setChecked(false);
        CHECK(change1->itemText(4) == "Add while held");
        CHECK(change1->itemText(1) == "Set");
        not_held->setChecked(true);
        dialog->choosePad = [](corrupt::MapInput &in) {
            in = {};
            in.pad = 1;
            in.buttons = corrupt::kPadB;
            return true;
        };
        dialog->padFor(1);
        CHECK(f.control.s.rules[1].strength_map[1].input.not_held);
        CHECK(f.control.s.rules[1].strength_map[1].input.buttons == corrupt::kPadB);
        CHECK(StrengthMapDialog::inputText(f.control.s.rules[1].strength_map[1].input) == "Not held: P1: B");
        dialog->show();
        CHECK(ui::audit(dialog).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            dialog->grab().save(QString("%1/strength-map.png").arg(QString::fromLocal8Bit(dir)));

        // The bin removes one.
        child<QPushButton>(*dialog, "remove_input_1")->click();
        QApplication::processEvents();
        CHECK(f.control.s.rules[1].strength_map.size() == 1);

        // Closing while listening stops listening.
        dialog->listenFor(0);
        dialog->close();
        CHECK(stopped);
        QApplication::processEvents();

        // Back in the panel: the mapped rule has the icon, and hover says which input.
        f.cockpit->refresh();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK_FALSE(table->item(1, 1)->icon().isNull());
        CHECK(table->item(1, 1)->toolTip().contains("Keyboard q"));
        CHECK(table->item(0, 1)->icon().isNull());
        CHECK(child<QToolButton>(*f.cockpit, "map_rule_1")->toolTip().contains("1 input"));
        CHECK(ui::audit(f.cockpit.get()).isEmpty());
        f.shot("cockpit-mapped");
    }

    TEST_CASE("the game pad dialog: a pad (or any) and one of the twelve buttons (UX-19)")
    {
        corrupt::MapInput start;
        start.pad = 3;
        start.buttons = corrupt::kPadStart;
        PadDialog d(start);
        CHECK(d.input().pad == 3);
        CHECK(d.input().buttons == corrupt::kPadStart);
        child<QPushButton>(d, "pad_R")->click();
        child<QComboBox>(d, "pad")->setCurrentIndex(0);
        CHECK(d.input().pad == corrupt::kAnyPad);
        CHECK(d.input().buttons == corrupt::kPadR);
        CHECK(child<QPushButton>(d, "pad_Start")->isChecked() == false);
        CHECK(ui::audit(&d).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            d.grab().save(QString("%1/pad-dialog.png").arg(QString::fromLocal8Bit(dir)));

        PadDialog fresh({});
        CHECK(fresh.input().buttons == 0); // and OK is greyed until a button is picked
    }

    TEST_CASE("Base strength on reset in the Strength Map (UX-23): at the top, on for a new map")
    {
        Fixture f;
        f.control.running(2);
        f.control.s.rules[0].intensity = 0.4;
        f.control.s.rules_generation++;
        f.cockpit->refresh();

        child<QToolButton>(*f.cockpit, "map_rule_0")->click();
        QApplication::processEvents();
        auto dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        auto on = child<QCheckBox>(*dialog, "reset_on");
        auto slider = child<QSlider>(*dialog, "reset_slider");
        auto value = child<QSpinBox>(*dialog, "reset_value");
        CHECK_FALSE(on->isChecked()); // opening changes nothing
        CHECK_FALSE(slider->isEnabled());
        CHECK(value->value() == 40); // shows the rule's strength
        CHECK(f.control.s.rules[0].strength_reset == -1);

        // A new map gets it, at the rule's strength.
        child<QPushButton>(*dialog, "add_input")->click();
        CHECK(on->isChecked());
        CHECK(f.control.s.rules[0].strength_reset == 40);
        value->setValue(15);
        CHECK(slider->value() == 15);
        CHECK(f.control.s.rules[0].strength_reset == 15);
        slider->setValue(60);
        CHECK(value->value() == 60);
        CHECK(f.control.s.rules[0].strength_reset == 60);
        on->setChecked(false);
        CHECK(f.control.s.rules[0].strength_reset == -1);
        CHECK_FALSE(value->isEnabled());
        on->setChecked(true);
        CHECK(f.control.s.rules[0].strength_reset == 60);
        CHECK(f.control.s.rules[0].strength_map.size() == 1); // the map stays as it is

        // Opened again: as it was left.
        dialog->close();
        QApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        child<QToolButton>(*f.cockpit, "map_rule_0")->click();
        QApplication::processEvents();
        dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        CHECK(child<QCheckBox>(*dialog, "reset_on")->isChecked());
        CHECK(child<QSpinBox>(*dialog, "reset_value")->value() == 60);
        dialog->show();
        CHECK(ui::audit(dialog).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            dialog->grab().save(QString("%1/strength-map-reset.png").arg(QString::fromLocal8Bit(dir)));
    }

    TEST_CASE("Revert in the Strength Map (UX-21): by firing or byte beside it, greyed on the RAMs")
    {
        Fixture f;
        f.control.running(2);
        f.control.s.rules[0].range.target = corrupt::Target::VRAM;
        f.control.s.rules[1].range.target = corrupt::Target::WRAM;
        f.control.s.rules_generation++;
        f.cockpit->refresh();

        child<QToolButton>(*f.cockpit, "map_rule_0")->click();
        QApplication::processEvents();
        auto dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        child<QPushButton>(*dialog, "add_input")->click();
        auto change = child<QComboBox>(*dialog, "change_0");
        auto by = child<QComboBox>(*dialog, "by_0");
        auto model = qobject_cast<QStandardItemModel *>(change->model());
        REQUIRE(model);
        CHECK(model->item(6)->isEnabled());
        CHECK(model->item(6)->toolTip().contains("left as it is")); // the warning
        CHECK(by->isHidden());
        change->setCurrentIndex(6); // Revert while held
        CHECK_FALSE(by->isHidden());
        CHECK(f.control.s.rules[0].strength_map[0].change == corrupt::MapChange::RevertWhileHeld);
        by->setCurrentIndex(1);
        CHECK(f.control.s.rules[0].strength_map[0].by == corrupt::RevertBy::Byte);
        CHECK_FALSE(by->itemData(0, Qt::ToolTipRole).toString().isEmpty());
        dialog->show();
        CHECK(ui::audit(dialog).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            dialog->grab().save(QString("%1/strength-map-revert.png").arg(QString::fromLocal8Bit(dir)));
        dialog->close();
        QApplication::processEvents();

        // On work RAM: greyed, saying why.
        f.cockpit->refresh();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        child<QToolButton>(*f.cockpit, "map_rule_1")->click();
        QApplication::processEvents();
        dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        child<QPushButton>(*dialog, "add_input")->click();
        model = qobject_cast<QStandardItemModel *>(child<QComboBox>(*dialog, "change_0")->model());
        CHECK_FALSE(model->item(6)->isEnabled());
        CHECK_FALSE(model->item(7)->isEnabled());
        CHECK(model->item(6)->toolTip().contains("Greyed: not on wram"));
        CHECK(model->item(4)->isEnabled());
        dialog->close();
    }

    TEST_CASE("a trigger input (#91): the Strength Map window shows it and keeps it while the entry is edited")
    {
        StrengthMapEntry e;
        e.input.trigger = "Airborne";
        e.change = MapChange::AddWhileHeld;
        e.value = 1;
        std::vector<StrengthMapEntry> got;
        StrengthMapDialog dialog("rule 1", { e }, 20, 20, Target::PICTURE);
        dialog.onChanged = [&](const std::vector<StrengthMapEntry> &map, int) { got = map; };
        CHECK(child<QPushButton>(dialog, "input_0")->text() == "Trigger: Airborne");
        child<QCheckBox>(dialog, "not_held_0")->setChecked(true);
        CHECK(child<QPushButton>(dialog, "input_0")->text() == "Trigger: Airborne"); // Not held says it
        CHECK(StrengthMapDialog::inputText(got.at(0).input) == "Not: Airborne");
        child<QDoubleSpinBox>(dialog, "value_0")->setValue(2.5);
        REQUIRE(got.size() == 1);
        CHECK(got[0].input.trigger == "Airborne");
        CHECK(got[0].input.not_held);
        CHECK(got[0].value == doctest::Approx(2.5));
        dialog.show();
        CHECK(ui::audit(&dialog).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            dialog.grab().save(QString("%1/strength-map-trigger.png").arg(QString::fromLocal8Bit(dir)));
        dialog.close();
    }

    TEST_CASE("Map to a Trigger (#92): the game's triggers in the Input menu, and the Change words say true and false")
    {
        Fixture f;
        f.control.running(2);
        MemoryTrigger airborne;
        airborne.where = { Target::WRAM, 0x72, 0x72 };
        airborne.bit = 3;
        airborne.value = 1;
        MemoryTrigger lives;
        lives.where = { Target::WRAM, 0xDBE, 0xDBE };
        lives.test = TriggerTest::Below;
        lives.value = 2;
        f.control.game_triggers = { { "Airborne", airborne }, { "Nearly dead", lives } };
        f.cockpit->refresh();
        child<QToolButton>(*f.cockpit, "map_rule_1")->click();
        QApplication::processEvents();
        auto dialog = f.cockpit->strengthMap();
        REQUIRE(dialog);
        CHECK(std::count(f.control.calls.begin(), f.control.calls.end(), "triggers") >= 1);
        child<QPushButton>(*dialog, "add_input")->click();

        auto find_action = [](QMenu *menu, const QString &name) -> QAction * {
            for (auto a : menu->actions())
                if (a->objectName() == name)
                    return a;
            return nullptr;
        };
        auto menu = child<QPushButton>(*dialog, "input_0")->menu();
        REQUIRE(menu);
        auto map_trigger = find_action(menu, "map_trigger");
        REQUIRE(map_trigger);
        REQUIRE(map_trigger->menu());
        CHECK(map_trigger->isEnabled());
        CHECK(map_trigger->text() == "Map to a Trigger");
        auto items = map_trigger->menu()->actions();
        REQUIRE(items.size() == 2);
        CHECK(items[0]->text() == "Airborne");
        CHECK(items[0]->toolTip().contains("wram 0x00072 bit 3 is 1"));
        CHECK(items[1]->text() == "Nearly dead");
        CHECK_FALSE(items[1]->toolTip().isEmpty());

        // Picking one: the entry's input is the trigger, the Change words say true.
        child<QCheckBox>(*dialog, "not_held_0")->setChecked(false);
        items[0]->trigger();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        auto &entry = f.control.s.rules[1].strength_map.at(0);
        CHECK(entry.input.trigger == "Airborne");
        CHECK(entry.input.key.empty());
        CHECK(entry.input.pad < 0);
        CHECK(child<QPushButton>(*dialog, "input_0")->text() == "Trigger: Airborne");
        auto change = child<QComboBox>(*dialog, "change_0");
        CHECK(change->itemText(0) == "Set while true");
        CHECK(change->itemText(1) == "Set when it turns true");
        CHECK(change->itemText(2) == "Add when it turns true");
        CHECK(change->itemText(4) == "Add every frame true");
        CHECK(change->itemText(6) == "Revert every frame true");
        CHECK(change->itemData(4, Qt::ToolTipRole).toString().contains("true"));
        auto not_held = child<QCheckBox>(*dialog, "not_held_0");
        CHECK(not_held->toolTip().contains("false"));

        // Not held: false.
        not_held->setChecked(true);
        CHECK(f.control.s.rules[1].strength_map.at(0).input.not_held);
        CHECK(change->itemText(0) == "Set while false");
        CHECK(change->itemText(2) == "Add when it turns false");
        CHECK(change->itemText(5) == "Subtract every frame false");
        CHECK(change->itemData(5, Qt::ToolTipRole).toString().contains("false"));

        // A key in its place keeps Not held, and the words are a key's again. A listener set
        // after the rows were built enables Map to a Key or Button when the menu opens.
        std::function<void(QString)> heard;
        f.cockpit->listenForInput = [&](std::function<void(QString)> h) { heard = h; };
        dialog->listen = f.cockpit->listenForInput;
        auto key_action = find_action(child<QPushButton>(*dialog, "input_0")->menu(), "map_key");
        CHECK_FALSE(key_action->isEnabled());
        emit child<QPushButton>(*dialog, "input_0")->menu()->aboutToShow();
        CHECK(key_action->isEnabled());
        dialog->listenFor(0);
        REQUIRE(heard);
        heard("Keyboard q");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(f.control.s.rules[1].strength_map.at(0).input.key == "Keyboard q");
        CHECK(f.control.s.rules[1].strength_map.at(0).input.trigger.empty());
        CHECK(f.control.s.rules[1].strength_map.at(0).input.not_held);
        CHECK(change->itemText(0) == "Set while not held");

        // And a trigger in place of a key keeps Not held too.
        find_action(child<QPushButton>(*dialog, "input_0")->menu(), "map_trigger")->menu()->actions()[1]->trigger();
        CHECK(f.control.s.rules[1].strength_map.at(0).input.trigger == "Nearly dead");
        CHECK(f.control.s.rules[1].strength_map.at(0).input.key.empty());
        CHECK(f.control.s.rules[1].strength_map.at(0).input.not_held);
        CHECK(change->itemText(0) == "Set while false");
        dialog->show();
        CHECK(ui::audit(dialog).isEmpty());
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            dialog->grab().save(QString("%1/strength-map-pick-trigger.png").arg(QString::fromLocal8Bit(dir)));
            auto input_menu = child<QPushButton>(*dialog, "input_0")->menu();
            input_menu->grab().save(QString("%1/strength-map-input-menu.png").arg(QString::fromLocal8Bit(dir)));
            find_action(input_menu, "map_trigger")->menu()->grab().save(
                QString("%1/strength-map-trigger-menu.png").arg(QString::fromLocal8Bit(dir)));
        }
        dialog->close();
        QApplication::processEvents();
    }

    TEST_CASE("Only while in the Map window (UX-43): always by default, a trigger or not it, used at once")
    {
        Fixture f;
        f.control.running(2);
        MemoryTrigger airborne;
        airborne.where = { Target::WRAM, 0x72, 0x72 };
        airborne.bit = 3;
        f.control.game_triggers = { { "Airborne", airborne } };
        f.control.s.script_triggers = { "Three jumps" };
        f.cockpit->refresh();
        auto open = [&]() -> StrengthMapDialog * {
            child<QToolButton>(*f.cockpit, "map_rule_1")->click();
            QApplication::processEvents();
            return f.cockpit->strengthMap();
        };
        auto pick = [](QComboBox *box, const QString &data) {
            REQUIRE(box->findData(data) >= 0);
            box->setCurrentIndex(box->findData(data));
        };
        auto dialog = open();
        REQUIRE(dialog);
        auto gate = child<QComboBox>(*dialog, "while");
        CHECK(gate->isVisibleTo(dialog));
        CHECK(gate->isEnabled());
        REQUIRE(gate->count() == 5); // always; the script's and the game's, each and not
        CHECK(gate->currentText() == "Always (no trigger)");
        CHECK(gate->itemText(1) == "Three jumps");
        for (int i = 0; i < gate->count(); i++)
            CHECK_FALSE(gate->itemData(i, Qt::ToolTipRole).toString().isEmpty());
        CHECK(gate->itemData(3, Qt::ToolTipRole).toString().contains("wram 0x00072 bit 3 is 1"));
        auto said = [&] { return std::count_if(f.control.calls.begin(), f.control.calls.end(), [](auto &c) { return c.find("only while") == 0; }); };
        CHECK(said() == 0); // opening it changes nothing
        pick(gate, "!Airborne");
        CHECK(f.control.calls.back() == "only while 1 !Airborne");
        CHECK(said() == 1);
        CHECK(ui::audit(dialog).isEmpty());

        // The panel marks the rule and says it; the map is still empty, and opening it again shows it.
        f.cockpit->refresh();
        CHECK_FALSE(child<QTableWidget>(*f.cockpit, "rules")->item(1, 1)->icon().isNull());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row's buttons
        CHECK(child<QToolButton>(*f.cockpit, "map_rule_1")->toolTip().contains("Only while: Not Airborne"));
        CHECK(f.control.s.rules[1].strength_map.empty());
        dialog = open();
        REQUIRE(dialog);
        gate = child<QComboBox>(*dialog, "while");
        CHECK(gate->currentText() == "Not Airborne");
        pick(gate, "");
        CHECK(f.control.calls.back() == "only while 1 ");

        // One the game doesn't have stays listed, and says so.
        f.control.s.rules[1].when.only_while = "Swimming";
        dialog = open();
        REQUIRE(dialog);
        CHECK(child<QComboBox>(*dialog, "while")->currentText().contains("no such trigger"));

        // A rule that fires as the run starts, or as a trigger turns, can't wait for one.
        for (auto type : { TriggerType::AtLoad, TriggerType::TurnsTrue })
        {
            f.control.s.rules[1].when = { .type = type, .turns = type == TriggerType::AtLoad ? "" : "Airborne" };
            dialog = open();
            REQUIRE(dialog);
            CHECK_FALSE(child<QComboBox>(*dialog, "while")->isEnabled());
            CHECK(child<QComboBox>(*dialog, "while")->toolTip().contains("Greyed"));
        }
        StrengthMapDialog resets(std::vector<MapInput>{}); // what resets everything: nothing to wait for
        CHECK_FALSE(child<QComboBox>(resets, "while")->isVisibleTo(&resets));
    }

    TEST_CASE("Map to a Trigger with none: greyed, and it says how to make one; a missing trigger is said")
    {
        StrengthMapEntry e;
        e.input.trigger = "Swimming";
        StrengthMapDialog dialog("rule 1", { e, StrengthMapEntry{} }, -1, 20, Target::PICTURE);
        CHECK(child<QPushButton>(dialog, "input_0")->text() == "Trigger: Swimming"); // not told the game's yet
        dialog.setTriggers({});
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK(child<QPushButton>(dialog, "input_0")->text() == "Trigger: Swimming (this game has no such trigger)");
        QAction *map_trigger = nullptr;
        for (auto a : child<QPushButton>(dialog, "input_1")->menu()->actions())
            if (a->objectName() == "map_trigger")
                map_trigger = a;
        REQUIRE(map_trigger);
        CHECK_FALSE(map_trigger->isEnabled());
        CHECK(map_trigger->toolTip().contains("Triggers page"));

        MemoryTrigger swimming;
        swimming.where = { Target::WRAM, 0x75, 0x75 };
        swimming.value = 1;
        dialog.setTriggers({ { "Swimming", swimming } });
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the old row widgets go
        CHECK(child<QPushButton>(dialog, "input_0")->text() == "Trigger: Swimming");
        for (auto a : child<QPushButton>(dialog, "input_1")->menu()->actions())
            if (a->objectName() == "map_trigger")
                CHECK(a->isEnabled());
        CHECK(child<QLabel>(dialog, "intro")->text().contains("trigger"));
        dialog.show();
        CHECK(ui::audit(&dialog).isEmpty());
        dialog.close();
    }
}

