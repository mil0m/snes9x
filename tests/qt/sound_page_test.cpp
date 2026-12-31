#include "doctest/doctest.h"
#include "RecipeActions.hpp"
#include "RuleEditor.hpp"
#include "SoundPage.hpp"
#include "UiKit.hpp"
#include "Workshop.hpp"
#include "WorkshopPages.hpp"
#include "corrupt/rule_text.h"
#include "fake_control.h"
#include "fake_functions.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QWheelEvent>

using namespace corrupt;

namespace
{
template <typename W>
W *child(QWidget &w, const QString &name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name.toStdString());
    return c;
}

struct Desk
{
    FakeControl control;
    SoundPage page{ control };
    std::vector<Rule> made;

    Desk()
    {
        control.sound_state.instruments = 12;
        control.sound_state.playing.echo = true;
        control.sound_state.playing.voices[0] = { 80, 4, 4, false };
        control.sound_state.playing.voices[1] = { 50, 7, 3, false };
        control.sound_state.playing.voices[2] = { 30, 1, 1, true };
        page.makeRule = [this](const Rule &r) { made.push_back(r); };
        page.resize(820, 1100);
        page.show();
        page.refresh(control.status());
    }
    QSlider *slider(int offset) { return child<QSlider>(page, QString("sound_%1").arg(offset)); }
    QString words(int offset) { return child<QLabel>(page, QString("sound_value_%1").arg(offset))->text(); }
    QString status() { return static_cast<ui::StatusLine *>(child<QWidget>(page, "sound_status"))->text(); }
    void click(const QString &name) { child<QPushButton>(page, name)->click(); }
    void shot(const QString &name)
    {
        QApplication::processEvents();
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        {
            QDir().mkpath(dir);
            page.grab().save(QString("%1/%2.png").arg(QString::fromLocal8Bit(dir), name));
        }
    }
};
void valid(const Rule &r)
{
    CAPTURE(r.name);
    CHECK_FALSE(validate_rule(r, SizedMemory()));
}
} // namespace

