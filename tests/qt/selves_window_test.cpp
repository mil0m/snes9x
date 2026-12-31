#include "doctest/doctest.h"
#include "SelvesWindow.hpp"
#include "UiKit.hpp"
#include "fake_control.h"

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

struct SelvesControl : FakeControl
{
    SelvesState state;
    std::string error;
    std::string castSelves(size_t who, bool more) override
    {
        call("selves " + std::to_string(who) + (more ? " more" : ""));
        if (!error.empty())
            return error;
        if (!more)
            state.found.clear(), state.gallery++;
        state.looking = true;
        return {};
    }
    void stopSelves() override { state.looking = false; }
    SelvesState selves() override { return state; }
    std::string castBecome(size_t i, bool keep) override
    {
        call("become " + std::to_string(i) + (keep ? " keep" : ""));
        if (!error.empty())
            return error;
        state.in++;
        return {};
    }
    std::string castWasBefore() override
    {
        state.in--;
        return {};
    }
    // 100 x 100, black, with a block of `red` near the lower right.
    void could(SelfTry idea, uint8_t red)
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
        state.found.push_back(std::make_shared<const SelfPicture>(SelfPicture{ idea, std::make_shared<const FunctionEffect>(e) }));
        state.tried += 5;
    }
};
} // namespace

TEST_SUITE("what else could it be (#130)")
{
    TEST_CASE("pictures of what changed come as they're found; one happens once, or is kept, and is taken back")
    {
        SelvesControl control;
        SelvesWindow w(control);
        w.look(2, "character 3");
        w.show();
        auto pictures = child<QListWidget>(w, "selves");
        auto once = child<QPushButton>(w, "once"), keep = child<QPushButton>(w, "keep"), undo = child<QPushButton>(w, "undo"), more = child<QPushButton>(w, "more");
        auto news = child<ui::StatusLine>(w, "news"), message = child<ui::StatusLine>(w, "message");
        CHECK(control.calls.back() == "selves 2");
        CHECK_FALSE(once->isEnabled());
        CHECK_FALSE(undo->isEnabled());
        CHECK(more->text() == "Stop");
        control.could({ SelfTry::Theirs, 0x21b, 0x31, 0x0a, 4 }, 200);
        control.could({ SelfTry::Step, 0x21c, 0x01, 0x02, 0 }, 90);
        w.refresh();
        REQUIRE(pictures->count() == 2);
        CHECK(news->text().contains("10 numbers tried, 2 different"));
        CHECK(pictures->item(0)->text() == "$0021B = $0A");
        CHECK(pictures->item(0)->toolTip().contains("as character 5 has it"));
        CHECK_FALSE(pictures->item(1)->toolTip().contains("as character"));
        // Cut to what changed: the block, a fifth of the whole picture, takes more than a fifth of the icon.
        auto icon = pictures->item(0)->icon().pixmap(144, 126).toImage();
        int red = 0;
        for (int x = 0; x < icon.width(); x++)
            red += icon.pixelColor(x, int(icon.height() * 0.8)).red() > 100;
        CHECK(red > icon.width() * 0.22);

        pictures->setCurrentRow(1);
        control.could({ SelfTry::Chance, 0x21d, 0x01, 0x77, 0 }, 60);
        w.refresh();
        CHECK(pictures->count() == 3);
        CHECK(pictures->currentRow() == 1);
        QApplication::processEvents();
        CHECK(ui::audit(&w).isEmpty());
        once->click();
        CHECK(control.calls.back() == "become 1");
        CHECK(undo->isEnabled());
        keep->click();
        CHECK(control.calls.back() == "become 1 keep");
        CHECK(message->text().contains("a rule in the recipe keeps it so"));
        undo->click(), undo->click();
        CHECK_FALSE(undo->isEnabled());

        more->click();
        CHECK_FALSE(control.state.looking);
        more->click();
        CHECK(control.calls.back() == "selves 2 more");
        CHECK(pictures->count() == 3);
        w.close();
        CHECK_FALSE(control.state.looking); // it doesn't go on unseen
    }

    TEST_CASE("says why it can't, and pictures of a game that's gone can't happen")
    {
        SelvesControl control;
        SelvesWindow w(control);
        control.error = "No game loaded";
        w.look(0, "you");
        w.show();
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("No game loaded"));
        control.error.clear();
        w.look(0, "you");
        control.could({ SelfTry::Step, 0x21c, 0x01, 0x02, 0 }, 90);
        w.refresh();
        child<QListWidget>(w, "selves")->setCurrentRow(0);
        control.state = { .gallery = control.state.gallery + 1 };
        auto calls = control.calls.size();
        child<QPushButton>(w, "once")->click();
        CHECK(control.calls.size() == calls);
        CHECK(child<QListWidget>(w, "selves")->count() == 0);
    }
}
