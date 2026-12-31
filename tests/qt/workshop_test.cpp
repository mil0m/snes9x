#include "doctest/doctest.h"
#include "FunctionsPage.hpp"
#include "IntensitySlider.hpp"
#include "MemoryViewer.hpp"
#include "RecipeActions.hpp"
#include "UiKit.hpp"
#include "ExploreCharts.hpp"
#include "CauseRunner.hpp"
#include "GifRunner.hpp"
#include "MomentPictures.hpp"
#include "ExploreRunner.hpp"
#include "Workshop.hpp"
#include "WorkshopPages.hpp"
#include "fake_control.h"
#include "fake_functions.h"

#include <QDragEnterEvent>
#include <QMimeData>
#include <QUrl>
#include <QTimer>
#include <QMenu>
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QTemporaryDir>
#include <fstream>
#include <algorithm>
#include <optional>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTableWidget>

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

struct Fixture
{
    FakeControl control;
    FakeFunctions functions;
    EmptySurvivors survivors;
    EmptyMemory memory;
    QWidget parent;
    RecipeActions actions{ control, &parent, {} };
    Workshop workshop{ control, actions, functions, survivors, memory };

    Fixture()
    {
        actions.confirm = [](const QString &, const QString &) { return true; };
        workshop.resize(std::max(1000, workshop.minimumSizeHint().width()), 720);
    }
    void shot(const char *name)
    {
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            QDir().mkpath(QString::fromLocal8Bit(dir));
            workshop.show();
            workshop.refresh();
            QApplication::processEvents(); // the tables' rows fit their final widths
            workshop.refresh();
            QApplication::processEvents();
            workshop.grab().save(QString("%1/%2.png").arg(QString::fromLocal8Bit(dir), name));
        }
    }
};

} // namespace

