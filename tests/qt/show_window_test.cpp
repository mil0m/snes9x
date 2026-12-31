#include "doctest/doctest.h"
#include "ExploreRunner.hpp"
#include "ShowWindow.hpp"
#include "UiKit.hpp"
#include "fake_control.h"

#include <QApplication>
#include <QCheckBox>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>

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

Library::ExplorationEntry finds(const std::filesystem::path &dir, const char *moment, int n)
{
    Library::ExplorationEntry e;
    e.dir = dir;
    e.exploration.moment = moment;
    for (int i = 0; i < n; i++)
    {
        Candidate c;
        c.id = uint32_t(i);
        c.family = i % 2 ? Family::Code : Family::Ram;
        c.score.score = 3 - i * 0.2;
        c.what = "what " + std::to_string(i);
        c.moment_file = std::to_string(i) + ".s9xmoment";
        c.strip_file = std::to_string(i) + ".png";
        e.exploration.candidates.push_back(c);
    }
    return e;
}
} // namespace

TEST_CASE("The show (#135): one after another, rated as they play, taken over and gone on with")
{
    QTemporaryDir tmp;
    std::filesystem::path dir(tmp.path().toStdString());
    QImage strip(1556, 224, QImage::Format_RGB32);
    strip.fill(QColor(40, 120, 200));
    strip.save(tmp.path() + "/0.png");
    FakeControl control;
    control.running(1);
    control.exploration_list = { finds(dir, "the beach", 6) };
    ExploreRunner runner;
    runner.setTool("/nowhere"); // six are enough: it isn't asked
    ShowWindow w(control, runner);
    std::vector<bool> plays;
    w.onPlay = [&](bool on) { plays.push_back(on); };
    w.show();
    w.begin();
    auto heading = child<QLabel>(w, "show_heading");
    CHECK(control.calls.back() == "play 0.s9xmoment");
    CHECK(heading->text() == "what 0");
    CHECK(child<QLabel>(w, "show_strip")->isVisible());
    CHECK(plays == std::vector<bool>{ true });

    // It goes on by itself when one is over.
    control.s.moment_playing = true;
    control.s.moment_at = 5, control.s.moment_seconds = 10;
    w.refresh();
    CHECK(heading->text() == "what 0");
    if (auto shots = qgetenv("CORRUPT_SHOTS_DIR"); !shots.isEmpty())
        w.grab().save(QString::fromLocal8Bit(shots) + "/show.png");
    control.s.moment_playing = false;
    w.refresh();
    CHECK(control.calls.back() == "play 1.s9xmoment");
    control.s.moment_playing = true;

    // Good: it plays on. Again takes it back. Not a find: on to the next at once.
    child<QPushButton>(w, "show_good")->click();
    CHECK(heading->text() == "what 1");
    CHECK(rating_of(control.exploration_list[0].ratings["mikael"], 1)->good);
    CHECK(child<QPushButton>(w, "show_good")->text() == "Rated Good Find");
    child<QPushButton>(w, "show_good")->click();
    CHECK_FALSE(rating_of(control.exploration_list[0].ratings["mikael"], 1));
    child<QPushButton>(w, "show_not")->click();
    CHECK(heading->text() == "what 2");
    CHECK_FALSE(rating_of(control.exploration_list[0].ratings["mikael"], 1)->good);

    // Somebody presses a button on the pad: theirs, until Go On.
    control.s.moment_playing = false;
    control.s.takeovers = 1;
    size_t calls = control.calls.size();
    w.refresh();
    w.refresh();
    CHECK(control.calls.size() == calls);
    CHECK(heading->text() == "Yours from here");
    auto next = child<QPushButton>(w, "show_next");
    CHECK(next->text() == "Go On");
    next->click();
    CHECK(heading->text() == "what 3");
    CHECK(next->text() == "Next");

    // Back and forth, and kept.
    auto previous = child<QPushButton>(w, "show_previous");
    previous->click();
    CHECK(control.calls.back() == "play 2.s9xmoment");
    previous->click();
    CHECK(control.calls.back() == "play 1.s9xmoment");
    previous->click();
    CHECK(control.calls.back() == "play 0.s9xmoment");
    CHECK_FALSE(previous->isEnabled());
    child<QPushButton>(w, "show_keep")->click();
    CHECK(control.calls.back().rfind("keep explored", 0) == 0);
    CHECK(ui::audit(&w).isEmpty());

    control.s.moment_playing = true;
    w.refresh();
    w.close();
    CHECK(control.calls.back() == "stop moment");
    CHECK(plays == std::vector<bool>{ true, false });
}

TEST_CASE("The show (#135): nothing to show yet: it keeps a first moment, explores it, and starts when the first find comes")
{
    QTemporaryDir tmp;
    std::filesystem::path dir(tmp.path().toStdString());
    auto script = tmp.path() + "/fake-explore.sh";
    {
        QFile out(script);
        REQUIRE(out.open(QIODevice::WriteOnly));
        out.write("#!/bin/sh\necho \"progress 7 7 2 1.31\"\nsleep 5\n");
    }
    QFile::setPermissions(script, QFile::permissions(script) | QFileDevice::ExeOwner);
    FakeControl control;
    control.running(1);
    control.s.keep_seconds = 12;
    control.s.rom_file = "/tmp/pocky.sfc";
    ExploreRunner runner;
    runner.setTool(script);
    ShowWindow w(control, runner);
    w.show();
    w.begin();
    CHECK(control.calls.back() == "keep");
    CHECK(child<QLabel>(w, "show_heading")->text() == "Nothing to show yet");
    CHECK_FALSE(child<QPushButton>(w, "show_good")->isEnabled());
    CHECK_FALSE(runner.state().running);
    CHECK(ui::audit(&w).isEmpty());

    control.moment_list = { { dir / "a.s9xmoment", "Kept", "", "mikael", "2026-12-31 21:13:05", "", 12.0, {} } };
    for (int i = 0; i < 12; i++)
        w.refresh();
    CHECK(runner.state().running);
    CHECK(runner.state().moment == "Kept");
    CHECK(child<QLabel>(w, "show_search")->text().startsWith("Looking for more"));

    control.exploration_list = { finds(dir, "Kept", 1) };
    for (int i = 0; i < 12; i++)
        w.refresh();
    CHECK(control.calls.back() == "play 0.s9xmoment");
    CHECK(child<QLabel>(w, "show_heading")->text() == "what 0");

    // Another game is loaded: its show starts from nothing.
    control.s.game.sha256 = "another";
    control.exploration_list.clear();
    w.refresh();
    w.close(); // and the search it started stops
    QApplication::processEvents();
    CHECK(control.calls.back() == "play 0.s9xmoment");
}

TEST_CASE("The show (#135): no explorer to be found is said once")
{
    FakeControl control;
    control.running(1);
    control.moment_list = { { "/tmp/a.s9xmoment", "Kept", "", "mikael", "2026-12-31 21:13:05", "", 12.0, {} } };
    ExploreRunner runner;
    runner.setTool("/nowhere/at-all");
    ShowWindow w(control, runner);
    w.show();
    w.begin();
    QApplication::processEvents();
    for (int i = 0; i < 25; i++)
        w.refresh();
    CHECK(control.calls.empty());
    w.close();
}
