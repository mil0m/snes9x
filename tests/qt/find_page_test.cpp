#include "doctest/doctest.h"
#include "FindPage.hpp"
#include "MemoryViewer.hpp"
#include "RecipeActions.hpp"
#include "UiKit.hpp"
#include "Workshop.hpp"
#include "WorkshopPages.hpp"
#include "fake_control.h"
#include "fake_functions.h"

#include <QApplication>
#include <QComboBox>
#include <QDir>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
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

// A game with 4,096 bytes of work RAM and a real search over them.
struct FindControl : FakeControl
{
    std::vector<uint8_t> ram = std::vector<uint8_t>(4096, 0);
    ValueSearch search;
    std::map<std::string, Region> named;

    FindState findState(size_t max_hits) override
    {
        FindState f;
        f.started = search.started();
        f.width = search.width();
        f.left = search.left();
        f.answers = search.answers();
        f.last = search.last_answer();
        f.hits = search.hits(ram, max_hits);
        return f;
    }
    PanelStatus status() override
    {
        auto st = s;
        st.finding = search.started();
        st.find_left = search.left();
        return st;
    }
    std::string findStart(int width) override
    {
        search.start(ram, width);
        call("find start " + std::to_string(width));
        return {};
    }
    std::string findAnswer(ValueTest test, uint32_t number, int width) override
    {
        if (!search.started())
            search.start(ram, width);
        search.answer(test, ram, number);
        call("find " + search.last_answer());
        return {};
    }
    bool findUndo() override
    {
        call("find undo");
        return search.undo();
    }
    void findStop() override { search.clear(); }
    std::string findSet(uint32_t offset, uint32_t value) override
    {
        for (int i = 0; i < search.width(); i++)
            ram[offset + uint32_t(i)] = uint8_t(value >> (8 * i));
        call("find set " + std::to_string(offset) + " " + std::to_string(value));
        return {};
    }
    std::string findName(const std::string &name, uint32_t offset) override
    {
        if (named.count(name))
            return "There is already an area named " + name + ". Pick another name.";
        named[name] = Region(Target::WRAM, offset, offset + uint32_t(search.width()) - 1);
        call("find name " + name);
        return {};
    }
};

struct Page
{
    FindControl control;
    FindPage page{ control };
    QPushButton *start = child<QPushButton>(page, "find_start");
    QPushButton *same = child<QPushButton>(page, "find_same");
    QPushButton *changed = child<QPushButton>(page, "find_changed");
    QPushButton *up = child<QPushButton>(page, "find_up");
    QPushButton *down = child<QPushButton>(page, "find_down");
    QPushButton *is = child<QPushButton>(page, "find_is");
    QPushButton *undo = child<QPushButton>(page, "find_undo");
    QPushButton *set = child<QPushButton>(page, "find_set");
    QPushButton *name = child<QPushButton>(page, "find_name");
    QPushButton *show = child<QPushButton>(page, "find_show");
    QSpinBox *number = child<QSpinBox>(page, "find_number");
    QSpinBox *set_value = child<QSpinBox>(page, "find_set_value");
    QComboBox *size = child<QComboBox>(page, "find_size");
    QTableWidget *table = child<QTableWidget>(page, "find_places");
    ui::StatusLine *count = static_cast<ui::StatusLine *>(child<QWidget>(page, "find_count"));
    ui::StatusLine *message = static_cast<ui::StatusLine *>(child<QWidget>(page, "find_message"));

    Page()
    {
        control.ram[0x123] = 3; // lives
        control.ram[0x200] = 3; // something else that reads 3
        control.ram[0x300] = 50;
    }
    void tick() { page.refresh(control.status()); }
};
} // namespace

