#include "doctest/doctest.h"
#include "CastPage.hpp"
#include "FindsWindow.hpp"
#include "CastStage.hpp"
#include "UiKit.hpp"
#include "fake_control.h"

#include <QListWidget>
#include <QDialog>
#include <QDir>
#include <QPushButton>
#include <QSlider>
#include <QTableWidget>
#include <QApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>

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

void mouse(QWidget *w, QEvent::Type type, QPoint at)
{
    bool move = type == QEvent::MouseMove, up = type == QEvent::MouseButtonRelease;
    QMouseEvent e(type, QPointF(at), w->mapToGlobal(QPointF(at)), move ? Qt::NoButton : Qt::LeftButton, up ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(w, &e);
}
void wait(int ms)
{
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < ms)
        QApplication::processEvents(QEventLoop::AllEvents, 5);
}

CastLook someone(uint32_t x, uint32_t y, bool you, int sprites, uint8_t colour)
{
    CastLook c;
    c.you = you;
    c.sprites = sprites;
    c.picture.w = 16, c.picture.h = 24;
    for (int i = 0; i < 16 * 24; i++)
        for (uint8_t v : { colour, uint8_t(i * 3), uint8_t(255 - colour) })
            c.picture.rgb.push_back(v);
    c.x = { { x, 1, false, true, {} } };
    c.y = { { y, 1, true, !you, {} } };
    return c;
}

struct CastControl : FakeControl
{
    CastState state;
    CastState castState() override { return state; }
    std::string castLook() override
    {
        call("cast look");
        state.looking = true;
        state.done = 0.4;
        return {};
    }
    std::string castDo(size_t who, CastDo what) override
    {
        call("cast do " + std::to_string(who) + " " + std::to_string(int(what)));
        return {};
    }
    CastScene scene;
    CastScene castScene() override { return scene; }
    std::string grab_error;
    std::string castGrab(size_t who) override
    {
        call("grab " + std::to_string(who));
        return grab_error;
    }
    double dx = 0, dy = 0, vx = 0, vy = 0;
    void castDrag(double x, double y) override { dx = x, dy = y; }
    void castDrop(double x, double y) override
    {
        call("drop");
        vx = x, vy = y;
    }
    void found(std::vector<CastLook> cast, const std::string &news = {})
    {
        state.cast = std::move(cast);
        state.looking = false;
        state.looks++;
        state.news = news;
    }
};
} // namespace

