#include "doctest/doctest.h"

#include "UiKit.hpp"
#include "WhatIfWindow.hpp"
#include "fake_functions.h"

#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>

namespace
{
template <typename T>
T *child(QWidget &w, const char *name)
{
    auto c = dynamic_cast<T *>(w.findChild<QWidget *>(name));
    REQUIRE(c);
    return c;
}
} // namespace

TEST_SUITE("what could happen here (#117)")
{
    TEST_CASE("pictures come as they're found, one is picked, and the next ones are on top of it")
    {
        FakeFunctions src;
        WhatIfWindow w(src);
        w.show();
        auto pictures = child<QListWidget>(w, "pictures");
        auto news = child<ui::StatusLine>(w, "news"), message = child<ui::StatusLine>(w, "message");
        auto pick = child<QPushButton>(w, "pick"), undo = child<QPushButton>(w, "undo"), more = child<QPushButton>(w, "more"), again = child<QPushButton>(w, "again");
        auto in = child<QLabel>(w, "in");
        CHECK(src.what_if.looking);
        CHECK_FALSE(pick->isEnabled());
        CHECK_FALSE(undo->isEnabled());
        CHECK(in->isHidden());
        CHECK(more->text() == "Stop");
        src.could("in Jump, LDA #$04 became LDA #$01", 60);
        src.could("Walk <b> instead of Jump", 90);
        w.refresh();
        REQUIRE(pictures->count() == 2);
        CHECK(news->text().contains("10 changes tried, 2 different pictures"));
        CHECK(pictures->item(0)->toolTip().contains("became LDA #$01"));
        CHECK(pictures->item(1)->icon().pixmap(176, 154).toImage().pixelColor(80, 70).red() == 90);

        // One picked before the look is over; more coming doesn't unpick it.
        pictures->setCurrentRow(1);
        src.could("three", 120);
        w.refresh();
        CHECK(pictures->count() == 3);
        CHECK(pictures->currentRow() == 1);
        CHECK(child<QWidget>(w, "what_if_view")->isVisible());
        CHECK(child<QLabel>(w, "what_if_view_text")->text().contains("Walk &lt;b&gt;"));
        QApplication::processEvents();
        CHECK(ui::audit(&w).isEmpty());
        pick->click();
        CHECK(src.what_if_picked == std::vector<size_t>{ 1 });
        CHECK(pictures->count() == 0);
        CHECK_FALSE(pick->isEnabled());
        CHECK(in->text() == "In now: Walk <b> instead of Jump");
        CHECK(message->text().contains("on top of it now"));

        // Stopped, more of the same, and from the start.
        src.could("four", 30);
        w.refresh();
        more->click();
        CHECK_FALSE(src.what_if.looking);
        CHECK(more->text() == "Show More");
        CHECK(news->text().contains("1 different pictures"));
        more->click();
        CHECK(src.what_if.looking);
        CHECK(pictures->count() == 1);
        again->click();
        CHECK(pictures->count() == 0);

        undo->click();
        CHECK(in->isHidden());
        CHECK_FALSE(undo->isEnabled());
        w.close();
        CHECK_FALSE(src.what_if.looking); // it doesn't go on unseen
    }

    TEST_CASE("about one of the characters, then about anything again (#131)")
    {
        FakeFunctions src;
        WhatIfWindow w(src);
        w.open(2);
        auto heading = child<QLabel>(w, "heading");
        CHECK(src.what_if.looking);
        CHECK(heading->text() == "What could character 3 do?");
        src.could("one", 60);
        w.refresh();
        CHECK(child<QListWidget>(w, "pictures")->count() == 1);
        w.open(0); // another one, while it's open
        CHECK(heading->text() == "What could character 1 do?");
        CHECK(src.what_if.looking);
        CHECK(child<QListWidget>(w, "pictures")->count() == 0);
        w.open({});
        CHECK(heading->text() == "What could happen here?");
        CHECK(src.what_if.looking);
        src.could("two", 60);
        w.refresh();
        w.open({}); // it is, already
        CHECK(child<QListWidget>(w, "pictures")->count() == 1);
        src.what_if_error = "they are gone from the list: look again";
        w.open(7);
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("gone from the list"));
    }

    TEST_CASE("says why it can't, and why it stopped")
    {
        FakeFunctions src;
        src.what_if_error = "no game loaded";
        WhatIfWindow w(src);
        w.show();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("no game loaded"));
        src.what_if_error.clear();
        child<QPushButton>(w, "again")->click();
        CHECK(child<ui::StatusLine>(w, "message")->isHidden());
        src.could("one", 60);
        w.refresh();
        child<QListWidget>(w, "pictures")->setCurrentRow(0);
        src.what_if_error = "something else changes that code now";
        child<QPushButton>(w, "pick")->click();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("something else changes that code now"));
        CHECK(child<QListWidget>(w, "pictures")->count() == 1);
        src.what_if.looking = false, src.what_if.news = "Stopped: another recipe is open now.";
        w.refresh();
        CHECK(child<ui::StatusLine>(w, "news")->text() == "Stopped: another recipe is open now.");
        // Another game: its pictures go, and what was picked from them can't be.
        src.what_if = { .gallery = src.what_if.gallery + 1 };
        src.what_if_error.clear();
        child<QPushButton>(w, "pick")->click();
        CHECK(src.what_if_picked.empty());
        CHECK(child<QListWidget>(w, "pictures")->count() == 0);
    }
}