TEST_SUITE("workshop")
{
    TEST_CASE("thirteen pages in the sidebar; showPage switches to one")
    {
        Fixture f;
        auto sidebar = child<QListWidget>(f.workshop, "workshop_pages");
        REQUIRE(sidebar->count() == 14);
        QStringList names;
        for (int i = 0; i < sidebar->count(); i++)
            names << sidebar->item(i)->text();
        CHECK(names == QStringList{ "Recipe", "Functions", "Memory", "ROM", "Safety", "Sharing", "Moments", "Explored",
                                    "Find", "Sound", "Triggers", "Viewers", "Script", "Characters" });
        CHECK(f.workshop.page() == WorkshopPage::Recipe);
        f.workshop.showPage(WorkshopPage::Safety);
        CHECK(f.workshop.page() == WorkshopPage::Safety);
        CHECK(sidebar->currentRow() == int(WorkshopPage::Safety));
        sidebar->setCurrentRow(int(WorkshopPage::Functions));
        CHECK(f.workshop.page() == WorkshopPage::Functions);
        f.workshop.close();
    }

    TEST_CASE("Functions' Show in ROM opens the Memory page")
    {
        Fixture f;
        f.workshop.showPage(WorkshopPage::Functions);
        REQUIRE(f.workshop.functionsPage()->onShowInRom);
        f.workshop.functionsPage()->onShowInRom(0x19EE, 0x1A0F);
        CHECK(f.workshop.page() == WorkshopPage::Memory);
        f.workshop.close();
    }

    TEST_CASE("Memory fits the window whatever it says: the picture gives way, the page doesn't scroll (UX-32)")
    {
        Fixture s;
        s.workshop.showPage(WorkshopPage::Memory);
        s.workshop.show();
        QApplication::processEvents();
        auto pixels = s.workshop.findChild<QWidget *>("pixels");
        REQUIRE(pixels);
        QScrollArea *page = nullptr;
        for (auto w = pixels->parentWidget(); w && !page; w = w->parentWidget())
            page = qobject_cast<QScrollArea *>(w);
        REQUIRE(page);
        auto target = page->findChild<QComboBox *>("target");
        REQUIRE(target);
        for (const char *t : { "rom", "wram", "vram" })
        {
            CAPTURE(t);
            target->setCurrentIndex(target->findData(t));
            QApplication::processEvents();
            CHECK(page->verticalScrollBar()->maximum() == 0);
        }
        // In a short window it does scroll, rather than squeeze the picture to a sliver.
        s.workshop.resize(1000, 420);
        QApplication::processEvents();
        CHECK(page->verticalScrollBar()->maximum() > 0);
        CHECK(pixels->height() >= 255);
        s.workshop.close();
    }

    TEST_CASE("Recipe: the rules in full, and what else the recipe keeps, with Remove")
    {
        Fixture f;
        f.control.running(2);
        f.control.s.rule_crashes = { 0, 4 };
        f.control.s.kept = { { KeptItem::Kind::Switch, 0x8000, "gravity off", "button 2 · starts off" },
                             { KeptItem::Kind::Pins, 0, "12 pinned bytes", "ROM changes kept from the survivors" } };
        auto &page = *f.workshop.recipePage();
        page.refresh(f.control.status());
        CHECK(child<QLabel>(page, "recipe_name")->text() == "Gravity mess");
        auto rules = child<QTableWidget>(page, "rules");
        REQUIRE(rules->rowCount() == 2);
        CHECK(rules->columnCount() == 6); // the last is each rule's bin (UX-5)
        CHECK(rules->item(1, 4)->text() == "4");
        auto kept = child<QTableWidget>(page, "kept");
        REQUIRE(kept->rowCount() == 2);
        CHECK(kept->item(0, 0)->text() == "gravity off");
        CHECK(kept->item(1, 1)->text() == "ROM changes kept from the survivors");
        // Each line has its own bin (UX-5), which asks first.
        CHECK(page.findChild<QPushButton *>("remove_kept") == nullptr);
        QStringList asked;
        bool answer = false;
        f.actions.confirm = [&](const QString &, const QString &question) {
            asked << question;
            return answer;
        };
        auto calls = f.control.calls.size();
        child<QPushButton>(page, "remove_kept_1")->click();
        QApplication::processEvents();
        REQUIRE(asked.size() == 1);
        CHECK(asked[0].contains("12 pinned bytes"));
        CHECK(f.control.calls.size() == calls); // asked, and no
        answer = true;
        CHECK(child<QPushButton>(page, "remove_kept_0")->toolTip().contains("gravity off"));
        child<QPushButton>(page, "remove_kept_0")->click();
        QApplication::processEvents();
        CHECK(f.control.calls.back() == "remove kept gravity off");
        CHECK(ui::audit(&page).isEmpty());
        f.shot("workshop-recipe");
    }

    TEST_CASE("Recipe: each rule's Strength slider says what it means, times all rules (#73)")
    {
        Fixture f;
        f.control.running(1);
        f.control.s.rules[0].op = { .type = OpType::NopOut };
        f.control.s.rules[0].range = { Target::ROM, 0, 0xFFFF };
        f.control.s.rules[0].count = 4;
        auto &page = *f.workshop.recipePage();
        page.refresh(f.control.status());
        auto slider = dynamic_cast<IntensitySlider *>(child<QTableWidget>(page, "rules")->cellWidget(0, 3));
        REQUIRE(slider);
        CHECK(slider->toolTip() == "At 100%: changes 4 instructions each time it fires.");
        CHECK(child<QTableWidget>(page, "rules")->horizontalHeaderItem(3)->toolTip().contains("all rules"));
        f.control.s.intensity = 0.5;
        page.refresh(f.control.status());
        CHECK(slider->toolTip() == "At 50% (100% × 50% for all rules): changes 2 of its 4 instructions each time it fires.");
    }

    TEST_CASE("Recipe: Add Rule goes through the editor; New asks for a name; Remember runs")
    {
        Fixture f;
        f.control.running(1);
        auto &page = *f.workshop.recipePage();
        page.refresh(f.control.status());
        f.actions.editor = [](const Rule &rule, const QString &) -> std::optional<Rule> {
            Rule r = rule;
            r.name = "sparkle";
            return r;
        };
        child<QPushButton>(page, "add_rule")->click();
        CHECK(f.control.calls.back() == "add rule sparkle");
        child<QPushButton>(page, "new_recipe")->click();
        CHECK(f.control.calls.back() == "new "); // Untitled: no name asked (#74)
        child<QCheckBox>(page, "moments")->setChecked(!child<QCheckBox>(page, "moments")->isChecked());
        CHECK(f.control.calls.back().rfind("moments", 0) == 0);
        // Each rule has its own bin (UX-5): no picking the row first.
        CHECK(page.findChild<QPushButton *>("remove_rule") == nullptr);
        child<QPushButton>(page, "remove_rule_0")->click();
        QApplication::processEvents();
        CHECK(f.control.calls.back() == "remove rule 0");
    }

    TEST_CASE("ROM: what changed and what's learned; Export and Restore Clean")
    {
        Fixture f;
        f.control.running();
        f.control.s.rom_changed = 120;
        f.control.s.rom_used = 30;
        f.control.s.functions = 60;
        f.control.s.code.seen = true;
        f.control.s.code.code = 3132;
        auto &page = *f.workshop.romPage();
        page.refresh(f.control.status());
        CHECK(child<QLabel>(page, "rom_changed")->text().contains("120 bytes changed, 30 of them used"));
        CHECK(child<QLabel>(page, "rom_learned")->text().contains("60 functions known"));
        page.askSavePath = [](const QString &, const QString &) { return QString("/tmp/pocky.sfc"); };
        child<QPushButton>(page, "export_rom")->click();
        CHECK(f.control.calls.back() == "export pocky.sfc");
        page.askPatchPath = [](const QString &, const QString &start) {
            CHECK(start.endsWith(".bps"));
            return QString("/tmp/pocky.bps");
        };
        child<QPushButton>(page, "export_patch")->click();
        CHECK(f.control.calls.back() == "patch pocky.bps");
        f.control.s.rom_changed = 0;
        page.refresh(f.control.status());
        CHECK_FALSE(child<QPushButton>(page, "export_patch")->isEnabled());
        f.control.s.rom_changed = 120;
        page.refresh(f.control.status());
        child<QPushButton>(page, "restore_rom")->click();
        CHECK(f.control.calls.back() == "restore clean rom");
        CHECK_FALSE(child<QPushButton>(page, "clear_paint")->isEnabled());
    }

    TEST_CASE("Safety: the guard's switches follow the session and change it")
    {
        Fixture f;
        f.control.s.instant_enabled = false;
        f.control.s.crashes = 1;
        f.control.s.last_crash = "frozen at $80:1234";
        f.control.backup_list = { { "/tmp/backups/goof_20261102_auto.srm", {} } };
        auto &page = *f.workshop.safetyPage();
        page.refresh(f.control.status());
        CHECK(child<QCheckBox>(page, "detect")->isChecked());
        CHECK_FALSE(child<QCheckBox>(page, "instant_revert")->isChecked());
        CHECK(child<QLabel>(page, "crash_status")->text().contains("frozen at $80:1234"));
        child<QCheckBox>(page, "instant_revert")->click();
        CHECK(f.control.calls.back() == "instant on");
        child<QCheckBox>(page, "test_first")->click();
        CHECK(f.control.calls.back() == "test first off");
        auto policy = child<QComboBox>(page, "policy");
        policy->activated(policy->findData("disable"));
        CHECK(f.control.calls.back() == "policy disable");
        auto backups = child<QListWidget>(page, "backups");
        REQUIRE(backups->count() == 1);
        CHECK(backups->item(0)->text().contains("while playing"));
        backups->setCurrentRow(0);
        page.confirm = [](const QString &, const QString &) { return true; };
        child<QPushButton>(page, "restore_backup")->click();
        CHECK(f.control.calls.back() == "restore goof_20261102_auto.srm");
    }

    TEST_CASE("Safety: how far ahead ROM changes are tested, the recipe's own")
    {
        Fixture f;
        auto &page = *f.workshop.safetyPage();
        page.refresh(f.control.status());
        auto look = child<QDoubleSpinBox>(page, "look_ahead");
        CHECK(look->isEnabled());
        CHECK(look->value() == kTestFirstSeconds);
        CHECK(look->toolTip().contains("lands sooner"));
        auto calls = f.control.calls.size();
        page.refresh(f.control.status());
        CHECK(f.control.calls.size() == calls); // showing it doesn't change it
        look->setValue(1.5);
        CHECK(f.control.calls.back() == "look ahead 15");
        page.refresh(f.control.status());
        CHECK(look->value() == 1.5);
        f.control.s.test_first_seconds = 0; // a recipe that turns it off
        page.refresh(f.control.status());
        CHECK(look->text() == "Off");
        f.control.s.test_first_enabled = false;
        page.refresh(f.control.status());
        CHECK_FALSE(look->isEnabled());
    }

    TEST_CASE("Safety: It Soft Locked beside It Crashed, the same way back (UX-9)")
    {
        Fixture f;
        auto &page = *f.workshop.safetyPage();
        page.refresh(f.control.status());
        auto crashed = child<QPushButton>(page, "mark_crash");
        auto soft = child<QPushButton>(page, "mark_soft_lock");
        CHECK(soft->text() == "It Soft Locked: Go Back");
        CHECK_FALSE(soft->icon().isNull());
        CHECK(soft->toolTip().contains("still draws"));
        CHECK(soft->toolTip().contains("as It Crashed does"));
        CHECK(soft->isEnabled() == crashed->isEnabled());
        CHECK(soft->isHidden() == crashed->isHidden());
        f.workshop.showPage(WorkshopPage::Safety);
        QApplication::processEvents();
        CHECK(soft->geometry().top() == crashed->geometry().top());
        CHECK(soft->geometry().left() > crashed->geometry().right());
        crashed->click();
        CHECK(f.control.calls.back() == "mark crash");
        soft->click();
        CHECK(f.control.calls.back() == "mark soft lock");
        CHECK(ui::audit(&page).isEmpty());
    }

    TEST_CASE("Safety: each switch says what it does, what off means, and what it has done (#76)")
    {
        PanelStatus s;
        s.game_loaded = s.has_recipe = true;
        // Catch crashes: what it watches for, what it does, what off means.
        auto guard = guard_note(s);
        CHECK(guard.contains("freezing or going black while you press buttons"));
        CHECK(guard.contains("goes back a few seconds"));
        CHECK(guard.contains("Back to Normal"));

        // Test ahead: nothing to do without ROM rules; the recipe's seconds; the counts.
        CHECK(ahead_note(s).contains("plays 1 s ahead"));
        CHECK(ahead_note(s).contains("lands about 0.33 s after"));
        CHECK(ahead_note(s).contains("no ROM rules, so there's nothing to test"));
        Rule rom_rule;
        rom_rule.range.target = Target::ROM;
        s.rules = { rom_rule };
        s.test_first_seconds = 5;
        CHECK(ahead_note(s).contains("plays 5 s ahead"));
        CHECK(ahead_note(s).contains("lands about 1.7 s after"));
        s.test_first_seconds = 1.5;
        CHECK(ahead_note(s).contains("lands about 0.5 s after"));
        s.test_first_seconds = 5;
        CHECK(ahead_note(s).contains("Nothing tested yet."));
        s.tested_first = 12;
        s.tested_rerolled = 2;
        s.tested_skipped = 1;
        CHECK(ahead_note(s).contains("So far: 12 tested, 2 picked again, 1 skipped."));
        CHECK(!ahead_note(s).contains("being tested now"));
        s.held_first = 1;
        CHECK(ahead_note(s).contains("1 change is being tested now."));
        s.held_first = 3;
        CHECK(ahead_note(s).contains("3 changes are being tested now."));
        CHECK(!ahead_note(s).contains("pause"));
        s.held_first = 0;

        // Rules that say for themselves.
        Rule never = rom_rule;
        never.test_first = false;
        s.rules = { rom_rule, never };
        CHECK(ahead_note(s).contains("1 of its 2 ROM rules are tested"));
        s.rules = { never };
        CHECK(ahead_note(s).contains("None of this recipe's ROM rules is tested."));
        Rule always = rom_rule;
        always.test_first = true;
        s.test_first_seconds = 0;
        s.rules = { rom_rule, always };
        CHECK(ahead_note(s).contains("1 of its 2 ROM rules are tested"));
        CHECK_FALSE(ahead_note(s).contains("turns it off"));
        s.rules = { rom_rule };
        s.test_first_seconds = 5;
        s.test_first_seconds = 0;
        CHECK(ahead_note(s).contains("This recipe turns it off."));

        // Undo at once: nothing to watch on a clean ROM without ROM rules; the recipe; the count.
        PanelStatus clean;
        CHECK(instant_note(clean).contains("isn't code"));
        CHECK(instant_note(clean).contains("costs a little speed"));
        CHECK(instant_note(clean).contains("The ROM isn't changed, so there's nothing to watch now."));
        clean.rom_changed = 3; // painted bytes count as changed
        CHECK(instant_note(clean).contains("Nothing put back yet."));
        clean.instant_reverts = 4;
        CHECK(instant_note(clean).contains("So far: 4 put back."));
        clean.instant_revert = false;
        CHECK(instant_note(clean).contains("This recipe turns it off."));

        // After a crash: every choice in a sentence, and the ROM bytes either way.
        CHECK(policy_note(PolicyKind::Reroll).contains("new random values"));
        CHECK(policy_note(PolicyKind::Skip).contains("without that rule's changes"));
        CHECK(policy_note(PolicyKind::Dampen).contains("halved"));
        CHECK(policy_note(PolicyKind::Disable).contains("turned off in the recipe"));
        CHECK(policy_note(PolicyKind::Escalate).contains("fifth turns it off"));
        for (auto p : { PolicyKind::Reroll, PolicyKind::Skip, PolicyKind::Dampen, PolicyKind::Disable,
                        PolicyKind::Escalate })
            CHECK(policy_note(p).contains("are put back either way"));
    }

    TEST_CASE("Safety: the notes sit under their switches, named plainly, and follow the status (#76)")
    {
        Fixture f;
        Rule rom_rule;
        rom_rule.range.target = Target::ROM;
        f.control.s.rules = { rom_rule };
        f.control.s.tested_first = 2;
        f.control.s.policy = PolicyKind::Disable;
        auto &page = *f.workshop.safetyPage();
        page.refresh(f.control.status());
        CHECK(child<QCheckBox>(page, "test_first")->text() == "Test ROM changes before they reach the game");
        CHECK(child<QCheckBox>(page, "instant_revert")->text() == "Undo a ROM change the moment it derails the game");
        CHECK(child<QLabel>(page, "test_first_note")->text().contains("So far: 2 tested."));
        CHECK(child<QCheckBox>(page, "test_first")->accessibleDescription() ==
              child<QLabel>(page, "test_first_note")->text());
        CHECK(child<QLabel>(page, "detect_note")->text() == guard_note(f.control.status()));
        CHECK(child<QLabel>(page, "instant_note")->text() == instant_note(f.control.status()));
        CHECK(child<QLabel>(page, "policy_note")->text() == policy_note(PolicyKind::Disable));
        CHECK(ui::audit(&page).isEmpty());
    }

    TEST_CASE("Sharing: the library, who's in it, conflicts, and remote control")
    {
        Fixture f;
        auto now = std::filesystem::file_time_type::clock::now();
        f.control.people = { { "erik", now - std::chrono::minutes(5), 4 }, { "mikael", now, 6 } };
        f.control.conflict_list = { "calls.erik.sync-conflict-20261102-201512-ABCDEFG.json" };
        auto &page = *f.workshop.sharingPage();
        page.refresh(f.control.status());
        auto players = child<QListWidget>(page, "players");
        REQUIRE(players->count() == 2);
        CHECK(players->item(0)->text() == "erik · last change 5 minutes ago");
        CHECK(players->item(1)->text().startsWith("mikael (you)"));
        CHECK_FALSE(child<QWidget>(page, "conflicts")->isHidden());
        bool changed = false;
        page.libraryChanged = [&] { changed = true; };
        page.askFolder = [](const QString &) { return QString("/tmp/shared"); };
        child<QPushButton>(page, "choose_library")->click();
        CHECK(f.control.calls.back() == "library /tmp/shared");
        CHECK(changed);
        // Off: only the switch and what it means; the address and the link come with it on.
        CHECK(child<QWidget>(page, "remote_details")->isHidden());
        child<QCheckBox>(page, "remote")->click();
        CHECK(f.control.calls.back() == "remote on");
        f.control.remote_state.enabled = true;
        page.refresh(f.control.status());
        CHECK_FALSE(child<QWidget>(page, "remote_details")->isHidden());
        auto address = child<QLineEdit>(page, "remote_address");
        address->setText("https://example.invalid");
        address->editingFinished();
        CHECK(f.control.calls.back() == "remote address https://example.invalid");
        f.control.conflict_list.clear();
        page.refresh(f.control.status());
    }

    TEST_CASE("nothing a screen reader would miss, on any page")
    {
        Fixture f;
        f.control.running(2);
        f.control.s.kept = { { KeptItem::Kind::Switch, 0x8000, "gravity off", "" } };
        f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "Gravity mess, 4 Nov 21.13", "Gravity mess",
                                    "mikael", "2026-11-04 21:13:05", "", 14.2, {} } };
        for (auto page : { WorkshopPage::Recipe, WorkshopPage::Functions, WorkshopPage::Memory, WorkshopPage::Rom,
                           WorkshopPage::Safety, WorkshopPage::Sharing, WorkshopPage::Moments,
                           WorkshopPage::Explored, WorkshopPage::Find, WorkshopPage::Triggers, WorkshopPage::Viewers, WorkshopPage::Cast })
        {
            f.workshop.showPage(page);
            f.workshop.refresh();
        }
        CHECK(ui::audit(&f.workshop).isEmpty());
        f.workshop.close();
    }

    TEST_CASE("no Refresh buttons: every page keeps itself fresh")
    {
        Fixture f;
        CHECK(f.workshop.findChildren<QPushButton *>("refresh").isEmpty());
    }

    TEST_CASE("closing it tells the dock which page it was on and how big it was, to open it so again")
    {
        Fixture f;
        std::optional<std::pair<WorkshopPage, QSize>> told;
        f.workshop.onClosed = [&](WorkshopPage page, QSize size) { told = { page, size }; };
        f.workshop.showPage(WorkshopPage::Safety);
        f.workshop.resize(1500, 850);
        f.workshop.close();
        REQUIRE(told);
        CHECK(told->first == WorkshopPage::Safety);
        CHECK(told->second == QSize(1500, 850));
    }

    TEST_CASE("Functions: shown again, it re-sorts busiest first and picks up new functions")
    {
        Fixture f;
        f.workshop.showPage(WorkshopPage::Functions);
        auto table = child<QTableWidget>(*f.workshop.functionsPage(), "functions");
        int before = table->rowCount();
        f.functions.add_busy(0xC000);
        f.workshop.showPage(WorkshopPage::Safety);
        f.workshop.showPage(WorkshopPage::Functions);
        REQUIRE(table->rowCount() == before + 1);
        CHECK(table->item(0, 0)->text().contains("C000")); // the busiest now is first
        f.workshop.close();
    }

    TEST_CASE("sidebar notes: a few words per page, only when there's something to say")
    {
        PanelStatus s;
        s.game_loaded = true;
        auto notes = sidebar_notes(s, 0, false);
        for (auto &n : notes)
            CHECK(n.text.isEmpty()); // a fresh game: nothing to say anywhere
        s.has_recipe = true;
        s.rules.resize(3);
        s.functions_off = 2;
        s.patched = 40;
        s.rom_changed = 14;
        s.crashes = 1;
        notes = sidebar_notes(s, 2, false);
        CHECK(notes[size_t(WorkshopPage::Recipe)].text == "3 rules");
        CHECK(notes[size_t(WorkshopPage::Functions)].text == "2 off");
        CHECK(notes[size_t(WorkshopPage::Memory)].text == "40 painted");
        CHECK(notes[size_t(WorkshopPage::Rom)].text == "14 changed");
        CHECK(notes[size_t(WorkshopPage::Safety)].text == "1 crash");
        CHECK(notes[size_t(WorkshopPage::Safety)].warning);
        CHECK_FALSE(notes[size_t(WorkshopPage::Rom)].warning);
        CHECK(notes[size_t(WorkshopPage::Sharing)].text == "2 here");
        s.rules.resize(1);
        s.edited = true;
        s.recipe_path = "/tmp/library/recipes/x.json";
        s.crashes = 0;
        s.detection_enabled = false;
        notes = sidebar_notes(s, 0, true);
        CHECK(notes[size_t(WorkshopPage::Recipe)].text == "1 rule · unsaved");
        CHECK(notes[size_t(WorkshopPage::Safety)].text == "guard off");
        CHECK(notes[size_t(WorkshopPage::Safety)].warning);
        CHECK(notes[size_t(WorkshopPage::Sharing)].text == "remote on");
    }

    TEST_CASE("the sidebar shows the notes, and they follow the session whichever page is open")
    {
        Fixture f;
        f.control.running(3);
        f.control.s.functions_off = 2;
        f.workshop.showPage(WorkshopPage::Memory);
        f.workshop.refresh();
        auto sidebar = child<QListWidget>(f.workshop, "workshop_pages");
        CHECK(sidebar->item(int(WorkshopPage::Functions))->data(Workshop::NoteRole).toString() == "2 off");
        CHECK(sidebar->item(int(WorkshopPage::Recipe))->data(Workshop::NoteRole).toString() == "3 rules");
        CHECK(sidebar->item(int(WorkshopPage::Functions))->text() == "Functions"); // the name stays as it was
        CHECK(sidebar->item(int(WorkshopPage::Functions))->data(Qt::AccessibleTextRole).toString().contains("2 off"));
        f.control.s.functions_off = 0;
        f.workshop.refresh();
        CHECK(sidebar->item(int(WorkshopPage::Functions))->data(Workshop::NoteRole).toString().isEmpty());
        // Wide enough for a name and its longest note.
        auto fm = sidebar->fontMetrics();
        CHECK(sidebar->width() >= fm.horizontalAdvance("Functions") + fm.horizontalAdvance("1,234 off") + 18);
        f.workshop.close();
    }

    TEST_CASE("a wide window: text pages keep a readable width, Functions and Memory fill it")
    {
        Fixture f;
        f.control.running(3);
        f.workshop.resize(1600, 800);
        f.workshop.show();
        for (auto page : { WorkshopPage::Recipe, WorkshopPage::Rom, WorkshopPage::Safety, WorkshopPage::Sharing })
        {
            f.workshop.showPage(page);
            f.workshop.refresh();
            QApplication::processEvents();
            auto content = f.workshop.page() == WorkshopPage::Recipe ? static_cast<QWidget *>(f.workshop.recipePage())
                           : page == WorkshopPage::Rom              ? static_cast<QWidget *>(f.workshop.romPage())
                           : page == WorkshopPage::Safety           ? static_cast<QWidget *>(f.workshop.safetyPage())
                                                                    : static_cast<QWidget *>(f.workshop.sharingPage());
            INFO("page " << int(page));
            CHECK(content->width() <= Workshop::readableWidth(content));
            CHECK(content->width() < 1100);
        }
        f.workshop.showPage(WorkshopPage::Memory);
        QApplication::processEvents();
        CHECK(f.workshop.memoryPage()->width() > 1200);
        f.workshop.close();
    }

    TEST_CASE("always a recipe (#74): the Workshop names the one it changes, on every page, and its state")
    {
        Fixture f; // a blank Untitled
        f.workshop.show();
        f.workshop.refresh();
        auto name = child<QLabel>(f.workshop, "workshop_recipe");
        auto state = child<QLabel>(f.workshop, "workshop_recipe_state");
        CHECK(name->text() == "Untitled");
        CHECK(state->text() == "Empty · not saved");
        CHECK(f.workshop.windowTitle() == "Untitled[*] — Corruption Workshop");
        CHECK_FALSE(f.workshop.isWindowModified()); // nothing in it to lose
        CHECK(child<QLabel>(*f.workshop.recipePage(), "recipe_notes")->text().contains("lands in this recipe"));
        CHECK(child<QPushButton>(*f.workshop.recipePage(), "add_rule")->isEnabled()); // no "make a recipe first"
        CHECK_FALSE(child<QPushButton>(*f.workshop.recipePage(), "save")->isEnabled()); // nothing in it to keep
        CHECK(sidebar_notes(f.control.status(), 0, false)[0].text.isEmpty()); // not "0 rules"

        f.workshop.showPage(WorkshopPage::Functions); // the header stays whatever the page
        f.control.s.blank = false; // a function turned off
        f.control.s.edited = true;
        f.workshop.refresh();
        CHECK(name->text() == "Untitled");
        CHECK(state->text() == "Not saved");
        CHECK(f.workshop.isWindowModified());
        CHECK(sidebar_notes(f.control.status(), 0, false)[0].text == "0 rules · unsaved");

        f.control.running(1); // a saved recipe of the library
        f.control.s.edited = true;
        f.workshop.refresh();
        CHECK(name->text() == "Gravity mess");
        CHECK(state->text() == "Changed since saved");
        CHECK(f.workshop.windowTitle() == "Gravity mess[*] — Corruption Workshop");
        f.control.s.edited = false;
        CHECK(recipe_state(f.control.status()) == "Saved");
        f.control.s.recipe_path.clear(); // a starter
        CHECK(recipe_state(f.control.status()) == "Starter · not yours yet");
        f.control.s.game_loaded = false;
        CHECK(recipe_state(f.control.status()) == "No game loaded");
    }

    TEST_CASE("each page says what of it is saved in the recipe (#74)")
    {
        Fixture f;
        CHECK(child<QLabel>(*f.workshop.findChild<QWidget *>("rom_page"), "rom_scope")->text().contains("saved in the recipe"));
        CHECK(child<QLabel>(*f.workshop.findChild<QWidget *>("safety_page"), "safety_scope")->text().contains("not saved in a recipe"));
        auto labels = f.workshop.findChildren<QLabel *>();
        CHECK(std::any_of(labels.begin(), labels.end(),
                          [](QLabel *l) { return l->text().contains("names are shared with everyone"); }));
        CHECK(std::any_of(labels.begin(), labels.end(),
                          [](QLabel *l) { return l->text().contains("Nothing on this page is part of a recipe"); }));
    }

    TEST_CASE("an Untitled recipe with something in it asks before New; a blank one doesn't; Save asks its name (#74)")
    {
        Fixture f;
        auto &page = *f.workshop.recipePage();
        page.refresh(f.control.status());
        int asked = 0;
        f.actions.askUnsaved = [&](const QString &, const QString &) {
            asked++;
            return RecipeActions::Unsaved::Cancel;
        };
        f.control.s.edited = true; // a re-roll alone: still blank
        child<QPushButton>(page, "new_recipe")->click();
        CHECK(asked == 0);
        CHECK(f.control.calls.back() == "new ");

        f.control.s.blank = false; // paint, no rules
        size_t before = f.control.calls.size();
        child<QPushButton>(page, "new_recipe")->click();
        CHECK(asked == 1);
        CHECK(f.control.calls.size() == before); // cancelled

        QString offered;
        f.actions.askText = [&](const QString &, const QString &, const QString &text) -> std::optional<QString> {
            offered = text;
            return QString("Floaty");
        };
        page.refresh(f.control.status());
        child<QPushButton>(page, "save")->click();
        CHECK(offered == "My recipe"); // not "Untitled"
        CHECK(f.control.calls.back() == "save as Floaty");
    }

    TEST_CASE("New Recipe with unsaved changes: Save, Don't Save, or Cancel and nothing happens")
    {
        Fixture f;
        f.control.running(1);
        f.control.s.engine.recipe_name = "Testing1";
        f.control.s.edited = true;
        auto &page = *f.workshop.recipePage();
        page.refresh(f.control.status());
        auto new_button = child<QPushButton>(page, "new_recipe");
        CHECK(new_button->text() == "New Recipe"); // no dialog of its own any more (#74)
        QString asked;
        int named = 0;
        f.actions.askText = [&](const QString &, const QString &, const QString &) -> std::optional<QString> {
            named++;
            return QString("Fresh");
        };
        f.actions.askUnsaved = [&](const QString &, const QString &name) {
            asked = name;
            return RecipeActions::Unsaved::Cancel;
        };
        size_t before = f.control.calls.size();
        new_button->click();
        CHECK(asked == "Testing1");
        CHECK(named == 0); // never asked for a name (#74)
        CHECK(f.control.calls.size() == before);

        f.actions.askUnsaved = [](const QString &, const QString &) { return RecipeActions::Unsaved::Discard; };
        new_button->click();
        CHECK(f.control.calls.back() == "new ");
        CHECK(std::find(f.control.calls.begin() + long(before), f.control.calls.end(), "save") == f.control.calls.end());

        f.control.s.edited = true;
        f.actions.askUnsaved = [&](const QString &, const QString &) {
            return RecipeActions::Unsaved::Save;
        };
        before = f.control.calls.size();
        new_button->click();
        REQUIRE(f.control.calls.size() >= before + 2);
        CHECK(f.control.calls[before] == "save"); // kept first, then the new one
        CHECK(f.control.calls.back() == "new ");
    }
}