TEST_SUITE("cast page (#104)")
{
    TEST_CASE("looks, shows how far it is, then who was found; somebody else is picked and can be made to do things")
    {
        CastControl control;
        CastPage page(control);
        auto look = child<QPushButton>(page, "cast_look");
        auto table = child<QTableWidget>(page, "cast");
        auto count = static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_count"));
        auto message = static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_message"));
        auto mirrors = child<QPushButton>(page, "cast_mirrors"), still = child<QPushButton>(page, "cast_still");
        CHECK(look->isEnabled());
        CHECK_FALSE(mirrors->isEnabled());
        CHECK(ui::audit(&page).isEmpty());

        look->click();
        CHECK(control.calls.back() == "cast look");
        CHECK_FALSE(look->isEnabled());
        CHECK(count->text().contains("40%"));

        control.found({ someone(0x111, 0x114, true, 4, 200), someone(0x211, 0x214, false, 3, 90) });
        page.refresh(control.status());
        CHECK(look->isEnabled());
        REQUIRE(table->rowCount() == 2);
        CHECK(table->item(0, 1)->text().contains("You"));
        CHECK(table->item(1, 1)->text().contains("Character 2"));
        CHECK(table->item(1, 2)->text().contains("0x00211"));
        CHECK(table->item(0, 2)->text().contains("less sure"));
        CHECK(table->currentRow() == 1);
        REQUIRE(mirrors->isEnabled());
        mirrors->click();
        CHECK(control.calls.back() == "cast do 1 1");
        CHECK(message->text().contains("mirror"));
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
        {
            QDir().mkpath(dir);
            page.resize(860, 620);
            page.grab().save(QString("%1/cast-page.png").arg(dir));
        }

        table->selectRow(0); // you: nothing to copy, but you can be held
        CHECK_FALSE(mirrors->isEnabled());
        CHECK(still->isEnabled());

        std::optional<Rule> made;
        page.makeRule = [&](const Rule &r) { made = r; };
        child<QPushButton>(page, "cast_follow")->click();
        REQUIRE(made);
        CHECK(made->op.from->first == 0x111);
        std::pair<uint32_t, uint32_t> at{};
        page.onShowInMemory = [&](uint32_t a, uint32_t b) { at = { a, b }; };
        child<QPushButton>(page, "cast_show")->click();
        CHECK(at == std::pair<uint32_t, uint32_t>{ 0x111, 0x111 });
        CHECK(ui::audit(&page).isEmpty());
    }

    TEST_CASE("one is picked up in the picture, dragged and thrown (#129)")
    {
        CastControl control;
        CastPage page(control);
        bool plays = false;
        page.onPlay = [&](bool on) { plays = on; };
        auto stage = dynamic_cast<CastStage *>(child<QWidget>(page, "cast_stage"));
        REQUIRE(stage);
        CHECK(stage->isHidden()); // nobody yet
        control.scene.screen.w = 256, control.scene.screen.h = 224;
        control.scene.screen.rgb.assign(256 * 224 * 3, 90);
        control.scene.spots = { { 40, 50, 56, 74, true }, { 150, 100, 166, 124, true } };
        control.found({ someone(0x111, 0x114, true, 4, 200), someone(0x211, 0x214, false, 3, 90) });
        page.resize(900, 620);
        static_cast<QWidget &>(page).show();
        page.refresh(control.status());
        QApplication::processEvents();
        REQUIRE_FALSE(stage->isHidden());
        CHECK(ui::audit(&page).isEmpty());
        auto at = stage->boxOf(0).center().toPoint();
        double scale = stage->boxOf(0).width() / 16;
        mouse(stage, QEvent::MouseButtonPress, at);
        CHECK(control.calls.back() == "grab 0");
        CHECK(stage->held() == 0);
        CHECK(child<QTableWidget>(page, "cast")->currentRow() == 0); // picked in the list too
        mouse(stage, QEvent::MouseMove, at + QPoint(int(20 * scale), int(10 * scale)));
        CHECK(control.dx == doctest::Approx(20).epsilon(0.1));
        CHECK(control.dy == doctest::Approx(10).epsilon(0.1));
        wait(50);
        CHECK(plays);
        if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
            page.grab().save(QString("%1/cast-stage.png").arg(dir));
        wait(20);
        mouse(stage, QEvent::MouseMove, at + QPoint(int(40 * scale), int(10 * scale)));
        mouse(stage, QEvent::MouseButtonRelease, at + QPoint(int(40 * scale), int(10 * scale)));
        CHECK(control.calls.back() == "drop");
        CHECK(control.vx > 0);
        CHECK(stage->held() == -1);
        // Held still before letting go: put down, not thrown.
        mouse(stage, QEvent::MouseButtonPress, at);
        mouse(stage, QEvent::MouseMove, at + QPoint(30, 0));
        wait(180);
        mouse(stage, QEvent::MouseButtonRelease, at + QPoint(30, 0));
        CHECK(control.vx == 0);
        // The arrow keys move the one picked; empty ground is nobody; one that can't be taken isn't.
        size_t calls = control.calls.size();
        QKeyEvent left(QEvent::KeyPress, Qt::Key_Left, Qt::NoModifier);
        QApplication::sendEvent(stage, &left);
        CHECK(control.dx == -8);
        CHECK(control.calls.size() == calls + 2);
        CHECK(plays); // for a moment, though the mouse isn't here
        wait(600);
        CHECK_FALSE(plays);
        mouse(stage, QEvent::MouseButtonPress, stage->boxOf(0).topLeft().toPoint() - QPoint(12, 12));
        CHECK(stage->held() == -1);
        control.grab_error = "A kept moment is playing";
        mouse(stage, QEvent::MouseButtonPress, at);
        CHECK(stage->held() == -1);
        CHECK(static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_message"))->text().contains("playing"));
        page.hide();
        CHECK_FALSE(plays);
    }

    TEST_CASE("it isn't known which one is you, or nobody was found: said, and nothing that needs you")
    {
        CastControl control;
        CastPage page(control);
        control.found({ someone(0x211, 0x214, false, 3, 90) }, "None of them moved with the d-pad");
        page.refresh(control.status());
        CHECK_FALSE(child<QPushButton>(page, "cast_steps")->isEnabled());
        CHECK(child<QPushButton>(page, "cast_trembles")->isEnabled());
        CHECK(static_cast<ui::StatusLine *>(child<QWidget>(page, "cast_count"))->text().contains("None of them"));
        control.found({}, "Nobody found");
        page.refresh(control.status());
        CHECK(child<QTableWidget>(page, "cast")->rowCount() == 0);
        CHECK_FALSE(child<QPushButton>(page, "cast_trembles")->isEnabled());
        control.s.game_loaded = false;
        page.refresh(control.status());
        CHECK_FALSE(child<QPushButton>(page, "cast_look")->isEnabled());
    }

    TEST_CASE("drawn as others (#137): needs a game, not that anybody was found; the window looks, puts one in and takes it back")
    {
        struct Looks : CastControl
        {
            int in = 0, asked = 0;
            std::string findLooks(Lens, bool) override { return asked++, std::string(); }
            FindsState looks(Lens) override
            {
                FindsState st;
                st.gallery = 1;
                FunctionEffect e;
                e.kind = FunctionEffect::Shows;
                e.with.w = e.without.w = 64, e.with.h = e.without.h = 64;
                e.with.rgb.assign(64 * 64 * 3, 200), e.without.rgb.assign(64 * 64 * 3, 0);
                st.found.push_back(std::make_shared<const FindPicture>(FindPicture{ "sprites from 5.7 KB further on", "sprites from 5.7 KB further on", std::make_shared<const FunctionEffect>(e) }));
                st.in = size_t(in);
                return st;
            }
            std::string lookLike(Lens, size_t) override { return in++, std::string(); }
            std::string lookBack(Lens) override { return in--, std::string(); }
        } control;
        control.running(1);
        CastPage page(control);
        static_cast<QWidget &>(page).show();
        page.refresh(control.status());
        auto button = child<QPushButton>(page, "cast_looks");
        CHECK(button->isEnabled());
        button->click();
        CHECK(control.asked == 1);
        auto w = page.findChild<QDialog *>("looks_window");
        REQUIRE(w);
        CHECK(w->isVisible());
        CHECK(child<QPushButton>(*w, "once")->text() == "Draw It Like This");
        CHECK_FALSE(child<QPushButton>(*w, "keep")->isVisible());
        child<QListWidget>(*w, "finds")->setCurrentRow(0);
        child<QPushButton>(*w, "once")->click();
        CHECK(control.in == 1);
        child<QPushButton>(*w, "undo")->click();
        CHECK(control.in == 0);
        CHECK(ui::audit(w).isEmpty());
        w->close();
        control.s.game_loaded = false;
        page.refresh(control.status());
        CHECK_FALSE(button->isEnabled());
    }
}

TEST_CASE("one sum's slider (#141) turns the last one picked, and stands where that is")
{
    struct Turned : CastControl
    {
        std::optional<int> off;
        std::vector<int> asked;
        FindsState looks(Lens) override
        {
            FindsState s;
            s.off = off;
            return s;
        }
        std::string turnSum(int to, bool done) override
        {
            asked.push_back(to);
            strokes += done;
            off = to;
            return {};
        }
        int strokes = 0;
    } control;
    std::unique_ptr<FindsWindow> w(oneSumWindow(control, nullptr));
    auto slider = child<QSlider>(*w, "turn");
    auto now = child<QLabel>(*w, "turn_now");
    CHECK_FALSE(slider->isEnabled()); // nothing picked
    control.off = 8;
    w->refresh();
    CHECK(slider->isEnabled());
    CHECK(slider->value() == 8);
    CHECK(control.asked.empty()); // showing it isn't turning it
    CHECK(now->text() == "8 too high");
    slider->setValue(-20);
    CHECK(control.asked == std::vector<int>{ -20 });
    CHECK(now->text() == "20 too low");
    slider->setValue(0);
    CHECK(now->text() == "right");
    // A drag is one stroke, however many amounts it goes by.
    control.strokes = 0;
    slider->setSliderDown(true);
    for (int off = 1; off < 30; off++)
        slider->setValue(off);
    CHECK(control.strokes == 0);
    slider->setSliderDown(false);
    CHECK(control.strokes == 1);
    CHECK(control.off == 29);
    CHECK(ui::audit(w.get()).isEmpty());
    std::unique_ptr<FindsWindow> many(wornWindow(control, nullptr));
    CHECK(many->findChild<QSlider *>("turn") == nullptr);
}

TEST_CASE("the worn processor's window (#138) asks about the processor, not the pictures")
{
    struct Worn : CastControl
    {
        std::vector<Lens> asked;
        std::string findLooks(Lens lens, bool) override { return asked.push_back(lens), std::string(); }
        FindsState looks(Lens lens) override { return asked.push_back(lens), FindsState{}; }
        void stopLooks(Lens lens) override { asked.push_back(lens); }
    } control;
    for (Lens lens : { Lens::Worn, Lens::OneSum })
    {
    control.asked.clear();
    std::unique_ptr<FindsWindow> w(lens == Lens::Worn ? wornWindow(control, nullptr) : oneSumWindow(control, nullptr));
    w->look("Which places go wrong?");
    static_cast<QWidget &>(*w).show();
    w->close();
    CHECK(control.asked.size() > 2);
    CHECK(std::count(control.asked.begin(), control.asked.end(), lens) == long(control.asked.size()));
    CHECK(child<QPushButton>(*w, "once")->text() == "Use This One");
    CHECK(ui::audit(w.get()).isEmpty());
    }
}
