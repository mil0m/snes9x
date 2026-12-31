#include "doctest/doctest.h"

#include "FunctionEditor.hpp"
#include "StandInWindow.hpp"
#include "UiKit.hpp"
#include "fake_functions.h"

#include <QApplication>
#include <QComboBox>
#include <QListWidget>
#include <QPushButton>

using namespace corrupt;

namespace
{
template <typename T>
T *child(QWidget &w, const char *name)
{
    auto c = dynamic_cast<T *>(w.findChild<QWidget *>(name));
    REQUIRE(c);
    return c;
}

StandIn other(uint32_t entry, uint8_t to)
{
    StandIn s{ entry, false, {} };
    s.change = { .function = 0x19EE, .at = 0x19EE, .kind = ChangeKind::StandIn, .value = { 0x4C, to, 0x90 }, .was = { 0xA9, 0x04, 0x18 } };
    return s;
}
} // namespace

TEST_SUITE("another function in its place (#116)")
{
    TEST_CASE("shows those that do something of their own, puts one in, keeps it and puts the game's back")
    {
        FakeFunctions src;
        src.busy_options();
        for (int i = 0; i < 6; i++)
            src.stand_in_choices.push_back(other(0x142 + uint32_t(i), uint8_t(i)));
        StandInWindow w(src, src.rows[0]);
        w.show();
        REQUIRE(src.patches.size() == 7);
        CHECK(src.patches[0].bytes == std::vector<uint8_t>{ kRts }); // off, to tell them from
        CHECK(src.patches[1].bytes == std::vector<uint8_t>{ 0x4C, 0, 0x90 });
        auto pictures = child<QListWidget>(w, "pictures");
        auto news = child<ui::StatusLine>(w, "news");
        auto use = child<QPushButton>(w, "use"), back = child<QPushButton>(w, "back"), keep = child<QPushButton>(w, "keep"), more = child<QPushButton>(w, "more");
        CHECK_FALSE(use->isEnabled());
        CHECK_FALSE(more->isEnabled());
        src.tried(FunctionEffect::Shows, 0.2); // off
        src.tried(FunctionEffect::Shows, 0.2); // the same as off
        src.tried(FunctionEffect::Shows, 0.4);
        w.refresh();
        CHECK(pictures->count() == 1);
        CHECK(news->text().contains("Trying 3 of 6"));
        src.tried(FunctionEffect::Freezes);
        src.tried(FunctionEffect::Shows, 0.4); // what the other one did
        src.tried(FunctionEffect::Shows, 0.1);
        src.tried(FunctionEffect::Crashes);
        w.refresh();
        REQUIRE(pictures->count() == 2);
        CHECK(news->text().contains("2 of 6 do something of their own. 2 did the same"));
        CHECK(news->text().contains("2 broke the game"));
        CHECK(more->isEnabled());

        pictures->setCurrentRow(1);
        CHECK(child<QWidget>(w, "stand_in_view")->isVisible());
        CHECK(pictures->item(1)->icon().pixmap(160, 140).toImage().pixelColor(80, 70).red() == 60); // the game with it, not without
        QApplication::processEvents();
        CHECK(ui::audit(&w).isEmpty());
        use->click();
        REQUIRE(src.applied.size() == 1);
        CHECK(src.applied[0].first == src.stand_in_choices[4].change);
        CHECK(src.applied[0].second);
        src.rows[0].stand_in = src.stand_in_choices[4].other;
        w.refresh();
        CHECK(pictures->item(1)->text().contains("in now"));
        CHECK(back->isEnabled());
        more->click(); // not against the one that's in
        CHECK(src.stand_in_seeds.size() == 1);

        child<QComboBox>(w, "hotkey")->setCurrentIndex(3);
        keep->click();
        REQUIRE(src.kept_changes.size() == 1);
        CHECK(src.kept_changes[0].hotkey == 3);
        CHECK_FALSE(src.kept_changes[0].start_on);
        CHECK(src.kept_changes[0].note.find("instead of scroll (erik)") != std::string::npos);

        back->click();
        CHECK_FALSE(src.applied.back().second);
        CHECK(src.forgotten_changes == std::vector<uint32_t>{ 0x19EE });
        src.rows[0].stand_in.reset();
        w.refresh();
        more->click();
        CHECK(src.stand_in_seeds == std::vector<uint64_t>{ 1, 2 });
        CHECK(pictures->count() == 0);

        // Change It asks for its own tries: this window lets go.
        src.tryEach({ { 0x19EE, { 0xEA } } });
        w.refresh();
        CHECK(news->text().contains("another window"));
        w.close();
        CHECK(src.tries_stopped == 0);
    }

    TEST_CASE("none can, and corruption off")
    {
        FakeFunctions src;
        src.busy_options();
        StandInWindow w(src, src.rows[0]);
        w.show();
        CHECK(child<ui::StatusLine>(w, "news")->text().contains("None can: no other function there is called the same way"));
        src.stand_in_choices = { other(0x142, 1) };
        child<QPushButton>(w, "more")->click();
        src.tried(FunctionEffect::Nothing);
        src.tried(FunctionEffect::Shows, 0.3);
        w.refresh();
        src.on = false;
        auto pictures = child<QListWidget>(w, "pictures");
        REQUIRE(pictures->count() == 1);
        pictures->setCurrentRow(0);
        child<QPushButton>(w, "use")->click();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("Corruption is off"));
        // Back out isn't possible either then, and the recipe keeps it.
        src.rows[0].stand_in = 0x142;
        src.rows[0].changes = { other(0x142, 1).change };
        w.refresh();
        child<QPushButton>(w, "back")->click();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("Corruption is off"));
        CHECK(src.forgotten_changes.empty());
        src.rows.clear(); // another game
        w.refresh();
        CHECK_FALSE(w.isVisible());
    }

    TEST_CASE("Change It says that another one runs, and gives way when somebody else tries things")
    {
        FakeFunctions src;
        src.busy_options();
        FunctionEditor e(src, src.rows[0]);
        e.show();
        child<QPushButton>(e, "try_lines")->click();
        src.tryEach({ { 0x19EE, { 0xEA } } });
        src.tried(FunctionEffect::Shows, 0.5); // the other window's answer
        src.rows[0].stand_in = 0x142;
        e.refresh();
        CHECK(child<QPushButton>(e, "try_lines")->isEnabled());
        CHECK(child<QPushButton>(e, "try_lines")->text() == "What Does Each Line Do?");
        e.close();
        CHECK(src.tries_stopped == 0);
    }
}
