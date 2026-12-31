#include "doctest/doctest.h"
#include "MemoryViewer.hpp"
#include "RecipeActions.hpp"
#include "TriggersPage.hpp"
#include "UiKit.hpp"
#include "Workshop.hpp"
#include "fake_control.h"
#include "fake_functions.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>

#include <algorithm>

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

// A game with work RAM and triggers that read it.
struct TriggerControl : FakeControl
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(0x20000, 0);
    Regions areas;
    std::vector<std::string> users;

    struct Ram : MemoryAccess
    {
        const std::vector<uint8_t> &bytes;
        explicit Ram(const std::vector<uint8_t> &b) : bytes(b) {}
        size_t size(Target t) const override { return t == Target::WRAM ? bytes.size() : 0; }
        uint8_t read(Target, uint32_t at) const override { return bytes[at]; }
        void write(Target, uint32_t, uint8_t) override {}
    };

    TriggerControl()
    {
        MemoryTrigger air;
        air.where = { Target::WRAM, 0x72, 0x72 };
        air.bit = 3;
        game_triggers["Airborne"] = air;
        MemoryTrigger low;
        low.where = { Target::WRAM, 0x100, 0x100 };
        low.region = "Lives";
        low.test = TriggerTest::Below;
        low.value = 2;
        game_triggers["Nearly dead"] = low;
        areas["Lives"] = Region(Target::WRAM, 0x100, 0x100);
        areas["Money"] = Region(Target::WRAM, 0x200, 0x201);
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 0x08;
        areas["Air flag"] = flag;
        areas["Level"] = Region(Target::WRAM, 0x1000, 0x1FFF); // too long for a trigger
        ram[0x100] = 5;
    }
    Regions regions() override { return areas; }
    std::vector<TriggerLook> lookAtTriggers() override
    {
        std::vector<TriggerLook> out;
        for (auto &[name, t] : game_triggers)
            out.push_back({ name, t, trigger_reads(t, Ram(ram)), trigger_true(t, Ram(ram)) });
        return out;
    }
    std::optional<uint32_t> triggerReads(const MemoryTrigger &t) override { return trigger_reads(t, Ram(ram)); }
    std::string saveTrigger(const std::string &was, const std::string &name, const MemoryTrigger &t) override
    {
        call("save trigger " + was + " > " + name + ": " + describe_memory_trigger(t));
        if (name != was && game_triggers.count(name))
            return "There is already a trigger named " + name + ". Pick another name.";
        game_triggers.erase(was);
        game_triggers[name] = t;
        return {};
    }
    std::string deleteTrigger(const std::string &name) override
    {
        call("delete trigger " + name);
        game_triggers.erase(name);
        return {};
    }
    std::vector<std::string> triggerUsers(const std::string &) override { return users; }
};

struct Page
{
    TriggerControl control;
    TriggersPage page{ control };
    QTableWidget *table = child<QTableWidget>(page, "triggers");
    QPushButton *add = child<QPushButton>(page, "add_trigger");
    QPushButton *edit = child<QPushButton>(page, "edit_trigger");
    QPushButton *show = child<QPushButton>(page, "show_trigger");
    QLabel *empty = child<QLabel>(page, "triggers_empty");
    ui::StatusLine *message = static_cast<ui::StatusLine *>(child<QWidget>(page, "triggers_message"));
    QString text(int row, int column) { return table->item(row, column)->text(); }
};

struct Dialog
{
    TriggerControl control;
    TriggerDialog dialog;
    explicit Dialog(const std::string &was = {}) : dialog(control, was, was.empty() ? fresh() : control.game_triggers[was]) {}
    static MemoryTrigger fresh()
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, 0, 0 };
        t.bit = 0;
        return t;
    }
    QLineEdit *name = child<QLineEdit>(dialog, "trigger_name");
    QLineEdit *address = child<QLineEdit>(dialog, "trigger_address");
    QComboBox *memory = child<QComboBox>(dialog, "trigger_memory");
    QComboBox *place = child<QComboBox>(dialog, "trigger_place");
    QComboBox *kind = child<QComboBox>(dialog, "trigger_kind");
    QComboBox *bit = child<QComboBox>(dialog, "trigger_bit");
    QComboBox *flag = child<QComboBox>(dialog, "trigger_flag");
    QComboBox *test = child<QComboBox>(dialog, "trigger_test");
    QSpinBox *value = child<QSpinBox>(dialog, "trigger_value");
    QPushButton *ok = child<QPushButton>(dialog, "trigger_ok");
    ui::StatusLine *now = static_cast<ui::StatusLine *>(child<QWidget>(dialog, "trigger_now"));
    std::string made() { return dialog.asked().name + ": " + describe_memory_trigger(dialog.asked().trigger); }
    bool can(int k) { return static_cast<QStandardItemModel *>(kind->model())->item(k)->isEnabled(); }
};
} // namespace

