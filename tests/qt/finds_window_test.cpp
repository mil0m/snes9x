#include "doctest/doctest.h"
#include "FindsWindow.hpp"
#include "UiKit.hpp"

#include <QApplication>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>

using namespace corrupt;

namespace
{
template <typename T>
T *child(QWidget &w, const char *name)
{
    auto c = dynamic_cast<T *>(w.findChild<QWidget *>(name));
    REQUIRE_MESSAGE(c, name);
    return c;
}

struct Finds // what a page would give the window
{
    FindsState state;
    std::string error;
    std::vector<std::string> calls;
    FindsSource source(bool keeps = true)
    {
        FindsSource s;
        s.name = "finds_test";
        s.title = "What Else?", s.intro = "Something is tried.", s.tip = "What came of it", s.once_tip = "Once", s.undo_tip = "Back";
        s.keep_tip = keeps ? "Kept" : "";
        s.look = [this](bool more) {
            calls.push_back(more ? "look more" : "look");
            if (error.empty() && !more)
                state.found.clear(), state.gallery++;
            state.looking = error.empty();
            return error;
        };
        s.stop = [this] { state.looking = false; };
        s.state = [this] { return state; };
        s.pick = [this](size_t i, bool keep) {
            calls.push_back("pick " + std::to_string(i) + (keep ? " keep" : ""));
            state.in += error.empty();
            return error;
        };
        s.undo = [this] { return state.in--, std::string(); };
        return s;
    }
    // 100 x 100, black, with a block of `red` near the lower right.
    void could(const std::string &caption, uint8_t red)
    {
        FunctionEffect e;
        e.kind = FunctionEffect::Shows;
        e.apart = 0.04;
        e.with.w = e.without.w = 100, e.with.h = e.without.h = 100;
        e.with.rgb.assign(30000, 0);
        e.without = e.with;
        for (int y = 70; y < 90; y++)
            for (int x = 70; x < 90; x++)
                e.with.rgb[size_t(y * 100 + x) * 3] = red;
        state.found.push_back(std::make_shared<const FindPicture>(FindPicture{ caption, caption + " <b>", std::make_shared<const FunctionEffect>(e) }));
        state.tried += 5;
    }
};
} // namespace

TEST_SUITE("pictures to pick from (#130, #132)")
{
    TEST_CASE("pictures of what changed come as they're found; one happens once, or is kept, and is taken back")
    {
        Finds control;
        FindsWindow w(control.source());
        w.look("What else could character 3 be?");
        w.show();
        auto pictures = child<QListWidget>(w, "finds");
        auto once = child<QPushButton>(w, "once"), keep = child<QPushButton>(w, "keep"), undo = child<QPushButton>(w, "undo"), more = child<QPushButton>(w, "more");
        auto news = child<ui::StatusLine>(w, "news"), message = child<ui::StatusLine>(w, "message");
        CHECK(control.calls.back() == "look");
        CHECK(child<QLabel>(w, "finds_heading")->text().contains("character 3"));
        CHECK_FALSE(keep->isHidden());
        CHECK_FALSE(once->isEnabled());
        CHECK_FALSE(undo->isEnabled());
        CHECK(more->text() == "Stop");
        control.could("$0021B = $0A", 200);
        control.could("$0021C = $02", 90);
        w.refresh();
        REQUIRE(pictures->count() == 2);
        CHECK(news->text().contains("10 tried, 2 different"));
        CHECK(pictures->item(0)->text() == "$0021B = $0A");
        CHECK(pictures->item(0)->toolTip().contains("0A <b>"));
        // Cut to what changed: the block, a fifth of the whole picture, takes more than a fifth of the icon.
        auto icon = pictures->item(0)->icon().pixmap(144, 126).toImage();
        int red = 0;
        for (int x = 0; x < icon.width(); x++)
            red += icon.pixelColor(x, int(icon.height() * 0.8)).red() > 100;
        CHECK(red > icon.width() * 0.22);

        pictures->setCurrentRow(1);
        control.could("three", 60);
        w.refresh();
        CHECK(pictures->count() == 3);
        CHECK(pictures->currentRow() == 1);
        QApplication::processEvents();
        CHECK(ui::audit(&w).isEmpty());
        once->click();
        CHECK(control.calls.back() == "pick 1");
        CHECK(undo->isEnabled());
        keep->click();
        CHECK(control.calls.back() == "pick 1 keep");
        CHECK(message->text().contains("a rule in the recipe keeps it so"));
        undo->click(), undo->click();
        CHECK_FALSE(undo->isEnabled());

        more->click();
        CHECK_FALSE(control.state.looking);
        more->click();
        CHECK(control.calls.back() == "look more");
        CHECK(pictures->count() == 3);
        w.close();
        CHECK_FALSE(control.state.looking); // it doesn't go on unseen
    }

    TEST_CASE("says why it can't, and pictures of a game that's gone can't happen")
    {
        Finds control;
        FindsWindow w(control.source(false));
        CHECK(child<QPushButton>(w, "keep")->isHidden()); // it can only be done once
        control.error = "No game loaded";
        w.look("you");
        w.show();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("No game loaded"));
        control.error.clear();
        w.look("you");
        control.could("one", 90);
        w.refresh();
        child<QListWidget>(w, "finds")->setCurrentRow(0);
        control.state = { .gallery = control.state.gallery + 1 };
        auto calls = control.calls.size();
        child<QPushButton>(w, "once")->click();
        CHECK(control.calls.size() == calls);
        CHECK(child<QListWidget>(w, "finds")->count() == 0);
    }
}