TEST_CASE("the Workshop can be made narrow: no page needs more than about 900 px")
{
    Fixture f;
    f.control.running(3);
    f.workshop.show();
    for (auto page : { WorkshopPage::Recipe, WorkshopPage::Functions, WorkshopPage::Memory, WorkshopPage::Rom,
                       WorkshopPage::Safety, WorkshopPage::Sharing, WorkshopPage::Moments,
                           WorkshopPage::Explored, WorkshopPage::Find, WorkshopPage::Triggers, WorkshopPage::Viewers, WorkshopPage::Cast })
    {
        f.workshop.showPage(page);
        QApplication::processEvents();
        INFO("page " << int(page));
        CHECK(f.workshop.minimumSizeHint().width() <= 900); // was 1,107 (Memory's toolbar and list)
        CHECK(f.workshop.minimumSizeHint().height() <= 520);
        // At its smallest, nothing is cut off at the right: every page gets what it needs.
        f.workshop.resize(f.workshop.minimumSizeHint());
        QApplication::processEvents();
        for (QWidget *content : { static_cast<QWidget *>(f.workshop.recipePage()), static_cast<QWidget *>(f.workshop.functionsPage()),
                                  static_cast<QWidget *>(f.workshop.memoryPage()), static_cast<QWidget *>(f.workshop.romPage()),
                                  static_cast<QWidget *>(f.workshop.safetyPage()), static_cast<QWidget *>(f.workshop.sharingPage()),
                                  static_cast<QWidget *>(f.workshop.momentsPage()), static_cast<QWidget *>(f.workshop.exploredPage()) })
            if (content->isVisible())
                CHECK(content->width() >= content->minimumSizeHint().width());
    }
    f.workshop.close();
}