TEST_SUITE("triggers page (UX-25)")
{
    TEST_CASE("the game's triggers: what each reads, when it is true, and whether it is now")
    {
        Page p;
        REQUIRE(p.table->rowCount() == 2);
        CHECK(p.text(0, 0) == "Airborne");
        CHECK(p.text(0, 1) == "wram 0x00072 bit 3");
        CHECK(p.table->item(0, 1)->toolTip().contains("$7E0072 as the game addresses it"));
        CHECK(p.text(0, 2) == "the bit is on");
        CHECK(p.text(0, 3) == "false · 0");
        CHECK(p.text(1, 0) == "Nearly dead");
        CHECK(p.text(1, 1) == "Lives");
        CHECK(p.text(1, 2) == "it is below 2");
        CHECK(p.text(1, 3) == "false · 5");
        CHECK(p.empty->isHidden());
        CHECK(ui::audit(&p.page).isEmpty());

        // Live, without reading the library again and with the selection left alone.
        p.table->selectRow(1);
        p.control.calls.clear();
        p.control.ram[0x72] = 0x08;
        p.control.ram[0x100] = 1;
        p.page.look();
        CHECK(p.text(0, 3) == "true · 1");
        CHECK(p.text(1, 3) == "true · 1");
        CHECK(p.table->item(0, 3)->toolTip().startsWith("True right now"));
        CHECK(p.table->currentRow() == 1);
        CHECK(p.control.calls.empty());
    }

    TEST_CASE("a trigger on a place this game doesn't have says so")
    {
        Page p;
        p.control.game_triggers["Airborne"].where = { Target::SRAM, 0x10, 0x10 };
        p.page.look();
        CHECK(p.text(0, 3) == "not in this game");
        p.table->selectRow(0);
        CHECK_FALSE(p.show->isEnabled());
        CHECK(p.edit->isEnabled());
    }

    TEST_CASE("empty: what to do, and no buttons that can't act")
    {
        Page p;
        p.control.game_triggers.clear();
        p.page.look();
        CHECK(p.table->isHidden());
        CHECK(p.edit->parentWidget()->isHidden());
        CHECK(p.empty->text().contains("no triggers yet"));
        CHECK(p.add->isEnabled());
        p.control.root.clear();
        p.page.refresh(p.control.status());
        CHECK(p.empty->text().contains("Sharing page"));
        CHECK_FALSE(p.add->isEnabled());
        p.control.s.game_loaded = false;
        p.page.refresh(p.control.status());
        CHECK(p.empty->text() == "Load a game first.");
        CHECK_FALSE(p.add->isEnabled());
    }

    TEST_CASE("+ Trigger and Edit keep what the window answers, and pick it in the list")
    {
        Page p;
        std::string asked_for = "?";
        p.page.ask = [&](const std::string &was, const MemoryTrigger &start) -> std::optional<TriggersPage::Asked> {
            asked_for = was;
            auto t = start;
            t.where = { Target::WRAM, 0x77, 0x77 };
            return TriggersPage::Asked{ "Wall", t };
        };
        p.add->click();
        CHECK(asked_for.empty());
        CHECK(p.control.calls.back() == "save trigger  > Wall: wram 0x00077 bit 0 is 1");
        REQUIRE(p.table->rowCount() == 3);
        CHECK(p.text(p.table->currentRow(), 0) == "Wall");
        CHECK(p.message->text().contains("Made the trigger “Wall”"));

        // Renamed, by a double-click; the list is filled again while the window is open.
        p.table->selectRow(0);
        p.page.ask = [&](const std::string &was, const MemoryTrigger &start) -> std::optional<TriggersPage::Asked> {
            asked_for = was;
            p.control.game_triggers["AAA"] = start;
            p.page.look();
            return TriggersPage::Asked{ "In the air", start };
        };
        emit p.table->cellDoubleClicked(0, 0);
        CHECK(asked_for == "Airborne");
        CHECK(p.control.calls.back() == "save trigger Airborne > In the air: wram 0x00072 bit 3 is 1");
        CHECK(p.text(p.table->currentRow(), 0) == "In the air");
        CHECK(p.message->text().contains("“Airborne” is now “In the air”"));

        // Cancelled: nothing. Refused: the reason.
        auto calls = p.control.calls.size();
        p.page.ask = [](const std::string &, const MemoryTrigger &) { return std::optional<TriggersPage::Asked>(); };
        p.edit->click();
        CHECK(p.control.calls.size() == calls);
        p.page.ask = [](const std::string &, const MemoryTrigger &t) {
            return std::optional<TriggersPage::Asked>({ "Wall", t });
        };
        p.edit->click();
        CHECK(p.message->text().contains("already a trigger named Wall"));
        CHECK(p.message->tone() == ui::Tone::Error);
    }

    TEST_CASE("the bin asks, and names the recipes that use it")
    {
        Page p;
        p.control.users = { "gate", "map" };
        QString asked;
        bool answer = false;
        p.page.confirm = [&](const QString &, const QString &question) {
            asked = question;
            return answer;
        };
        auto bin = [&] {
            child<QPushButton>(p.page, "delete_trigger_0")->click();
            QApplication::processEvents();
        };
        bin();
        CHECK(asked.contains("“Airborne”"));
        CHECK(asked.contains("“gate”, “map”"));
        CHECK(p.table->rowCount() == 2);
        answer = true;
        p.control.users.clear();
        bin();
        CHECK_FALSE(asked.contains("recipe"));
        CHECK(p.control.calls.back() == "delete trigger Airborne");
        CHECK(p.table->rowCount() == 1);
        CHECK(p.text(0, 0) == "Nearly dead");
    }

    TEST_CASE("the window: Erik's example, typed the way a RAM map writes it")
    {
        Dialog d;
        CHECK_FALSE(d.ok->isEnabled());
        CHECK(d.now->text().contains("Type the address"));
        d.address->setText("$7E0072");
        CHECK(d.now->text().contains("Right now the bit is off"));
        CHECK(d.now->text().contains("Give it a name"));
        emit d.address->editingFinished();
        CHECK(d.address->text() == "0x00072");
        d.bit->setCurrentIndex(3);
        d.name->setText("Airborne");
        CHECK(d.now->text().contains("already a trigger"));
        CHECK_FALSE(d.ok->isEnabled());
        d.name->setText("Jumping");
        CHECK(d.ok->isEnabled());
        CHECK(d.made() == "Jumping: wram 0x00072 bit 3 is 1");
        d.control.ram[0x72] = 0x08;
        d.dialog.look();
        CHECK(d.now->text() == "Right now the bit is on, so the trigger is true.");
        d.flag->setCurrentIndex(1);
        CHECK(d.made() == "Jumping: wram 0x00072 bit 3 is 0");
        CHECK(d.now->text().contains("not true"));
        CHECK(ui::audit(&d.dialog).isEmpty());

        d.address->setText("$7F0000");
        CHECK(d.ok->isEnabled()); // bank 7F
        d.address->setText("0x30000");
        CHECK_FALSE(d.ok->isEnabled());
        CHECK(d.now->text().contains("isn't an address"));
        d.address->setText("0x1FFFF");
        d.kind->setCurrentIndex(2); // two bytes don't fit there
        CHECK_FALSE(d.ok->isEnabled());
    }

    TEST_CASE("the window: numbers")
    {
        Dialog d;
        d.name->setText("Rich");
        d.address->setText("0x200");
        d.control.ram[0x200] = 0xE8;
        d.control.ram[0x201] = 0x03;
        d.kind->setCurrentIndex(2);
        d.test->setCurrentIndex(1);
        d.value->setValue(999);
        CHECK(d.made() == "Rich: wram 0x00200..0x00201 is above 999");
        CHECK(d.now->text().contains("so the trigger is true"));
        CHECK(d.bit->isHidden());
        d.kind->setCurrentIndex(1);
        CHECK(d.value->value() == 255); // what one byte holds
        CHECK(d.ok->isEnabled());
    }

    TEST_CASE("the window: one of several values (UX-39)")
    {
        Dialog d;
        d.name->setText("Jumping");
        d.address->setText("$7E0072");
        auto kind = child<QComboBox>(d.dialog, "trigger_kind");
        auto test = child<QComboBox>(d.dialog, "trigger_test");
        auto value = child<QSpinBox>(d.dialog, "trigger_value");
        auto values = child<QLineEdit>(d.dialog, "trigger_values");
        kind->setCurrentIndex(1); // a byte
        CHECK(values->isHidden());
        test->setCurrentIndex(test->findData(int(TriggerTest::AnyOf)));
        CHECK(value->isHidden());
        CHECK_FALSE(values->isHidden());
        CHECK_FALSE(d.ok->isEnabled());
        CHECK(d.now->text().contains("List the values"));
        values->setText("#$0C, 11, $0F-$13");
        CHECK(d.ok->isEnabled());
        CHECK(d.made() == "Jumping: wram 0x00072 is one of $0B, $0C, $0F-$13");
        emit values->editingFinished();
        CHECK(values->text() == "$0B, $0C, $0F-$13");
        d.control.ram[0x72] = 0x10;
        d.dialog.look();
        CHECK(d.now->text() == "Right now it holds $10, so the trigger is true.");
        values->setText("$100"); // more than a byte holds
        CHECK_FALSE(d.ok->isEnabled());
        CHECK(ui::audit(&d.dialog).isEmpty());

        TriggerDialog again(d.control, "Jumping", [] {
            MemoryTrigger t;
            t.where = { Target::WRAM, 0x72, 0x72 };
            t.test = TriggerTest::AnyOf;
            t.values = { { 11, 12 } };
            return t;
        }());
        CHECK(child<QLineEdit>(again, "trigger_values")->text() == "$0B-$0C");
        CHECK(describe_memory_trigger(again.asked().trigger) == "wram 0x00072 is one of $0B-$0C");
    }

    TEST_CASE("the window: a named area as the place")
    {
        Dialog d("Nearly dead");
        CHECK(d.name->text() == "Nearly dead");
        CHECK(d.place->currentText() == "Lives");
        CHECK_FALSE(d.address->isEnabled());
        CHECK(d.place->findText("Level") < 0);
        CHECK(d.made() == "Nearly dead: wram Lives is below 2");
        CHECK(d.ok->isEnabled()); // its own name isn't taken
        CHECK_FALSE(d.can(2));

        d.place->setCurrentIndex(d.place->findText("Money"));
        CHECK(d.kind->currentIndex() == 2);
        CHECK_FALSE(d.can(1));
        d.place->setCurrentIndex(d.place->findText("Air flag"));
        CHECK(d.kind->currentIndex() == 0);
        CHECK(d.bit->currentIndex() == 3);
        CHECK_FALSE(d.bit->isEnabled());
        CHECK(d.made() == "Nearly dead: wram Air flag bit 3 is 1");
        d.place->setCurrentIndex(0); // typed again: the address it had
        CHECK(d.address->isEnabled());
        CHECK(d.bit->isEnabled());
        CHECK(d.made() == "Nearly dead: wram 0x00072 bit 3 is 1");
    }

    TEST_CASE("in the Workshop: its page, and Show in Memory opens the place")
    {
        TriggerControl control;
        QWidget parent;
        RecipeActions actions{ control, &parent, {} };
        FakeFunctions functions;
        EmptySurvivors survivors;
        EmptyMemory memory;
        Workshop workshop(control, actions, functions, survivors, memory);
        workshop.showPage(WorkshopPage::Triggers);
        QApplication::processEvents();
        auto page = workshop.triggersPage();
        CHECK(child<QTableWidget>(*page, "triggers")->rowCount() == 2);
        child<QPushButton>(*page, "show_trigger")->click();
        CHECK(workshop.page() == WorkshopPage::Memory);
        workshop.close();
    }

    TEST_CASE("pictures")
    {
        auto dir = qgetenv("CORRUPT_SHOTS_DIR");
        if (dir.isEmpty())
            return;
        Page p;
        p.control.ram[0x72] = 0x08;
        p.page.look();
        p.page.resize(760, 420);
        p.page.grab().save(QString::fromLocal8Bit(dir) + "/triggers-page.png");
        Dialog d;
        d.name->setText("Jumping");
        d.address->setText("$7E0072");
        d.dialog.adjustSize();
        d.dialog.grab().save(QString::fromLocal8Bit(dir) + "/trigger-dialog.png");
        Dialog n("Nearly dead");
        n.dialog.adjustSize();
        n.dialog.grab().save(QString::fromLocal8Bit(dir) + "/trigger-dialog-number.png");
    }
}
