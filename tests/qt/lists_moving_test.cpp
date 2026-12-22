// What happens when a list, a game or a key moves on while a window is open: the choice made
// stays the one that was made (the bug sweep of 2026-12-22).
#include "doctest/doctest.h"
#include "ButtonsBar.hpp"
#include "Cockpit.hpp"
#include "ExploreRunner.hpp"
#include "FunctionEditor.hpp"
#include "FunctionsPage.hpp"
#include "RecipeActions.hpp"
#include "RuleEditor.hpp"
#include "SoundPage.hpp"
#include "StrengthMapDialog.hpp"
#include "SurvivorsPanel.hpp"
#include "WorkshopPages.hpp"
#include "corrupt/rule_text.h"
#include "fake_control.h"
#include "fake_functions.h"

#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTableWidget>

namespace
{
template <class W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}
void wait(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
}
RecipeEntry entry(const std::string &name)
{
    RecipeEntry e;
    e.name = name;
    e.path = "/lib/" + recipe_file_stem(name) + ".json";
    e.recipe = Recipe{};
    e.recipe->name = name;
    return e;
}
Library::ExplorationEntry exploration(const std::string &name, std::vector<uint32_t> ids)
{
    Library::ExplorationEntry e;
    e.dir = "/tmp/library/explored/" + name;
    e.exploration.name = e.exploration.moment = name;
    for (auto id : ids)
    {
        Candidate c;
        c.rank = uint32_t(e.exploration.candidates.size() + 1);
        c.id = id;
        c.moment_file = "m" + std::to_string(id);
        e.exploration.candidates.push_back(c);
    }
    return e;
}
StrengthMapEntry on_key(const char *key)
{
    StrengthMapEntry e;
    e.input.key = key;
    return e;
}
} // namespace