TEST_CASE("Moments (#47): the kept moments, newest first; play, rename, delete; an empty list says what to do")
{
    Fixture f;
    f.control.running(2);
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    auto table = child<QTableWidget>(page, "moments");
    auto empty = child<QLabel>(page, "moments_empty");
    CHECK(!table->isVisibleTo(&page));
    CHECK(empty->isVisibleTo(&page));
    CHECK(empty->text().contains("Keep This Moment"));
    CHECK(!child<QPushButton>(page, "play_moment")->isVisibleTo(&page));
    f.shot("workshop-moments-empty");

    f.control.moment_list = {
        { "/tmp/library/POCKY/moments/the-hud-eats-max.s9xmoment", "The HUD eats Max", "Gravity mess", "erik",
          "2026-11-04 21:20:00", "", 18.6, {} },
        { "/tmp/library/POCKY/moments/gravity-mess-4-nov-21-13.s9xmoment", "Gravity mess, 4 Nov 21.13", "Gravity mess",
          "mikael", "2026-11-04 21:13:05", "the crash guard rolled back", 4.6, {} },
    };
    f.control.s.keeps = 1; // a Keep reads the list again
    f.workshop.refresh();
    REQUIRE(table->isVisibleTo(&page));
    CHECK(!empty->isVisibleTo(&page));
    REQUIRE(table->rowCount() == 2);
    CHECK(table->item(0, 0)->text() == "The HUD eats Max");
    CHECK(table->item(0, 1)->text() == "18.6 s");
    CHECK(table->item(1, 2)->text() == "mikael · 2026-11-04 21:13");
    CHECK(table->currentRow() == 0); // the newest is picked
    auto details = child<QLabel>(page, "moment_details");
    CHECK(details->text() == "From the recipe Gravity mess, kept by erik.");
    table->selectRow(1);
    CHECK(details->text().contains("It starts where the crash guard rolled back"));
    f.shot("workshop-moments");

    child<QPushButton>(page, "play_moment")->click();
    CHECK(f.control.calls.back() == "play gravity-mess-4-nov-21-13.s9xmoment");
    CHECK(child<QWidget>(page, "moments_message")->isVisibleTo(&page));

    // Rename: the name cell is edited in place.
    table->selectRow(0);
    child<QPushButton>(page, "rename_moment")->click();
    table->item(0, 0)->setText("Max walks on the ceiling");
    CHECK(f.control.calls.back() == "rename the-hud-eats-max.s9xmoment to Max walks on the ceiling");
    CHECK(table->item(0, 0)->text() == "Max walks on the ceiling");

    // Each moment has its own bin (UX-5); it needn't be the picked one.
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); // the bins from before the rename
    CHECK(page.findChild<QPushButton *>("delete_moment") == nullptr);
    table->selectRow(1);
    page.confirm = [](const QString &, const QString &) { return false; };
    child<QPushButton>(page, "delete_moment_0")->click();
    QApplication::processEvents();
    CHECK(f.control.calls.back().rfind("rename", 0) == 0); // asked, and no
    page.confirm = [](const QString &, const QString &) { return true; };
    child<QPushButton>(page, "delete_moment_0")->click();
    QApplication::processEvents();
    CHECK(f.control.calls.back() == "delete Max walks on the ceiling.s9xmoment");
    CHECK(table->rowCount() == 1);
    CHECK(ui::audit(&page).isEmpty());

    // While one plays, the sidebar says so.
    f.control.s.moment_playing = true;
    CHECK(sidebar_notes(f.control.status(), 0, false)[size_t(WorkshopPage::Moments)].text == "playing");
    f.workshop.close();
}

