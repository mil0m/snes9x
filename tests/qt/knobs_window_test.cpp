#include "doctest/doctest.h"

#include "KnobsWindow.hpp"
#include "UiKit.hpp"
#include "fake_functions.h"

#include <QApplication>
#include <QCheckBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QTemporaryDir>

namespace
{
template <typename T>
T *child(QWidget &w, const char *name)
{
    auto c = dynamic_cast<T *>(w.findChild<QWidget *>(name));
    REQUIRE(c);
    return c;
}
bool until(const std::function<bool()> &done)
{
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 8000)
        QApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
}
} // namespace

TEST_SUITE("knobs (#126)")
{
    TEST_CASE("found ones come as they're found; turning one turns all of its table, in the game and the recipe")
    {
        QTemporaryDir tmp;
        FakeFunctions src;
        src.clean.assign(0x1000, 0), src.now = src.clean;
        auto put = [&](uint32_t at, std::initializer_list<uint8_t> bytes) {
            std::copy(bytes.begin(), bytes.end(), src.clean.begin() + at);
            src.now = src.clean;
        };
        put(0x100, { 0x80, 0x01 }), put(0x10A, { 0x80, 0xFE }), put(0x200, { 5 }), put(0x300, { 0xA9, 0x18 });
        KnobsWindow w(src);
        w.show();
        auto script = tmp.path() + "/knobs.sh";
        QFile out(script);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("#!/bin/sh\n" // <rom> <moment> --knobs <dir> --part k/n
                  "test -f \"$2\" || exit 1\necho 'progress 1 100'\n"
                  "case $6 in\n"
                  "0/3) echo 'knob {\"at\":256,\"width\":2,\"value\":384,\"data\":true,\"speed\":true,\"score\":0.9,\"where\":\"$83:8100\"}'\n"
                  "sleep 1; echo 'knob {\"at\":266,\"width\":2,\"value\":65152,\"data\":true,\"speed\":true,\"score\":0.9,\"where\":\"$83:810A\"}';;\n"
                  "1/3) echo 'knob {\"at\":512,\"width\":1,\"value\":5,\"data\":true,\"speed\":false,\"score\":0.9,\"where\":\"$83:8200\"}';;\n"
                  "2/3) echo 'knob {\"at\":769,\"width\":1,\"value\":24,\"data\":false,\"function\":752,\"speed\":true,\"score\":0.8,\"where\":\"$83:8300 LDA #$18\"}';;\n"
                  "esac\necho 'progress 100 100'\necho 'done     all'\n");
        out.close();
        QFile::setPermissions(script, QFile::permissions(script) | QFileDevice::ExeOwner);
        w.knobRunner()->setTool(script);
        auto news = child<ui::StatusLine>(w, "news");
        auto places = child<QCheckBox>(w, "places");
        CHECK(places->isHidden());
        CHECK(child<QLabel>(w, "none")->isVisible());
        child<QPushButton>(w, "find")->click();
        CHECK(child<QPushButton>(w, "find")->text() == "Stop");
        auto rows = [&] {
            std::vector<QSlider *> all;
            for (auto r : w.findChildren<QWidget *>("knob_row"))
                if (r->isVisible())
                    all.push_back(r->findChild<QSlider *>());
            std::sort(all.begin(), all.end(), [](auto a, auto b) { return a->accessibleName() < b->accessibleName(); });
            return all;
        };
        REQUIRE(until([&] { return w.knobRunner()->found().size() == 3; }));
        w.refresh();
        REQUIRE(rows().size() == 2); // the place is behind its checkbox
        CHECK(places->text().contains("the 1 that only say"));

        // Turned before the other half of its table is found: that one comes along.
        rows()[0]->setValue(4);
        REQUIRE(src.turned_to.size() == 1);
        REQUIRE(src.turned_to[0].size() == 1);
        CHECK(src.turned_to[0][0].value == std::vector<uint8_t>{ 0x00, 0x03 });
        REQUIRE(until([&] { return !w.knobRunner()->running(); }));
        w.refresh();
        CHECK(rows().size() == 2);
        REQUIRE(src.turned_to.back().size() == 2);
        CHECK(src.now[0x10B] == 0xFD); // twice as fast the other way
        CHECK(news->text().contains("300 numbers tried: 4 knobs, 4 of them new"));
        places->click();
        CHECK(rows().size() == 3);
        QApplication::processEvents();
        CHECK(ui::audit(&w).isEmpty());

        // In the code: its instruction goes along.
        auto code = rows()[1];
        CHECK(code->accessibleName().contains("LDA"));
        code->setValue(-4);
        CHECK(src.turned_to.back()[0].at == 0x300);
        CHECK(src.now[0x301] == 0);
        // Something else changed it: said, and where the slider was isn't claimed.
        src.now[0x301] = 99;
        w.refresh();
        bool said = false;
        for (auto l : w.findChildren<QLabel *>())
            said |= l->text() == "changed by something else";
        CHECK(said);
        // Taken out elsewhere (Back to Normal): the slider goes back.
        src.now = src.clean;
        w.refresh();
        CHECK(rows()[0]->value() == 0);
        rows()[0]->setValue(2);
        child<QPushButton>(w, "all_back")->click();
        CHECK(src.now == src.clean);
        // Back to Normal leaves the change in the recipe: it can still be taken out of it from here.
        rows()[0]->setValue(2);
        src.now = src.clean;
        w.refresh();
        CHECK(rows()[0]->value() == 0);
        CHECK(child<QPushButton>(w, "all_back")->isEnabled());
        child<QPushButton>(w, "all_back")->click();
        CHECK(src.kept_at.empty());
        CHECK_FALSE(child<QPushButton>(w, "all_back")->isEnabled());

        // Surprise Me: some are turned in one go, also of those behind the checkbox; again, and those go back. Yours stays.
        places->setChecked(false);
        rows()[0]->setValue(4);
        auto yours = src.kept_at;
        for (int i = 0; i < 20; i++)
        {
            size_t before = src.turned_to.size();
            child<QPushButton>(w, "surprise")->click();
            CHECK(src.turned_to.size() == before + 1);
            CHECK(rows()[0]->value() == 4);
            CHECK(src.kept_at.size() > yours.size());
            CHECK(rows().size() == (src.now[0x200] != 5 ? 3 : 2)); // one that's turned is shown
            CHECK(child<ui::StatusLine>(w, "message")->text().contains("turned"));
        }
        child<QPushButton>(w, "all_back")->click();
        CHECK(src.now == src.clean);
        CHECK(src.kept_at.empty());
        places->setChecked(true);

        // Found again, a speed this time: its row says so.
        auto as_speed = [&](bool speed) {
            auto k = *std::find_if(src.known.mine.begin(), src.known.mine.end(), [](const Knob &m) { return m.at == 0x200; });
            k.speed = speed;
            src.foundKnob(k, {});
            w.refresh();
            QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        };
        CHECK(places->isVisible());
        as_speed(true);
        CHECK_FALSE(places->isVisible());
        CHECK(rows().size() == 3);
        as_speed(false);
        CHECK(places->isVisible());
        src.turn_error = "another change there is in the way: put that back first";
        rows()[0]->setValue(1);
        CHECK(child<ui::StatusLine>(w, "message")->text().contains("in the way"));
        src.turn_error.clear();

        // A name, for all of a table's; and one out of the list, back where the game had it first.
        auto row_of = [&](QSlider *s) { return s->parentWidget(); };
        auto name = row_of(rows()[0])->findChild<QLineEdit *>("name");
        CHECK(name->text().isEmpty());
        CHECK(name->placeholderText() == "How fast something goes");
        name->setText(" walking speed ");
        emit name->editingFinished();
        auto walk = std::find_if(src.known.mine.begin(), src.known.mine.end(), [](const Knob &k) { return k.at == 0x100; });
        REQUIRE(walk != src.known.mine.end());
        CHECK(walk->name == "walking speed");
        size_t named = 0;
        for (auto &k : src.known.mine)
            named += k.name == "walking speed";
        CHECK(named == 2);
        w.refresh();
        CHECK(name->text() == "walking speed");
        src.known.others = { { "erik", { *walk } } }; // erik has it, by another name
        src.known.others[0].second[0].name = "run";
        w.refresh();
        bool his = false;
        for (auto l : w.findChildren<QLabel *>())
            his |= l->text().contains("run (erik)");
        CHECK(his);
        auto code_row = [&] {
            for (auto s : rows())
                if (s->accessibleName().contains("LDA"))
                    return s;
            return (QSlider *)nullptr;
        };
        code_row()->setValue(4);
        CHECK(src.now[0x301] == 48);
        for (auto b : row_of(code_row())->findChildren<QPushButton *>())
            if (b->objectName() != "back")
                b->click();
        QApplication::processEvents();
        CHECK(code_row() == nullptr);
        CHECK(src.now[0x301] == 24);
        CHECK(src.known.mine.size() == 3);

        // Opened again: they're there.
        KnobsWindow later(src);
        later.show();
        size_t there = 0;
        for (auto r : later.findChildren<QWidget *>("knob_row"))
            there += r->isVisible();
        CHECK(there == 1); // the place behind its checkbox

        // Another game: they're not its.
        src.game_key = "b";
        w.refresh();
        QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(rows().empty());
    }
}