TEST_SUITE("find page (#89)")
{
    TEST_CASE("before a search only Start and Is This Number can be pressed, and the page says what to do")
    {
        Page p;
        CHECK(p.start->isEnabled());
        CHECK(p.start->text() == "Start");
        CHECK(p.is->isEnabled());
        for (auto b : { p.same, p.changed, p.up, p.down, p.undo, p.set, p.name, p.show })
            CHECK_MESSAGE(!b->isEnabled(), b->objectName().toStdString());
        CHECK(p.count->text().contains("No search yet"));
        CHECK(p.table->rowCount() == 0);
        CHECK(ui::audit(&p.page).isEmpty());
    }

    TEST_CASE("without a game nothing can be pressed")
    {
        Page p;
        p.control.s.game_loaded = false;
        p.tick();
        CHECK(!p.start->isEnabled());
        CHECK(!p.is->isEnabled());
        CHECK(p.count->text() == "Load a game first.");
    }

    TEST_CASE("Start remembers everything; the answers narrow it; the list shows what is left, live")
    {
        Page p;
        p.start->click();
        CHECK(p.control.calls.back() == "find start 1");
        CHECK(p.start->text() == "Start Over");
        CHECK(p.count->text().contains("4,096"));
        CHECK(p.table->rowCount() == int(FindPage::kListed)); // the first 200
        CHECK(p.same->isEnabled());
        CHECK(!p.undo->isEnabled());

        p.control.ram[0x123] = 2, p.control.ram[0x200] = 2, p.control.ram[0x300] = 51;
        p.down->click();
        CHECK(p.control.calls.back() == "find went down");
        REQUIRE(p.table->rowCount() == 2);
        CHECK(p.table->item(0, 0)->text() == "0x00123");
        CHECK(p.table->item(0, 0)->toolTip().contains("7E:0123"));
        CHECK(p.table->item(0, 1)->text() == "2");
        CHECK(p.table->item(0, 2)->text() == "2");
        CHECK(p.count->text().contains("2 places left after 1 answer"));
        CHECK(p.count->text().contains("went down"));
        CHECK(p.undo->isEnabled());

        // The game goes on: Now follows it, At the last answer doesn't.
        p.control.ram[0x200] = 7;
        p.tick();
        CHECK(p.table->item(1, 1)->text() == "2");
        CHECK(p.table->item(1, 2)->text() == "7");
        CHECK(p.table->item(1, 2)->toolTip() == "0x07");

        p.same->click();
        REQUIRE(p.table->rowCount() == 1);
        CHECK(p.count->text().contains("1 place left after 2 answers"));
        // The one left is picked: the buttons act on it.
        CHECK(p.set->isEnabled());
        CHECK(p.name->isEnabled());
        CHECK(p.show->isEnabled());
    }

    TEST_CASE("Is This Number works without Start, and with the size chosen")
    {
        Page p;
        p.number->setValue(3);
        p.is->click();
        CHECK(p.control.calls.back() == "find is 3");
        CHECK(p.table->rowCount() == 2);

        Page big;
        big.control.ram[0x400] = 0xE8, big.control.ram[0x401] = 0x03;
        big.size->setCurrentIndex(1);
        CHECK(big.number->maximum() == 65535);
        big.number->setValue(1000);
        big.is->click();
        REQUIRE(big.table->rowCount() == 1);
        CHECK(big.table->item(0, 0)->text() == "0x00400");
        CHECK(big.table->item(0, 2)->text() == "1,000");
        CHECK(big.table->item(0, 2)->toolTip() == "0x03E8");
        CHECK(big.set_value->maximum() == 65535);
    }

    TEST_CASE("an answer that leaves nothing says so, and Undo puts the places back")
    {
        Page p;
        p.start->click();
        p.control.ram[0x123] = 2;
        p.down->click();
        CHECK(p.table->rowCount() == 1);
        p.up->click(); // a slip
        CHECK(p.table->rowCount() == 0);
        CHECK(p.count->text().contains("Nothing fits"));
        CHECK(p.count->tone() == ui::Tone::Warning);
        CHECK(!p.same->isEnabled());
        CHECK(p.undo->isEnabled());
        p.undo->click();
        CHECK(p.control.calls.back() == "find undo");
        CHECK(p.table->rowCount() == 1);
        CHECK(p.same->isEnabled());
    }

    TEST_CASE("Set Now writes once to the picked place; the selection stays as the list refreshes")
    {
        Page p;
        p.number->setValue(3);
        p.is->click();
        REQUIRE(p.table->rowCount() == 2);
        CHECK(!p.set->isEnabled()); // two left, none picked
        p.table->selectRow(1);
        CHECK(p.set->isEnabled());
        p.set_value->setValue(9);
        p.set->click();
        CHECK(p.control.calls.back() == "find set 512 9");
        CHECK(p.control.ram[0x200] == 9);
        CHECK(p.table->item(1, 2)->text() == "9");
        CHECK(p.message->text().contains("Set 0x00200 to 9"));
        p.tick();
        REQUIRE(p.table->selectionModel()->selectedRows().size() == 1);
        CHECK(p.table->selectionModel()->selectedRows().front().row() == 1);
    }

    TEST_CASE("Name It keeps the place for the game; a name already used is refused; Cancel does nothing")
    {
        Page p;
        p.number->setValue(50);
        p.is->click();
        REQUIRE(p.table->rowCount() == 1);
        QString asked;
        p.page.askName = [&](const QString &, const QString &label) -> std::optional<QString> {
            asked = label;
            return QString(" Energy ");
        };
        p.name->click();
        CHECK(asked.contains("0x00300"));
        REQUIRE(p.control.named.count("Energy"));
        CHECK(p.control.named["Energy"].first == 0x300);
        CHECK(p.control.named["Energy"].last == 0x300);
        CHECK(p.message->text().contains("Kept as"));
        p.name->click();
        CHECK(p.message->tone() == ui::Tone::Error);
        CHECK(p.message->text().contains("already an area named Energy"));
        size_t calls = p.control.calls.size();
        p.page.askName = [](const QString &, const QString &) { return std::optional<QString>(); };
        p.name->click();
        p.page.askName = [](const QString &, const QString &) { return std::optional<QString>("  "); };
        p.name->click();
        CHECK(p.control.calls.size() == calls);
    }

    TEST_CASE("Show in Memory, and a double-click, ask for the place: two bytes wide in a two-byte search")
    {
        Page p;
        p.control.ram[0x400] = 0xE8, p.control.ram[0x401] = 0x03;
        p.size->setCurrentIndex(1);
        p.number->setValue(1000);
        p.is->click();
        std::vector<std::pair<uint32_t, uint32_t>> asked;
        p.page.onShowInMemory = [&](uint32_t first, uint32_t last) { asked.push_back({ first, last }); };
        p.show->click();
        REQUIRE(asked.size() == 1);
        CHECK(asked[0] == std::pair<uint32_t, uint32_t>{ 0x400, 0x401 });
        p.table->cellDoubleClicked(0, 0);
        CHECK(asked.size() == 2);
    }

    TEST_CASE("every control says what it does, searching or not")
    {
        Page p;
        p.start->click();
        p.control.ram[0x123] = 2;
        p.down->click();
        CHECK(ui::audit(&p.page).isEmpty());
        for (auto b : p.page.findChildren<QPushButton *>())
            CHECK_MESSAGE(!b->toolTip().isEmpty(), b->objectName().toStdString());
    }

    TEST_CASE("in the Workshop: the sidebar says how many are left, and Show in Memory opens the Memory page")
    {
        FindControl control;
        control.ram[0x123] = 3;
        FakeFunctions functions;
        EmptySurvivors survivors;
        EmptyMemory memory;
        QWidget parent;
        RecipeActions actions{ control, &parent, {} };
        Workshop workshop{ control, actions, functions, survivors, memory };
        workshop.resize(std::max(1000, workshop.minimumSizeHint().width()), 720);
        workshop.showPage(WorkshopPage::Find);
        CHECK(workshop.page() == WorkshopPage::Find);
        auto sidebar = child<QListWidget>(workshop, "workshop_pages");
        CHECK(sidebar->item(int(WorkshopPage::Find))->text() == "Find");
        CHECK(sidebar->item(int(WorkshopPage::Find))->data(Workshop::NoteRole).toString().isEmpty());

        auto page = workshop.findPage();
        child<QSpinBox>(*page, "find_number")->setValue(3);
        child<QPushButton>(*page, "find_is")->click();
        workshop.refresh();
        CHECK(sidebar->item(int(WorkshopPage::Find))->data(Workshop::NoteRole).toString() == "1 left");
        CHECK(sidebar_notes(control.status(), 0, false)[size_t(WorkshopPage::Find)].text == "1 left");
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            QDir().mkpath(QString::fromLocal8Bit(dir));
            QApplication::processEvents();
            workshop.grab().save(QString("%1/workshop-find.png").arg(QString::fromLocal8Bit(dir)));
        }
        CHECK(ui::audit(&workshop).isEmpty());
        child<QPushButton>(*page, "find_show")->click();
        CHECK(workshop.page() == WorkshopPage::Memory);
        workshop.close();
    }
}