TEST_CASE("Explored (#46): an exploration's candidates, best first, with their pictures; play, keep, delete; the explorer running")
{
    Fixture f;
    f.control.running(2);
    f.workshop.showPage(WorkshopPage::Explored);
    f.workshop.refresh();
    auto &page = *f.workshop.exploredPage();
    auto empty = child<QLabel>(page, "explored_empty");
    CHECK(empty->isVisibleTo(&page));
    CHECK(empty->text().contains("Explore"));
    CHECK(!child<QTableWidget>(page, "candidates")->isVisibleTo(&page));
    f.shot("workshop-explored-empty");

    // An exploration on disk: candidates.json's contents, a strip, a gallery.
    QTemporaryDir tmp;
    std::filesystem::path dir = tmp.path().toStdString() + "/The HUD eats Max 05 Nov 21.13";
    std::filesystem::create_directories(dir);
    Exploration e;
    e.name = "The HUD eats Max 05 Nov 21.13";
    e.moment = "The HUD eats Max";
    e.made_by = "mikael";
    e.made_at = "2026-11-05 21:13:00";
    e.window = 1200;
    e.variants = 1800;
    e.alive = 1650;
    e.visible = 310;
    e.finished = true;
    for (uint32_t i = 0; i < 3; i++)
    {
        Candidate c;
        c.rank = i + 1;
        c.id = 40 + i;
        c.family = i == 0 ? Family::Kill : Family::Code;
        c.what = i == 0 ? "rom: turn busy functions off x1, once at frame 121" : "rom: flip branches x1, every 60 frames";
        c.recipe.name = "Explored " + std::string(family_name(c.family)) + " " + std::to_string(c.id + 1);
        c.score.score = 1.5 - 0.3 * i;
        c.score.different = 0.8;
        c.score.detail = 0.9;
        c.score.motion = 1.0;
        c.score.new_code = 300;
        c.moment_file = std::to_string(c.id + 1) + " " + family_name(c.family) + ".s9xmoment";
        c.strip_file = std::to_string(c.id + 1) + " " + family_name(c.family) + ".png";
        c.exact = true;
        QImage strip(1556, 224, QImage::Format_RGB32);
        strip.fill(QColor(40 + 60 * int(i), 120, 200));
        strip.save(QString::fromStdString((dir / c.strip_file).string()));
        e.candidates.push_back(c);
    }
    std::ofstream(dir / "gallery.html") << "<html></html>";
    // Every try (#80): 40 kill and code tries, the candidates among them.
    for (uint32_t i = 0; i < 45; i++)
        e.tried.push_back({ i % 2 ? Family::Code : Family::Kill,
                            i % 5 == 0 ? Tried::Stopped : i % 3 == 0 ? Tried::Visible : Tried::Unchanged,
                            i % 3 == 0 && i % 5 ? float(0.2 + i * 0.03) : 0.f });
    f.control.exploration_list = { { dir, e } };
    page.reload();
    auto table = child<QTableWidget>(page, "candidates");
    REQUIRE(table->isVisibleTo(&page));
    CHECK(!empty->isVisibleTo(&page));
    REQUIRE(table->rowCount() == 3);
    CHECK(table->item(0, 0)->text() == "1");
    CHECK(table->item(0, 1)->text() == "kill");
    CHECK(table->item(1, 3)->text() == "1.20");
    CHECK(table->item(0, 3)->toolTip().contains("300 bytes of code"));
    CHECK(child<QLabel>(page, "exploration_summary")->text().contains("1,800 variants"));
    CHECK(table->currentRow() == 0); // the best is picked
    auto strip = child<QLabel>(page, "candidate_strip");
    CHECK(strip->isVisibleTo(&page));
    CHECK(!strip->pixmap().isNull());
    f.workshop.resize(1000, 720);
    for (int i = 0; i < 5; i++) // the list fits itself to its new width, then the page around it
        QApplication::processEvents();
    CHECK(strip->y() - table->geometry().bottom() < 40); // right under the list: the room to spare is at the end
    CHECK(child<QLabel>(page, "candidate_details")->text().contains("plays back exactly"));
    CHECK(child<QPushButton>(page, "open_gallery")->isEnabled());
    // What it did (#80).
    auto charts = static_cast<ExploreCharts *>(page.findChild<QWidget *>("explore_charts"));
    REQUIRE(charts);
    CHECK(charts->isVisibleTo(&page));
    CHECK(charts->stats().detailed);
    CHECK(charts->stats().kinds.size() == 2);
    CHECK(charts->heightForWidth(600) > 300);
    charts->resize(600, charts->heightForWidth(600));
    CHECK(charts->tipAt(QPoint(4, 22 + 20 + 8)).contains("tries"));    // the first kind's row
    CHECK(charts->tipAt(QPoint(4, 22 + 20 + 8)).contains("kept"));
    CHECK(charts->tipAt(QPoint(599, 5)).isEmpty());                   // the title: nothing
    if (auto shots = qgetenv("CORRUPT_SHOTS_DIR"); !shots.isEmpty())
        charts->grab().save(QString::fromLocal8Bit(shots) + "/explore-charts.png");
    f.shot("workshop-explored");

    table->selectRow(1);
    child<QPushButton>(page, "play_candidate")->click();
    CHECK(f.control.calls.back() == "play 42 code.s9xmoment");
    child<QPushButton>(page, "keep_candidate")->click();
    CHECK(f.control.calls.back() == "keep explored The HUD eats Max 05 Nov 21.13 42 code.s9xmoment from The HUD eats Max");
    CHECK(child<QWidget>(page, "explored_message")->isVisibleTo(&page));

    page.confirm = [](const QString &, const QString &) { return false; };
    child<QPushButton>(page, "delete_exploration")->click();
    CHECK(f.control.calls.back().rfind("keep explored", 0) == 0); // asked, and no
    page.confirm = [](const QString &, const QString &) { return true; };
    child<QPushButton>(page, "delete_exploration")->click();
    CHECK(f.control.calls.back() == "delete exploration The HUD eats Max 05 Nov 21.13");
    CHECK(empty->isVisibleTo(&page));
    CHECK(ui::audit(&page).isEmpty());

    // The explorer running: a stand-in that prints what snes9x-explore prints.
    auto script = tmp.path() + "/fake-explore.sh";
    {
        QFile out(script);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("#!/bin/sh\necho \"folder /tmp/x\"\necho \"progress 120 101 14 1.31\"\nsleep 2\necho \"done     120 variants\"\n");
    }
    QFile::setPermissions(script, QFile::permissions(script) | QFileDevice::ExeOwner);
    auto &runner = *f.workshop.exploreRunner();
    runner.setTool(script);
    CHECK(runner.start("/tmp/pocky.sfc", "/tmp/m.s9xmoment", "The HUD eats Max", "/tmp/library", "mikael", 60).isEmpty());
    CHECK(!runner.start("/tmp/pocky.sfc", "/tmp/m.s9xmoment", "again", "/tmp/library", "mikael", 60).isEmpty()); // one at a time
    QElapsedTimer t;
    t.start();
    while (runner.state().tried == 0 && t.elapsed() < 3000)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    CHECK(runner.state().tried == 120);
    CHECK(runner.state().visible == 14);
    CHECK(runner.state().folder == "/tmp/x");
    f.workshop.refresh();
    auto running = child<QLabel>(page, "explore_running_text");
    CHECK(running->isVisibleTo(&page));
    CHECK(running->text().contains("120 tried"));
    CHECK(child<QPushButton>(page, "explore_stop")->isVisibleTo(&page));
    CHECK(sidebar_notes(f.control.status(), 0, false)[size_t(WorkshopPage::Explored)].text.isEmpty()); // the Workshop adds it
    auto sidebar = child<QListWidget>(f.workshop, "workshop_pages");
    CHECK(sidebar->item(int(WorkshopPage::Explored))->data(Workshop::NoteRole).toString() == "exploring");
    f.shot("workshop-explored-running");
    while (runner.state().running && t.elapsed() < 6000)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    CHECK(!runner.state().running);
    CHECK(runner.state().done == "120 variants");
    f.workshop.close();
}