TEST_SUITE("lists that move")
{
    TEST_CASE("the recipe picked is the one loaded, though saving first put another before it")
    {
        struct Saving : FakeControl
        {
            SaveResult saveAs(const std::string &name, const std::string &notes) override
            {
                entries.insert(entries.begin(), entry(name));
                s.recipe_path = entries[0].path;
                s.untitled = s.edited = false;
                return FakeControl::saveAs(name, notes);
            }
        } control;
        control.running(1);
        control.s.untitled = control.s.edited = true;
        control.s.recipe_path.clear();
        control.entries = { entry("Boss rush"), entry("Yoshi"), entry("Zeta") };
        QWidget parent;
        RecipeActions actions(control, &parent, {});
        actions.askUnsaved = [](auto &, auto &) { return RecipeActions::Unsaved::Save; };
        actions.askText = [](auto &, auto &, auto &) { return std::optional<QString>("Alpha"); };
        actions.refreshEntries();
        CHECK(actions.choose("mine:2"));
        CHECK(control.last_loaded.name == "Zeta");
    }

    TEST_CASE("Save As offers a free name, and asks before it writes over another recipe")
    {
        FakeControl control;
        control.running(1);
        control.s.untitled = true;
        control.s.recipe_path.clear();
        control.entries = { entry("My recipe") };
        QWidget parent;
        RecipeActions actions(control, &parent, {});
        QString offered, answer = "My recipe!"; // another name, the same file
        bool yes = false;
        int asked = 0;
        actions.askText = [&](auto &, auto &, auto &text) {
            offered = text;
            return std::optional<QString>(answer);
        };
        actions.confirm = [&](auto &, auto &) {
            asked++;
            return yes;
        };
        CHECK_FALSE(actions.saveAs());
        CHECK(offered == "My recipe 2");
        CHECK(asked == 1);
        yes = true;
        CHECK(actions.saveAs());
        CHECK(control.calls.back() == "save as My recipe!");
        // Its own file isn't someone else's.
        control.s.untitled = false;
        control.s.recipe_path = control.entries[0].path;
        CHECK(actions.saveAs());
        CHECK(asked == 2);
    }

    TEST_CASE("a rule edited while a friend loads another recipe isn't put into that one")
    {
        FakeControl control;
        control.running(3);
        QWidget parent;
        RecipeActions actions(control, &parent, {});
        actions.confirm = [](auto &, auto &) { return true; };
        bool friend_acts = false;
        actions.editor = [&](const Rule &rule, auto &) {
            if (friend_acts)
                control.running(3);
            else
                control.s.rules[1].salt = 77; // the guard re-rolled it
            return std::optional<Rule>(rule);
        };
        actions.editRule(1);
        CHECK(control.calls.back() == "replace rule 1 rule 2");
        control.calls.clear();
        friend_acts = true;
        actions.editRule(1);
        CHECK(control.calls.empty());
    }

    TEST_CASE("lists filled again under a question: the backup and the exploration asked about")
    {
        FakeControl control;
        for (int i = 0; i < 3; i++)
            control.backup_list.push_back({ "/tmp/backups/20260101_12000" + std::to_string(i) + "_auto.srm", BackupClock::now() });
        SafetyPage safety(control);
        safety.refresh(control.s);
        child<QListWidget>(safety, "backups")->setCurrentRow(1);
        safety.confirm = [&](auto &, auto &) {
            for (int i = 0; i < 9; i++)
                safety.refresh(control.s);
            return true;
        };
        child<QPushButton>(safety, "restore_backup")->click();
        CHECK(control.calls.back() == "restore 20260101_120001_auto.srm");

        control.exploration_list = { exploration("one", { 1 }), exploration("two", { 2 }) };
        ExploreRunner runner;
        ExploredPage explored(control, runner);
        explored.confirm = [&](auto &, auto &) {
            control.exploration_list.insert(control.exploration_list.begin(), exploration("zero", { 3 }));
            for (int i = 0; i < 21; i++)
                explored.refresh(control.s);
            return true;
        };
        child<QPushButton>(explored, "delete_exploration")->click();
        CHECK(control.calls.back() == "delete exploration one");
    }

    TEST_CASE("the candidate played is the one rated, though a better one came in above it")
    {
        FakeControl control;
        control.exploration_list = { exploration("one", { 11, 12, 13 }) };
        ExploreRunner runner;
        ExploredPage page(control, runner);
        child<QTableWidget>(page, "candidates")->selectRow(1);
        control.exploration_list = { exploration("one", { 99, 11, 12, 13 }) };
        for (int i = 0; i < 21; i++)
            page.refresh(control.s);
        child<QPushButton>(page, "rate_good")->click();
        CHECK(control.calls.back() == "rate one 12 good");
    }

    TEST_CASE("a strength map stops listening when its rows move, or another input is chosen")
    {
        std::function<void(const QString &)> hears;
        std::vector<StrengthMapEntry> got;
        StrengthMapDialog dialog("r", { on_key("Keyboard a"), on_key("Keyboard b"), on_key("Keyboard c") }, -1, 100, Target::WRAM);
        dialog.listen = [&](auto heard) { hears = heard; };
        dialog.stopListening = [&] { hears = nullptr; };
        dialog.onChanged = [&](auto &map, int) { got = map; };
        dialog.listenFor(1);
        CHECK(hears);
        child<QPushButton>(dialog, "remove_input_0")->click();
        QApplication::processEvents();
        CHECK_FALSE(hears);
        REQUIRE(got.size() == 2);
        CHECK(got[1].input.key == "Keyboard c");

        dialog.choosePad = [](MapInput &input) {
            input = MapInput{ .pad = 1, .buttons = kPadA };
            return true;
        };
        dialog.listenFor(0);
        dialog.padFor(0);
        CHECK_FALSE(hears);
        CHECK(got[0].input.pad == 1);

        PadDialog pad(MapInput{ .pad = 7, .buttons = kPadA }); // a recipe can say up to 8
        CHECK(pad.input().pad == 7);
    }

    TEST_CASE("the Functions page fills when the first functions turn up, and follows another game")
    {
        FakeFunctions source;
        auto rows = source.rows;
        source.rows.clear();
        FunctionsPage page(source);
        page.show();
        auto table = child<QTableWidget>(page, "functions");
        source.rows = rows;
        wait(700);
        CHECK(table->rowCount() == int(rows.size()));
        source.rows.clear();
        source.add_busy(0x7000);
        wait(700);
        REQUIRE(table->rowCount() == 1);
        CHECK(table->item(0, 0)->text() == "$80:7000");
    }

    TEST_CASE("Change It closes when another game is opened")
    {
        FakeFunctions source;
        source.changeOptions(0x19EE);
        FunctionEditor editor(source, source.rows[0]);
        editor.show();
        source.clean.assign(0x3000, 0x11);
        source.now = source.clean;
        wait(1200);
        CHECK_FALSE(editor.isVisible());
        child<QPushButton>(editor, "keep")->click();
        CHECK(source.kept_changes.empty());
    }

    TEST_CASE("a kept redirect to a function that isn't in the list stays")
    {
        FakeFunctions source;
        source.changeOptions(0x19EE);
        Change kept;
        kept.function = 0x19EE;
        kept.at = 0x19F6;
        kept.kind = ChangeKind::Redirect;
        kept.was = { 0x20, 0x3C, 0x9D };
        kept.value = { 0x20, 0x00, 0xB0 };
        source.rows[0].changes = { kept };
        FunctionEditor editor(source, source.rows[0]);
        editor.show();
        child<QTableWidget>(editor, "lines")->selectRow(4);
        CHECK(child<QComboBox>(editor, "call")->currentText().contains("As the recipe has it"));
        child<QComboBox>(editor, "hotkey")->setCurrentIndex(2);
        child<QPushButton>(editor, "keep")->click();
        REQUIRE(source.kept_changes.size() == 1);
        CHECK(source.kept_changes[0].kind == ChangeKind::Redirect);
        CHECK(source.kept_changes[0].value == kept.value);
    }

    TEST_CASE("the rule editor keeps what it can't show")
    {
        SizedMemory sizes;
        Rule script = default_rule();
        script.range = { Target::ROM, 0, 0xFFFF };
        script.op = {};
        script.op.type = OpType::ScriptSwap;
        script.op.engine = 0x9A8E;
        RuleEditor engines(script, {}, sizes);
        engines.setScriptEngines({ { 5, "another" } });
        CHECK(engines.rule().op.engine == 0x9A8Eu);

        for (uint32_t frames : { 0u, 1u, 10u, 90000u })
        {
            Rule kill = script;
            kill.op = {};
            kill.op.type = OpType::Kill;
            kill.op.put_back = frames;
            CHECK(RuleEditor(kill, {}, sizes).rule().op.put_back == frames);
        }
        Rule gamma = default_rule();
        gamma.op = {};
        gamma.op.type = OpType::Levels;
        gamma.op.curve = Curve::Gamma;
        gamma.op.amount = 1.333;
        CHECK(RuleEditor(gamma, {}, sizes).rule().op.amount == 1.333);

        // An aim picked before What became one that fills a whole area doesn't stop OK from
        // where it can't be seen.
        Rule aimed = default_rule();
        aimed.range = { Target::ROM, 0, 0xFFFF };
        aimed.aim.role = Role::Opcode;
        RuleEditor editor(aimed, {}, sizes);
        editor.setOp(OpType::Fill);
        CHECK(editor.error().isEmpty());
    }

    TEST_CASE("a toggle pressed while nothing listens still shows what's on")
    {
        ButtonsBar bar;
        ButtonSlot b;
        b.key = 1;
        b.toggle = true;
        bar.setButtons({ b });
        b.on = true;
        bar.setButtons({ b });
        auto push = child<QPushButton>(bar, "button_1");
        CHECK(push->toolTip().contains("back"));
        push->click();
        CHECK(push->isChecked());
    }

    TEST_CASE("a changed byte that changes again shows its new value among the survivors")
    {
        struct Source : SurvivorSource
        {
            std::vector<Survivor> list;
            std::vector<Survivor> survivors() override { return list; }
            std::vector<Pin> pins() override { return {}; }
            std::string pin(const std::vector<uint32_t> &, const std::string &) override { return {}; }
            void unpin(const std::vector<uint32_t> &) override {}
        } source;
        Survivor s;
        s.offset = 0x100;
        s.was = 1;
        s.now = 0x22;
        source.list = { s };
        SurvivorsPanel panel(source);
        source.list[0].now = 0x33;
        panel.refresh();
        CHECK(child<QTableWidget>(panel, "survivors")->item(0, 1)->text().contains("33"));
    }

    TEST_CASE("a seed with a 0 in front is that number, and $ is hexadecimal")
    {
        FakeControl control;
        control.running(1);
        QWidget parent;
        RecipeActions actions(control, &parent, {});
        Cockpit panel(control, actions);
        auto edit = child<QLineEdit>(panel, "seed");
        for (auto [typed, seed] : { std::pair{ "0123", 123 }, { "099", 99 }, { "$1F", 31 }, { "0x1F", 31 } })
        {
            edit->setText(typed);
            emit edit->returnPressed();
            CHECK(control.calls.back() == "seed " + std::to_string(seed));
        }
    }

    TEST_CASE("a sound slider pressed and let go where it was sets nothing")
    {
        FakeControl control;
        control.sound_state.now[0] = 40;
        SoundPage page(control);
        auto slider = child<QSlider>(page, "sound_0");
        control.calls.clear();
        slider->setSliderDown(true);
        slider->setSliderDown(false);
        CHECK(control.calls.empty());
    }
}