TEST_SUITE("sound page (#93)")
{
    TEST_CASE("every setting has its control, each with a tooltip and a value in words")
    {
        Desk d;
        CHECK(ui::audit(&d.page).isEmpty());
        for (uint32_t i = 0; i < kSoundBytes; i++)
        {
            CAPTURE(sound_settings()[i].name);
            bool somewhere = d.page.findChild<QWidget *>(QString("sound_%1").arg(i)) ||
                             d.page.findChild<QWidget *>(QString("sound_%1_2").arg(i)) || i == sound::Silenced; // On and Only
            CHECK(somewhere);
        }
        CHECK(d.words(sound::Pitch).isEmpty()); // at rest it says nothing
        CHECK(d.slider(sound::Pitch)->accessibleDescription() == "as the game set it");
        CHECK(d.status() == "As the game plays it.");
        CHECK_FALSE(child<QPushButton>(d.page, "sound_back")->isEnabled());
        CHECK_FALSE(child<QPushButton>(d.page, "sound_undo")->isEnabled());
        d.shot("sound-page");
    }

    TEST_CASE("a slider is heard as it moves, is one change when let go, and says its value")
    {
        Desk d;
        auto pitch = d.slider(sound::Pitch);
        CHECK(pitch->minimum() == -127);
        CHECK(pitch->maximum() == 127);
        pitch->setSliderDown(true);
        pitch->setValue(-8);
        pitch->setValue(-12);
        CHECK(d.control.calls.back() == "sound 0 244 ...");
        CHECK(d.words(sound::Pitch) == "1.5 semitones down");
        pitch->setSliderDown(false);
        CHECK(d.control.calls.back() == "sound 0 244");
        CHECK(d.control.sound_steps.size() == 1);
        CHECK(d.status() == "1 setting changed.");
        // With the keyboard each step is a change.
        d.slider(sound::EchoTime)->setValue(5);
        CHECK(d.control.calls.back() == "sound 38 5");
        CHECK(d.words(sound::EchoTime) == "after 80 ms");
        CHECK(d.slider(sound::EchoTime)->maximum() == 15);
        d.click("sound_undo");
        CHECK(d.words(sound::EchoTime).isEmpty());
        CHECK(d.slider(sound::EchoTime)->value() == 0);
        d.click("sound_back_0");
        CHECK(pitch->value() == 0);
        CHECK_FALSE(child<QPushButton>(d.page, "sound_back_0")->isVisible());
        d.click("sound_undo");
        CHECK(pitch->value() == -12);
        d.click("sound_back");
        CHECK(d.control.calls.back() == "sound back");
        CHECK(pitch->value() == 0);
        CHECK(d.status() == "As the game plays it.");
    }

    TEST_CASE("voices: what they play, On, Only and back, pitch and instrument")
    {
        Desk d;
        CHECK(child<QLabel>(d.page, "sound_playing_1")->text() == "sound 4");
        CHECK(child<QLabel>(d.page, "sound_playing_2")->text() == "sound 7");
        CHECK(child<QLabel>(d.page, "sound_playing_2")->toolTip().contains("asked for sound 3"));
        CHECK(child<QLabel>(d.page, "sound_playing_3")->text() == "noise");
        CHECK(child<QLabel>(d.page, "sound_playing_8")->text().isEmpty());

        auto on3 = child<QCheckBox>(d.page, "sound_on_3"), only1 = child<QCheckBox>(d.page, "sound_only_1"),
             only2 = child<QCheckBox>(d.page, "sound_only_2"), on1 = child<QCheckBox>(d.page, "sound_on_1");
        CHECK(on3->isChecked());
        on3->click();
        CHECK(d.control.sound_state.now[sound::Silenced] == 4);
        only1->click();
        CHECK(d.control.sound_state.now[sound::Silenced] == 0xFE);
        CHECK(on1->isChecked());
        CHECK_FALSE(child<QCheckBox>(d.page, "sound_on_2")->isChecked());
        only2->click(); // moves on
        CHECK(d.control.sound_state.now[sound::Silenced] == 0xFD);
        CHECK_FALSE(only1->isChecked());
        only2->click(); // and what was silenced before is again
        CHECK(d.control.sound_state.now[sound::Silenced] == 4);
        CHECK_FALSE(on3->isChecked());

        auto other = child<QSpinBox>(d.page, QString("sound_%1").arg(sound::Voice1Instrument));
        CHECK(other->text() == "Its own");
        CHECK(other->maximum() == 11); // twelve loaded: the twelfth on is its own again
        other->setValue(3);
        d.slider(sound::Voice1Pitch)->setValue(16);
        CHECK(other->text() == "+3");
        CHECK(d.words(sound::Voice1Pitch) == "2 semitones up");
        size_t steps = d.control.sound_steps.size();
        d.click("sound_voice_back_1");
        CHECK(d.control.sound_state.now[sound::Voice1Pitch] == 0);
        CHECK(d.control.sound_state.now[sound::Voice1Instrument] == 0);
        CHECK(d.control.sound_steps.size() == steps + 1); // one Undo

        CHECK_FALSE(child<QCheckBox>(d.page, "sound_32_1")->isEnabled()); // voice 1 has none before it
        child<QCheckBox>(d.page, "sound_32_3")->click();
        child<QCheckBox>(d.page, "sound_32_4")->click();
        CHECK(d.control.sound_state.now[sound::BentByNeighbour] == 12);
    }

    TEST_CASE("choices, a greyed setting that says why, and a game without an echo")
    {
        Desk d;
        auto sides = child<QComboBox>(d.page, "sound_5");
        CHECK(sides->count() == 4);
        CHECK(sides->itemText(0) == "As the game set it");
        sides->setCurrentIndex(1);
        CHECK(d.control.calls.back() == "sound 5 1");

        auto speed = d.slider(sound::WobbleSpeed);
        CHECK_FALSE(speed->isEnabled());
        CHECK(speed->toolTip().contains("Greyed"));
        d.slider(sound::WobbleAmount)->setValue(20);
        CHECK(speed->isEnabled());
        CHECK_FALSE(speed->toolTip().contains("Greyed"));

        auto note = child<QLabel>(d.page, "sound_echo_note");
        CHECK_FALSE(note->isVisible());
        d.control.sound_state.playing.echo = false;
        d.page.look();
        CHECK(note->isVisible());
        d.slider(sound::EchoLoudness)->setValue(90);
        CHECK_FALSE(note->isVisible());
    }

    TEST_CASE("it says when you'd hear nothing, and what the recipe brings back")
    {
        Desk d;
        d.control.sound_state.muted = true;
        d.page.look();
        CHECK(d.status().contains("the app's sound is off"));
        d.shot("sound-page-muted");
        d.control.sound_state.muted = false;
        d.control.s.paused = true;
        d.page.refresh(d.control.status());
        CHECK(d.status().startsWith("Paused"));
        d.control.s.paused = false;
        d.control.s.back_to_normal = true;
        d.control.sound_state.kept[sound::Pitch] = d.control.sound_state.kept[sound::Robot] = true;
        d.page.refresh(d.control.status());
        CHECK(d.status() == "Back to normal. The recipe's 2 settings come back when you press Corrupt.");
        CHECK(child<QPushButton>(d.page, "sound_back")->isEnabled()); // takes them out of the recipe
        d.control.s.game_loaded = false;
        d.page.refresh(d.control.status());
        CHECK(d.status() == "Load a game to change its sound.");
        CHECK_FALSE(d.slider(sound::Pitch)->isEnabled());
        d.shot("sound-page-no-game");
    }

    TEST_CASE("a rule moves the slider and says so, and doesn't count as a change made here")
    {
        Desk d;
        d.control.sound_state.now[sound::Pitch] = 24;
        d.control.sound_state.ruled[sound::Pitch] = true;
        d.control.sound_state.ruled[sound::Robot] = true;
        size_t calls = d.control.calls.size();
        d.page.look();
        CHECK(d.slider(sound::Pitch)->value() == 24);
        CHECK(d.words(sound::Pitch) == "3 semitones up (a rule)");
        CHECK(d.words(sound::Robot) == "a rule moves this");
        CHECK(d.control.calls.size() == calls);
        d.control.sound_state.now[sound::Muffled] = 120;
        d.control.sound_state.now[sound::Voice1Pitch + 2] = 236;
        d.control.sound_state.now[sound::EchoLoudness] = 90;
        d.control.sound_state.now[sound::AsNoise] = 6;
        d.page.look();
        d.shot("sound-page-changed");
    }

    TEST_CASE("a rule from a setting starts from what is set")
    {
        Desk d;
        d.click("sound_rule_0");
        REQUIRE(d.made.size() == 1);
        CHECK(d.made[0].region == "Whole sound: pitch");
        CHECK(d.made[0].op.min == -32);
        CHECK(d.made[0].op.max == 32);
        d.slider(sound::Pitch)->setValue(-20);
        d.click("sound_rule_0");
        CHECK(d.made[1].op.min == -20);
        CHECK(d.made[1].op.max == 0);
        CHECK(describe_op(d.made[1]) == "random, 2.5 semitones down to as the game set it");
        child<QCheckBox>(d.page, "sound_30_3")->click();
        d.click("sound_rule_30");
        CHECK(d.made[2].op.type == OpType::Fill);
        CHECK(describe_op(d.made[2]) == "set to voice 3");
        auto off = SoundPage::voiceSwitchRule(4);
        CHECK(off.op.mask == 16);
        valid(off);
        for (auto &r : d.made)
            valid(r);
    }

    TEST_CASE("the wheel scrolls the page unless the control was clicked first")
    {
        Desk d;
        auto pitch = d.slider(sound::Pitch);
        pitch->clearFocus();
        QWheelEvent wheel(QPointF(5, 5), pitch->mapToGlobal(QPointF(5, 5)), QPoint(0, 0), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(pitch, &wheel);
        CHECK(pitch->value() == 0);
    }

    TEST_CASE("the Workshop: a page of its own with a note, and its rules go through the editor into the recipe")
    {
        FakeControl control;
        control.running(1);
        control.s.sound_set = 3;
        CHECK(sidebar_notes(control.status(), 0, false)[size_t(WorkshopPage::Sound)].text == "3 set");
        RecipeActions actions(control, nullptr, {});
        QString title;
        actions.editor = [&](const Rule &r, const QString &t) -> std::optional<Rule> {
            title = t;
            return r;
        };
        FakeFunctions functions;
        EmptySurvivors survivors;
        EmptyMemory memory;
        Workshop workshop(control, actions, functions, survivors, memory);
        workshop.showPage(WorkshopPage::Sound);
        CHECK(workshop.soundPage()->isVisible());
        child<QPushButton>(workshop, "sound_rule_10")->click();
        CHECK(control.calls.back() == "add rule robot");
        CHECK(title == "Add Rule");
        CHECK(ui::audit(&workshop).isEmpty());
        QApplication::processEvents();
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            workshop.grab().save(QString("%1/sound-workshop.png").arg(QString::fromLocal8Bit(dir)));
    }
}

TEST_SUITE("the rule editor on a chip (#93)")
{
    struct Edited
    {
        SizedMemory sizes;
        RuleEditor e;
        QComboBox *memory, *setting;
        explicit Edited(const Rule &r = default_rule()) : e(r, {}, sizes)
        {
            memory = child<QComboBox>(e, "target");
            setting = child<QComboBox>(e, "region");
            e.show();
        }
        void pickMemory(const char *name)
        {
            memory->setCurrentIndex(memory->findData(name));
            emit memory->activated(memory->currentIndex());
        }
        void pick(const char *name)
        {
            setting->setCurrentIndex(setting->findData(QString(name)));
            emit setting->activated(setting->currentIndex());
        }
        bool sees(const char *name) { return child<QWidget>(e, name)->isVisible(); }
        void shot(const char *name)
        {
            QApplication::processEvents();
            if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
                e.grab().save(QString("%1/%2.png").arg(QString::fromLocal8Bit(dir), name));
        }
    };

    TEST_CASE("sound: settings under headings, no address rows, values in words, below 0")
    {
        Edited d;
        d.pickMemory("sound");
        auto view = qobject_cast<QListView *>(d.setting->view());
        CHECK(d.setting->itemText(0) == "Any of them, by number");
        CHECK(d.sees("first"));
        CHECK_FALSE(d.sees("shape"));
        CHECK_FALSE(d.sees("bits"));
        CHECK_FALSE(d.sees("test_first"));
        CHECK_FALSE(d.sees("avoid_hot"));
        CHECK(d.sees("count"));
        // Only this chip's, and the headings can't be picked.
        CHECK(view->isRowHidden(d.setting->findData("Lean")));
        int heading = d.setting->findText("Echo");
        REQUIRE(heading > 0);
        CHECK_FALSE(view->isRowHidden(heading));
        CHECK_FALSE(qobject_cast<QStandardItemModel *>(d.setting->model())->item(heading)->isSelectable());

        d.pick("Whole sound: pitch");
        CHECK(d.e.error().isEmpty());
        CHECK_FALSE(d.sees("first"));
        CHECK_FALSE(d.sees("count"));
        CHECK_FALSE(d.sees("pick"));
        auto lowest = child<QSpinBox>(d.e, "random_min"), highest = child<QSpinBox>(d.e, "random_max");
        CHECK(lowest->value() == -32);
        CHECK(highest->value() == 32);
        auto words = child<QLabel>(d.e, "random_words");
        CHECK(words->isVisible());
        CHECK(words->text() == "From: 4 semitones down. To: 4 semitones up.");
        lowest->setValue(-8);
        CHECK(words->text().startsWith("From: 1 semitone down."));
        CHECK(d.e.rule().op.min == -8);
        CHECK(d.e.rule().count == 1);
        CHECK(ui::audit(&d.e).isEmpty());
        d.shot("rule-editor-sound");
        // No gap under a short page, and the summary's lines are clear of what is above them.
        auto area = child<QWidget>(d.e, "sections"), summary = child<QWidget>(d.e, "summary");
        CHECK(area->geometry().bottom() < summary->y());
        auto page = child<QWidget>(d.e, "op_pages");
        CHECK(page->height() - words->geometry().bottom() < 2 * words->fontMetrics().height());

        // A one-way setting starts at 0 again; Fill says its value too.
        d.pick("Echo: time");
        CHECK(lowest->minimum() == 0);
        CHECK(highest->value() == 15);
        auto what = child<QComboBox>(d.e, "op");
        what->setCurrentIndex(what->findData("fill"));
        child<QLineEdit>(d.e, "fill_value")->setText("5");
        CHECK(child<QLabel>(d.e, "fill_words")->text() == "That is: after 80 ms.");
        auto ops = qobject_cast<QListView *>(what->view());
        CHECK(ops->isRowHidden(what->findData("filter")));
        CHECK_FALSE(ops->isRowHidden(what->findData("fill")));

        // Another memory straight from here, no detour: everything is as it was.
        CHECK(d.memory->isEnabled());
        d.pickMemory("wram");
        CHECK(d.setting->currentIndex() == 0);
        CHECK(d.e.rule().range.target == Target::WRAM);
        CHECK(d.e.rule().region.empty());
        CHECK(d.sees("first"));
        CHECK(d.sees("shape"));
        CHECK(d.sees("bits"));
        CHECK(d.sees("count"));
        CHECK(d.sees("test_first"));
        CHECK_FALSE(ops->isRowHidden(what->findData("filter")));
        CHECK_FALSE(child<QLabel>(d.e, "fill_words")->isVisible());
    }

    TEST_CASE("the arrow keys step over the headings, both ways")
    {
        Edited d;
        d.pickMemory("sound");
        int heading = d.setting->findText("Voices"), before = d.setting->findData("Backwards");
        CHECK(heading == before + 1);
        d.setting->setCurrentIndex(before);
        d.setting->setCurrentIndex(heading); // Down
        CHECK(d.setting->currentData().toString() == "Voice 1: pitch");
        d.setting->setCurrentIndex(heading); // Up
        CHECK(d.setting->currentData().toString() == "Backwards");
    }

    TEST_CASE("the picture chip gets the same, and an older rule means the same")
    {
        Rule r = default_rule();
        set_place(r, chip_regions(Target::PICTURE).at("Lean"));
        r.region = "Lean";
        r.op = { .type = OpType::Random, .min = 200, .max = 255 };
        Edited d(r);
        CHECK_FALSE(d.sees("first"));
        CHECK(child<QSpinBox>(d.e, "random_min")->value() == -56);
        CHECK(child<QSpinBox>(d.e, "random_max")->value() == -1);
        CHECK(child<QLabel>(d.e, "random_words")->text() == "From: 56 to the left. To: 1 to the left.");
        d.shot("rule-editor-lean");
        r.op.min = 1; // from all of one way round to the other: as it was
        Edited wide(r);
        CHECK(wide.e.rule().op.min == 1);
        CHECK(wide.e.rule().op.max == 255);
    }
}

TEST_CASE("Which sound plays for which (#136): listed as the game asks, chosen one by one, mixed and put back")
{
    Desk d;
    auto table = child<QTableWidget>(d.page, "sound_orders");
    auto mix = child<QPushButton>(d.page, "sound_mix"), back = child<QPushButton>(d.page, "sound_unmix");
    CHECK_FALSE(table->isVisible());
    CHECK_FALSE(mix->isEnabled());
    CHECK(child<QLabel>(d.page, "sound_orders_note")->text().startsWith("None yet"));

    d.control.sound_state.orders = { { 2, 0x21, 14, 300 }, { 2, 0x2B, 3, 2 }, { 3, 0x0C, 1, 9000 } };
    d.page.look();
    CHECK(table->isVisible());
    CHECK(table->rowCount() == 3);
    CHECK(table->item(0, 0)->text() == "Sound 33 on line 3");
    CHECK(table->item(0, 1)->text() == "14");
    CHECK_FALSE(table->item(0, 0)->font().bold());
    CHECK(table->item(1, 0)->font().bold()); // just now
    CHECK(mix->isEnabled());
    CHECK_FALSE(back->isEnabled());

    auto jump = child<QComboBox>(d.page, "sound_plays_2_43");
    CHECK(jump->count() == 2); // its own line's only
    CHECK(jump->currentText() == "itself");
    jump->setCurrentIndex(0);
    emit jump->activated(0);
    CHECK(d.control.calls.back() == "sound swaps 1");
    CHECK(d.control.sound_state.swaps == std::vector<SoundSwap>{ { 2, 0x2B, 0x21 } });
    CHECK(d.status() == "1 sound plays as another.");
    CHECK(child<QLabel>(d.page, "sound_orders_note")->text() == "1 of 3 play as another");
    CHECK(ui::audit(&d.page).isEmpty());
    d.shot("sound-orders");

    mix->click();
    CHECK(d.control.calls.back() == "mix sounds");
    back->click();
    CHECK(d.control.sound_state.swaps.empty());
    CHECK(jump->currentText() == "itself");

    // A recipe's swaps are listed before the game has asked for them.
    d.control.sound_state.orders.clear();
    d.control.sound_state.swaps = { { 1, 5, 6 } };
    d.page.look();
    CHECK(table->rowCount() == 2);
    CHECK(table->item(0, 0)->text() == "Sound 5");
    CHECK(table->item(0, 1)->text() == "not yet");
    CHECK(child<QComboBox>(d.page, "sound_plays_1_5")->currentText() == "Sound 6");
}