TEST_CASE("Explored (#82): measured against normal play, each candidate says why it was kept; normal play first")
{
    Fixture f;
    f.control.running(2);
    f.workshop.showPage(WorkshopPage::Explored);
    f.workshop.refresh();
    auto &page = *f.workshop.exploredPage();
    QTemporaryDir tmp;
    std::filesystem::path dir = tmp.path().toStdString() + "/Temple 06 Nov 14.02";
    std::filesystem::create_directories(dir);
    Exploration e;
    e.name = "Temple 06 Nov 14.02";
    e.moment = "Temple";
    e.made_by = "mikael";
    e.window = 1200;
    e.variants = 600;
    e.alive = 540;
    e.visible = 200;
    e.finished = true;
    e.normal = { 37, 0.62, 1, 0, 12 };
    Candidate a, b;
    a.rank = 1, b.rank = 2;
    a.id = 3, b.id = 9;
    a.family = Family::Swap, b.family = Family::Ram;
    a.what = "rom: swap pointers x1, once at frame 200";
    b.what = "wram $1200-$12FF: add -3..3 x2, every 10 frames";
    a.recipe.name = "Explored swap 4", b.recipe.name = "Explored ram 10";
    a.score.score = 0.2, a.score.different = 0.3, a.score.new_code = 500;
    a.measured.new_functions = 4;
    a.measured.silenced = 2;
    a.verdict = { 0.2 / 0.62, uint8_t(acts::NewFunctions | acts::Silenced | acts::NewCode), 3.32, true };
    b.score.score = 1.24, b.score.different = 0.4;
    b.verdict = { 2.0, 0, 2.0, true };
    e.candidates = { a, b };
    for (uint32_t i = 0; i < 30; i++)
        e.tried.push_back({ i % 2 ? Family::Swap : Family::Ram, i % 4 ? Tried::Visible : Tried::Stopped,
                            float(0.05 * i), i == 3 ? 3.32f : i == 9 ? 2.0f : float(0.03 * i) });
    f.control.exploration_list = { { dir, e } };
    page.reload();
    auto table = child<QTableWidget>(page, "candidates");
    REQUIRE(table->rowCount() == 2);
    CHECK(table->horizontalHeaderItem(3)->text() == "Find");
    CHECK(table->item(0, 3)->text() == "3.32");
    CHECK(table->item(0, 3)->toolTip().contains("4 functions normal play never calls"));
    CHECK(table->item(0, 3)->toolTip().contains("Score 0.20"));
    CHECK(child<QLabel>(page, "exploration_summary")->text().contains("Normal play: 37 runs"));
    CHECK(child<QLabel>(page, "candidate_details")->text().contains("Acts different"));
    table->selectRow(1);
    CHECK(child<QLabel>(page, "candidate_details")->text().contains("Looks different beyond normal play: score 1.24"));
    auto charts = static_cast<ExploreCharts *>(page.findChild<QWidget *>("explore_charts"));
    REQUIRE(charts);
    CHECK(charts->stats().by_find);
    CHECK(charts->stats().keep_line == doctest::Approx(0.62));
    CHECK(charts->stats().finds.size() == 2);
    if (auto shots = qgetenv("CORRUPT_SHOTS_DIR"); !shots.isEmpty())
        charts->grab().save(QString::fromLocal8Bit(shots) + "/explore-charts-normal.png");
    f.shot("workshop-explored-normal");
    CHECK(ui::audit(&page).isEmpty());

    // While it measures normal play, the running line says so.
    auto script = tmp.path() + "/fake-explore.sh";
    {
        QFile out(script);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("#!/bin/sh\necho \"normal 12 37\"\nsleep 2\necho \"normal best 0.620 1 0 12\"\necho \"folder /tmp/x\"\n"
                  "echo \"progress 10 9 3 1.50\"\necho \"placebo 40 1 kept\"\nsleep 2\necho \"done     10 variants\"\n");
    }
    QFile::setPermissions(script, QFile::permissions(script) | QFileDevice::ExeOwner);
    auto &runner = *f.workshop.exploreRunner();
    runner.setTool(script);
    REQUIRE(runner.start("/tmp/pocky.sfc", "/tmp/m.s9xmoment", "Temple", "/tmp/library", "mikael", 60).isEmpty());
    QElapsedTimer t;
    t.start();
    while (runner.state().normal_done == 0 && t.elapsed() < 3000)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    CHECK(runner.state().normal_done == 12);
    CHECK(runner.state().normal_of == 37);
    f.workshop.refresh();
    auto running = child<QLabel>(page, "explore_running_text");
    CHECK(running->text().contains("without corruption"));
    CHECK(running->text().contains("12 of 37"));
    // Two lines, two writes: on a busy machine the second can come a moment later.
    while ((runner.state().tried == 0 || runner.state().placebos == 0) && t.elapsed() < 6000)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    f.workshop.refresh();
    CHECK(runner.state().normal_done == 37);
    CHECK(running->text().contains("10 tried"));
    CHECK(runner.state().placebos == 40); // #84
    CHECK(running->text().contains("1 of 40 runs without corruption would have been kept"));
    CHECK(runner.state().done.isEmpty()); // not taken for an error
    while (runner.state().running && t.elapsed() < 9000)
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    CHECK(runner.state().done == "10 variants");
    f.workshop.close();
}

TEST_CASE("Explored (#123): More Like This explores from a candidate on, and shows what it finds")
{
    Fixture f;
    f.control.running(2);
    f.control.s.rom_file = "/tmp/pocky.sfc";
    QTemporaryDir tmp;
    std::filesystem::path root = tmp.path().toStdString(), dir = root / "Temple", grown = root / "More like kill 41";
    std::filesystem::create_directories(dir);
    std::filesystem::create_directories(grown);
    Exploration e;
    e.name = e.moment = "Temple";
    e.finished = true;
    Candidate c;
    c.rank = 1;
    c.id = 40;
    c.family = Family::Kill;
    c.recipe.name = "Explored kill 41";
    c.moment_file = "41 kill.s9xmoment";
    e.candidates = { c };
    f.control.exploration_list = { { dir, e } };
    auto tool = tmp.path() + "/fake-explore.sh";
    {
        QFile out(tool);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write(("#!/bin/sh\nprintf '%s\\n' \"$@\" > '" + tmp.path() + "/args'\necho 'folder   " + QString::fromStdString(grown.string()) + "'\nsleep 2\n").toUtf8());
    }
    QFile::setPermissions(tool, QFile::permissions(tool) | QFileDevice::ExeOwner);
    f.workshop.exploreRunner()->setTool(tool);
    f.workshop.showPage(WorkshopPage::Explored);
    f.workshop.refresh();
    auto &page = *f.workshop.exploredPage();
    page.reload();
    auto more = child<QPushButton>(page, "grow_candidate");
    CHECK(more->isEnabled());
    CHECK(ui::audit(&page).isEmpty());
    auto pick = [&] {
        QTimer::singleShot(0, &page, [] {
            auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            REQUIRE(menu);
            CHECK(menu->actions().size() == 3);
            menu->actions()[0]->trigger();
            menu->close();
        });
        more->click();
        QElapsedTimer t;
        t.start();
        while (f.workshop.exploreRunner()->state().folder.isEmpty() && t.elapsed() < 5000)
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        QFile in(tmp.path() + "/args");
        REQUIRE(in.open(QIODevice::ReadOnly));
        return QString::fromUtf8(in.readAll()).split('\n');
    };
    auto args = pick();
    CHECK(args[0] == "/tmp/pocky.sfc");
    CHECK(args[1].endsWith("/Temple/41 kill.s9xmoment"));
    CHECK(args[args.indexOf("--grow") + 1].endsWith("/Temple/41 kill.json"));
    CHECK(args[args.indexOf("--minutes") + 1] == "3");
    CHECK(f.workshop.exploreRunner()->state().moment == "More like kill 41");
    f.workshop.refresh();
    CHECK_FALSE(more->isEnabled()); // one exploration at a time

    // Its exploration has a folder now, and is the one shown.
    Exploration g;
    g.name = g.moment = "More like kill 41";
    g.like = "kill 41";
    g.normal = { 37, 0.62, 1, 0, 12 };
    f.control.exploration_list = { { dir, e }, { grown, g } };
    page.reload();
    CHECK(child<QComboBox>(page, "explorations")->currentText().contains("More like kill 41"));
    auto text = child<QLabel>(page, "exploration_summary")->text();
    CHECK(text.contains("Grown from kill 41, which counts as normal play here"));
    CHECK(text.contains("37 runs of it, most with"));
    f.workshop.exploreRunner()->stop();
    QElapsedTimer t;
    t.start();
    while (f.workshop.exploreRunner()->state().running && t.elapsed() < 5000)
        QApplication::processEvents(QEventLoop::AllEvents, 20);

    f.workshop.close();
}

TEST_CASE("Explored (#83): Good Find / Not a Find rate the selected candidate, and pressing again takes it back")
{
    Fixture f;
    f.control.running(2);
    f.workshop.showPage(WorkshopPage::Explored);
    f.workshop.refresh();
    auto &page = *f.workshop.exploredPage();
    std::filesystem::path dir = "/tmp/library/POCKY/explored/Temple 07 Nov 10.00";
    Exploration e;
    e.name = "Temple 07 Nov 10.00";
    e.moment = "Temple";
    e.made_by = "mikael";
    e.window = 1200;
    e.variants = 600;
    e.finished = true;
    e.normal = { 37, 0.62, 1, 0, 12 };
    Candidate a, b;
    a.rank = 1, b.rank = 2;
    a.id = 3, b.id = 9;
    a.family = Family::Swap, b.family = Family::Ram;
    a.what = "rom: swap pointers x1, once at frame 200";
    b.what = "wram $1200-$12FF: add -3..3 x2, every 10 frames";
    a.recipe.name = "Explored swap 4", b.recipe.name = "Explored ram 10";
    a.score.score = 1.5, b.score.score = 1.24;
    a.verdict = { 2.4, 0, 2.4, true };
    b.verdict = { 2.0, 0, 2.0, true };
    e.candidates = { a, b };
    Library::ExplorationEntry entry{ dir, e, {} };
    set_rating(entry.ratings["erbl"], b, false, "t"); // Erik already said no to #2
    f.control.exploration_list = { entry };
    page.reload();
    auto table = child<QTableWidget>(page, "candidates");
    REQUIRE(table->rowCount() == 2);
    CHECK(table->horizontalHeaderItem(4)->text() == "Rated");
    auto good = child<QPushButton>(page, "rate_good");
    auto bad = child<QPushButton>(page, "rate_not");
    CHECK(good->isVisible());
    CHECK(good->text() == "Good Find");
    CHECK(table->item(0, 4)->icon().isNull());
    CHECK(table->item(0, 4)->toolTip().contains("Not rated yet"));

    good->click();
    CHECK(f.control.calls.back() == "rate Temple 07 Nov 10.00 3 good");
    CHECK(good->text() == "Rated Good Find");
    CHECK(bad->text() == "Not a Find");
    CHECK(!table->item(0, 4)->icon().isNull());
    CHECK(table->item(0, 4)->toolTip() == "You: good find.");
    CHECK(child<QLabel>(page, "candidate_details")->text().contains("0.62. You: good find."));
    bad->click(); // changed its mind
    CHECK(f.control.calls.back() == "rate Temple 07 Nov 10.00 3 not");
    CHECK(good->text() == "Good Find");
    CHECK(bad->text() == "Rated Not a Find");
    bad->click(); // and took it back
    CHECK(f.control.calls.back() == "rate Temple 07 Nov 10.00 3 none");
    CHECK(bad->text() == "Not a Find");
    CHECK(table->item(0, 4)->icon().isNull());

    // Someone else's rating shows in the tooltip and the details; yours goes first.
    table->selectRow(1);
    CHECK(table->item(1, 4)->toolTip() == "erbl: not a find.");
    CHECK(good->text() == "Good Find");
    good->click();
    CHECK(table->item(1, 4)->toolTip() == "You: good find. erbl: not a find.");
    CHECK(child<QLabel>(page, "candidate_details")->text().contains("You: good find. erbl: not a find."));
    // Reading the library again keeps it (the fake keeps ratings as the library would).
    page.reload();
    table->selectRow(1);
    CHECK(good->text() == "Rated Good Find");
    f.shot("workshop-explored-rated");
    CHECK(ui::audit(&page).isEmpty());
    f.workshop.close();
}

TEST_CASE("Moments: Explore starts the explorer on the picked moment (#45)")
{
    Fixture f;
    f.control.running(2);
    f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "The HUD eats Max", "", "mikael",
                                "2026-11-04 21:13:05", "", 14.2, {} } };
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    auto explore = child<QPushButton>(page, "explore_moment");
    CHECK(explore->isVisibleTo(&page));
    CHECK(explore->isEnabled());
    CHECK(explore->toolTip().contains("4,000 tries an hour"));
    f.workshop.close();
}

TEST_CASE("Moments: Keep as Recipe keeps the picked one as a recipe that does it again (#124)")
{
    Fixture f;
    f.control.running(2);
    f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "a", "", "mikael", "2026-11-04 21:13:05", "", 14.2, {} },
                              { "/tmp/library/POCKY/moments/b.s9xmoment", "b", "", "mikael", "2026-11-04 21:12:05", "", 14.2, {} } };
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    child<QTableWidget>(page, "moments")->selectRow(1);
    child<QPushButton>(page, "keep_moment_recipe")->click();
    CHECK(f.control.calls.back() == "keep moment b.s9xmoment");
    auto message = static_cast<ui::StatusLine *>(child<QWidget>(page, "moments_message"));
    CHECK(message->text().contains("\u201ckept\u201d"));
    CHECK(ui::audit(&page).isEmpty());
}

TEST_CASE("Moments: pictures of each, the picked one first, made once (#122)")
{
    QTemporaryDir tmp;
    Fixture f;
    f.control.running(2);
    std::filesystem::path dir(tmp.path().toStdString());
    auto moment = [&](const char *name) {
        QFile file(tmp.path() + "/" + name + ".s9xmoment");
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write(name);
        file.close();
        return MomentInfo{ dir / (std::string(name) + ".s9xmoment"), name, "", "mikael", "2026-12-31 21:13:05", "", 14.2, {} };
    };
    f.control.moment_list = { moment("a"), moment("broken"), moment("ccc") };
    f.control.s.rom_file = "/tmp/pocky.sfc";
    // The strip the tool "makes": blue pictures, the fifth half green, and a red one at the end.
    QImage six(6 * 256 + 5 * 4, 224, QImage::Format_RGB32);
    six.fill(Qt::blue);
    for (int y = 0; y < six.height(); y++)
        for (int x = six.width() - 256; x < six.width(); x++)
            six.setPixelColor(x, y, Qt::red);
    for (int y = 0; y < six.height(); y++) // the fifth has something in it, the sixth is one colour
        for (int x = 4 * 260; x < 4 * 260 + 128; x++)
            six.setPixelColor(x, y, Qt::green);
    REQUIRE(six.save(tmp.path() + "/six.png"));
    auto tool = tmp.path() + "/strip.sh";
    {
        QFile out(tool);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write(("#!/bin/sh\necho \"$3 $(basename \"$2\")\" >> '" + tmp.path() + "/calls'\n" // <rom> <moment> --strip <file>
                   "case \"$2\" in *broken*) echo no; exit 1;; esac\ncp '" + tmp.path() + "/six.png' \"$4\"\n").toUtf8());
    }
    QFile::setPermissions(tool, QFile::permissions(tool) | QFileDevice::ExeOwner);
    auto calls = [&] {
        QFile in(tmp.path() + "/calls");
        return in.open(QIODevice::ReadOnly) ? QString::fromUtf8(in.readAll()).trimmed().split('\n') : QStringList();
    };
    auto &page = *f.workshop.momentsPage();
    auto &pictures = *page.momentPictures();
    pictures.setTool(tool);
    pictures.setFolder(tmp.path() + "/made");
    auto strip = child<QLabel>(page, "moment_strip");
    auto table = child<QTableWidget>(page, "moments");
    auto finish = [&] {
        QElapsedTimer t;
        t.start();
        do
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        while (pictures.making() && t.elapsed() < 5000);
        CHECK_FALSE(pictures.making());
    };
    f.workshop.refresh();
    CHECK(calls().isEmpty()); // nobody looks at the page
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.show();
    f.workshop.refresh();
    table->selectRow(2);
    finish();
    auto made = calls();
    CHECK(made.size() == 3);
    CHECK(made.contains("--strip a.s9xmoment"));
    CHECK(made.contains("--strip ccc.s9xmoment"));
    CHECK(strip->isVisible());
    CHECK(strip->accessibleName().contains("ccc"));
    CHECK_FALSE(table->item(0, 0)->icon().isNull());
    CHECK(table->item(1, 0)->icon().isNull());
    auto icon = table->item(2, 0)->icon().pixmap(64, 56).toImage();
    CHECK(icon.pixelColor(icon.width() / 2, icon.height() / 2) == QColor(Qt::blue)); // how it ended: the last that isn't one colour
    CHECK(icon.pixelColor(icon.width() / 4, icon.height() / 2) == QColor(Qt::green));
    CHECK(table->rowHeight(0) >= 56);
    table->selectRow(1);
    CHECK_FALSE(strip->isVisible()); // it couldn't be made
    page.reload();
    finish();
    CHECK(calls().size() == 3); // nothing made twice, nor tried twice
    CHECK_FALSE(table->item(0, 0)->icon().isNull());
    f.workshop.close();
}

TEST_CASE("Moments: Save as GIF asks where, makes it in the background and says how big it is (#100)")
{
    QTemporaryDir tmp;
    Fixture f;
    f.control.running(2);
    f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "What: a \"HUD\"?", "", "mikael", "2026-11-04 21:13:05", "", 14.2, {} } };
    f.control.s.rom_file = "/tmp/pocky.sfc";
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    auto button = child<QPushButton>(page, "gif_moment");
    auto message = static_cast<ui::StatusLine *>(child<QWidget>(page, "moments_message"));
    auto tool = tmp.path() + "/gif.sh";
    auto script = [&](const QByteArray &what) {
        QFile out(tool);
        REQUIRE(out.open(QIODevice::WriteOnly | QIODevice::Truncate));
        out.write("#!/bin/sh\n" + what); // <rom> <moment> --gif <file>
        out.close();
        QFile::setPermissions(tool, QFile::permissions(tool) | QFileDevice::ExeOwner);
    };
    page.gifRunner()->setTool(tool);
    QString offered, to = tmp.path() + "/out";
    page.askGifFile = [&](const QString &start) { offered = start; return to; };
    auto pick = [&](const char *action) {
        QTimer::singleShot(0, &page, [action] {
            auto menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            REQUIRE(menu);
            for (auto a : menu->actions())
                if (a->objectName() == action)
                {
                    CHECK_FALSE(a->toolTip().isEmpty());
                    a->trigger();
                }
            menu->close();
        });
        button->click();
    };
    auto finish = [&] {
        QElapsedTimer t;
        t.start();
        while (page.gifRunner()->running() && t.elapsed() < 5000)
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        CHECK_FALSE(page.gifRunner()->running());
    };
    script("printf '%s' \"$3\" > \"$4\"; head -c 1500000 /dev/zero >> \"$4\"; echo done\n");
    pick("gif_beside");
    CHECK(offered.endsWith("/What- a -HUD--.gif"));
    CHECK_FALSE(button->isEnabled());
    CHECK(message->text().contains("Making a GIF"));
    finish();
    CHECK(button->isEnabled());
    CHECK(message->text() == "Saved out.gif (1.5 MB)");
    QFile made(to + ".gif");
    REQUIRE(made.open(QIODevice::ReadOnly));
    CHECK(made.read(12) == "--gif-beside");
    CHECK(ui::audit(&page).isEmpty());
    f.shot("workshop-moments-gif");

    script("echo \"This moment can't be played\"; exit 1\n");
    pick("gif_alone");
    finish();
    CHECK(message->text().contains("can't be played"));
    offered.clear();
    to.clear(); // cancelled
    pick("gif_alone");
    CHECK_FALSE(offered.isEmpty());
    CHECK_FALSE(page.gifRunner()->running());
}

TEST_CASE("Moments: a GIF a friend sent is opened from its button or dropped on the page (#120)")
{
    Fixture f;
    f.control.running(2);
    f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "Mine", "", "mikael", "2026-11-04 21:13:05", "", 14.2, {} } };
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    auto message = static_cast<ui::StatusLine *>(child<QWidget>(page, "moments_message"));
    auto table = child<QTableWidget>(page, "moments");
    QString chosen;
    page.askSentFile = [&] { return chosen; };
    auto open = child<QPushButton>(page, "open_sent");
    open->click(); // cancelled
    CHECK(table->rowCount() == 1);
    chosen = "/tmp/party.gif";
    f.control.import_error = "there's no moment in that GIF";
    open->click();
    CHECK(message->text() == "party.gif can't be opened: there's no moment in that GIF.");
    f.control.import_error.clear();
    open->click();
    CHECK(table->rowCount() == 2);
    CHECK(table->currentRow() == 0);
    CHECK(message->text().contains("Sent"));
    CHECK(ui::audit(&page).isEmpty());

    auto drop = [&](const QString &file) {
        QMimeData data;
        data.setUrls({ QUrl::fromLocalFile(file) });
        QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        enter.ignore();
        QApplication::sendEvent(&page, &enter);
        if (!enter.isAccepted())
            return false;
        QDropEvent event(QPointF(5, 5), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&page, &event);
        return true;
    };
    CHECK_FALSE(drop("/tmp/holiday.jpg"));
    CHECK(drop("/tmp/Again.GIF"));
    CHECK(table->rowCount() == 3);

    // With an empty list too: it may be the first.
    f.control.moment_list.clear();
    page.reload();
    CHECK(open->isVisibleTo(&page));
}

TEST_CASE("Moments: What Did That? names the change, plays just that and keeps it as a recipe (#98)")
{
    QTemporaryDir tmp;
    Fixture f;
    f.control.running(2);
    f.control.moment_list = { { "/tmp/library/POCKY/moments/a.s9xmoment", "The HUD eats Max", "", "mikael", "2026-11-04 21:13:05", "", 14.2, {} },
                              { "/tmp/library/POCKY/moments/b.s9xmoment", "Another", "", "mikael", "2026-11-03 21:13:05", "", 12, {} } };
    f.control.s.rom_file = "/tmp/pocky.sfc";
    f.workshop.showPage(WorkshopPage::Moments);
    f.workshop.refresh();
    auto &page = *f.workshop.momentsPage();
    auto ask = child<QPushButton>(page, "cause_moment");
    auto box = child<QWidget>(page, "cause_box");
    auto text = child<QLabel>(page, "cause_text");
    CHECK(ask->isEnabled());
    CHECK_FALSE(box->isVisibleTo(&page));
    auto script = [&](const char *name, const QByteArray &what) {
        auto path = tmp.path() + "/" + name;
        QFile out(path);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("#!/bin/sh\n" + what); // <rom> <moment> --why <dir> ...
        out.close();
        QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner);
        return path;
    };
    auto until = [&](auto done) {
        QElapsedTimer t;
        t.start();
        while (!done() && t.elapsed() < 5000)
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        return done();
    };
    auto &runner = *page.causeRunner();
    runner.setTool(script("why.sh", "echo 'progress 5 8'\nsleep 1\ncat > \"$4/why.json\" <<'X'\n"
                                    "{\"version\":1,\"played\":true,\"effect\":0.5,\"off\":0,\"changes\":37,\"runs\":7,\"finished\":true,"
                                    "\"moment\":\"what-did-it.s9xmoment\",\"recipe\":\"what-did-it.json\",\"cause\":[{\"where\":\"$81:8276, in the "
                                    "function at $81:8200\",\"change\":\"LDA #$04 became LDA #$C4\",\"when\":\"3.2 s in\"}]}\nX\n"));
    ask->click();
    CHECK(until([&] { return text->text().contains("down to 8 changes"); }));
    CHECK_FALSE(ask->isEnabled());
    CHECK(child<QPushButton>(page, "stop_cause")->isVisibleTo(&page));
    auto table = child<QTableWidget>(page, "moments");
    table->selectRow(1); // the other moment has no answer
    CHECK_FALSE(box->isVisibleTo(&page));
    table->selectRow(0);
    CHECK(until([&] { return !runner.running(); }));
    CHECK(text->text().contains("One change did it, of 37."));
    CHECK(text->text().contains("LDA #$04 became LDA #$C4"));
    CHECK_FALSE(child<QPushButton>(page, "stop_cause")->isVisibleTo(&page));
    child<QPushButton>(page, "play_cause")->click();
    CHECK(f.control.calls.back() == "play what-did-it.s9xmoment");
    child<QPushButton>(page, "keep_cause")->click();
    CHECK(f.control.calls.back() == "keep cause what-did-it.json");
    CHECK(ui::audit(&page).isEmpty());
    f.shot("workshop-moments-cause");
    table->item(0, 0)->setText("Max on the ceiling"); // renamed: another file, the same answer
    table->selectRow(0);
    CHECK(text->text().contains("One change did it, of 37."));
    CHECK(box->isVisibleTo(&page));

    table->selectRow(1);
    runner.setTool(script("fails.sh", "echo 'the moment was kept on another version of this ROM'\nexit 1\n"));
    ask->click();
    CHECK(until([&] { return !runner.running(); }));
    CHECK(static_cast<ui::StatusLine *>(child<QWidget>(page, "moments_message"))->text().contains("another version"));
    CHECK_FALSE(box->isVisibleTo(&page));
    table->selectRow(0); // said once, about that moment
    child<QPushButton>(page, "play_moment")->click();
    table->selectRow(1);
    CHECK_FALSE(static_cast<ui::StatusLine *>(child<QWidget>(page, "moments_message"))->text().contains("another version"));
    f.workshop.close();
}

TEST_CASE("Keep Game on Top (UX-7): the Workshop goes on top with the game window and stays usable")
{
    FakeControl control;
    FakeFunctions functions;
    EmptySurvivors survivors;
    EmptyMemory memory;
    QWidget game; // stands in for the game window, which owns the Workshop
    RecipeActions actions{ control, &game, {} };
    auto workshop = new Workshop(control, actions, functions, survivors, memory, &game);
    workshop->resize(std::max(1000, workshop->minimumSizeHint().width()), 720);
    game.show();
    workshop->showPage(WorkshopPage::Safety);
    QApplication::processEvents();
    QSize size = workshop->size();

    ui::keepOnTop(&game, true);
    CHECK(ui::isKeptOnTop(&game));
    CHECK(ui::isKeptOnTop(workshop)); // or it would sit behind the game window
    CHECK(workshop->isVisible());
    CHECK(workshop->isWindow());
    CHECK(workshop->size() == size);
    CHECK(workshop->page() == WorkshopPage::Safety);

    // A page opened from the panel still comes forward, and the hint stays.
    workshop->showPage(WorkshopPage::Recipe);
    CHECK(workshop->page() == WorkshopPage::Recipe);
    CHECK(ui::isKeptOnTop(workshop));

    ui::keepOnTop(&game, false);
    CHECK_FALSE(ui::isKeptOnTop(workshop));
    CHECK(workshop->isVisible());
    workshop->close();
}
