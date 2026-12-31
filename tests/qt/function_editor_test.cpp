#include "doctest/doctest.h"
#include "FunctionEditor.hpp"
#include "fake_functions.h"
#include "UiKit.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QTimer>
#include <QDir>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>

namespace
{
template <typename W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

QString message(QWidget &w)
{
    return static_cast<ui::StatusLine *>(child<QWidget>(w, "message"))->text();
}

void wait(int ms)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
}

// The busy function, with two more near functions in its bank to call instead.
struct Editing
{
    FakeFunctions src;
    std::unique_ptr<FunctionEditor> editor;
    Editing()
    {
        FunctionRow other;
        other.f = { .entry = 0x002100, .type = CallType::Near, .calls = 50, .callers = 1, .frames = 50, .now = 10 };
        other.address = 0x80A100;
        other.label = "jump";
        FunctionRow far;
        far.f = { .entry = 0x012100, .type = CallType::Near, .calls = 50, .callers = 1, .frames = 50, .now = 10 };
        far.address = 0x81A100; // another bank: a JSR can't reach it
        src.rows.push_back(other);
        src.rows.push_back(far);
        src.busy_options();
        editor = std::make_unique<FunctionEditor>(src, src.rows[0]);
        editor->show();
        QApplication::processEvents();
    }
    QTableWidget *lines() { return child<QTableWidget>(*editor, "lines"); }
};
} // namespace

TEST_CASE("Change It says each line's risk, why, and what was measured (#77)")
{
    Editing e;
    auto t = e.lines();
    REQUIRE(t->rowCount() == 5);
    CHECK(t->item(0, 3)->text() == "Low · a value in memory");
    CHECK(t->item(1, 3)->text() == "High · a call's input");
    CHECK(t->item(2, 3)->text() == "Unclear · the stack");
    CHECK(t->item(4, 3)->text() == "Unclear · can't tell");
    CHECK(t->item(0, 3)->toolTip().contains("Stored into $7E:0020"));
    // The selected line explains itself in view, not only on hover.
    t->selectRow(1);
    QApplication::processEvents();
    auto note = child<QLabel>(*e.editor, "risk_note");
    CHECK(note->isVisible());
    CHECK(note->text().contains("High risk."));
    CHECK(note->text().contains("handed to a call"));
    CHECK(note->text().contains("about 37 in 100"));
    t->selectRow(2);
    CHECK(note->text().contains("Risk unclear."));
    CHECK(note->text().contains("Too few changes like this"));
    // Sorted by risk, low first; the controls still act on the line picked.
    t->sortByColumn(3, Qt::AscendingOrder);
    CHECK(t->item(0, 1)->text() == "LDA #$04");
    CHECK(t->item(1, 1)->text() == "INC $20");
    CHECK(t->item(2, 1)->text() == "ADC #$01");
    CHECK(t->item(3, 1)->text() == "BEQ $99F6");
    t->selectRow(3);
    QApplication::processEvents();
    CHECK(child<QComboBox>(*e.editor, "branch")->isVisible()); // the BEQ's page
    CHECK(note->text().contains("stack deeper"));
    // Back to code order.
    t->sortByColumn(0, Qt::AscendingOrder);
    CHECK(t->item(2, 1)->text() == "BEQ $99F6");
    // The busiest function: the whole function's risk, in view.
    auto whole = child<QLabel>(*e.editor, "function_note");
    CHECK(whole->isVisible());
    CHECK(whole->text().contains("busiest function number 1"));
    CHECK(whole->text().contains("about 18 in 100"));
}

TEST_CASE("Change It lists the lines that can change and what each can become")
{
    Editing e;
    auto t = e.lines();
    REQUIRE(t->rowCount() == 5);
    CHECK(t->item(0, 0)->text() == "$80:99EE");
    CHECK(t->item(0, 1)->text() == "LDA #$04");
    CHECK(t->item(0, 2)->text() == "another number");
    CHECK(t->item(1, 2)->text() == "another number, or SBC");
    CHECK(t->item(2, 2)->text().contains("BNE"));
    CHECK(t->item(3, 2)->text() == "DEC, or not done");
    CHECK(t->item(4, 2)->text().contains("another function"));
    CHECK(t->item(0, 5)->text().isEmpty()); // as the game has it
    // Hovering says what it means (#71): the instruction, its operand, and the change.
    CHECK(t->item(0, 1)->toolTip().contains("Loads a value into A"));
    CHECK(t->item(0, 1)->toolTip().contains("#$04 is the number itself: 4"));
    CHECK(t->item(2, 1)->toolTip().contains("Jumps if"));
    CHECK(t->item(2, 2)->toolTip().contains("decision"));
    CHECK(t->item(4, 2)->toolTip().contains("call"));
    CHECK_FALSE(child<QWidget>(*e.editor, "number")->isVisible()); // nothing selected
    CHECK(child<QLabel>(*e.editor, "empty")->isHidden());
    if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
    {
        QDir().mkpath(dir);
        t->selectRow(1);
        QApplication::processEvents();
        e.editor->grab().save(QString("%1/function-editor.png").arg(dir));
    }
}

TEST_CASE("a number: apply it, the line says what it is now, put it back")
{
    Editing e;
    e.lines()->selectRow(0);
    auto number = child<QSpinBox>(*e.editor, "number");
    CHECK(number->isVisible());
    CHECK(number->value() == 4);
    CHECK(number->maximum() == 0xFF);
    CHECK_FALSE(child<QCheckBox>(*e.editor, "swap_math")->isVisible()); // LDA has no other half
    number->setValue(1);
    child<QPushButton>(*e.editor, "apply")->click();
    REQUIRE(e.src.applied.size() == 1);
    auto &[c, on] = e.src.applied[0];
    CHECK(on);
    CHECK(c.function == 0x0019EE);
    CHECK(c.at == 0x19EE);
    CHECK(c.kind == ChangeKind::Number);
    CHECK(c.value == std::vector<uint8_t>{ 0xA9, 0x01 });
    CHECK(c.was == std::vector<uint8_t>{ 0xA9, 0x04 });
    QApplication::processEvents();
    e.editor->refresh();
    CHECK(e.lines()->item(0, 5)->text() == "now LDA #$01");

    e.lines()->selectRow(0);
    child<QPushButton>(*e.editor, "put_back")->click();
    REQUIRE(e.src.applied.size() == 2);
    CHECK_FALSE(e.src.applied[1].second);
    CHECK(e.src.now[0x19EF] == 0x04);

    // The same as the game has: nothing to apply.
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.size() == 2);
    CHECK(message(*e.editor).contains("already"));
}

TEST_CASE("ADC # can swap to SBC with its number; a branch becomes its opposite, always or never; math swaps")
{
    Editing e;
    e.lines()->selectRow(1);
    auto swap = child<QCheckBox>(*e.editor, "swap_math");
    CHECK(swap->isVisible());
    CHECK(swap->text().contains("SBC"));
    swap->setChecked(true);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0xE9, 0x01 });

    e.lines()->selectRow(2);
    auto branch = child<QComboBox>(*e.editor, "branch");
    REQUIRE(branch->count() == 3);
    branch->setCurrentIndex(0);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0xD0, 0x02 });
    branch->setCurrentIndex(2);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0xEA, 0xEA });
    CHECK(e.src.applied.back().first.was == std::vector<uint8_t>{ 0xF0, 0x02 });

    e.lines()->selectRow(3);
    CHECK(child<QLabel>(*e.editor, "math")->text().contains("DEC"));
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.kind == ChangeKind::Math);
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0xC6 });
}

TEST_CASE("a write to memory: the other way, left out, or something else written (#111)")
{
    Editing e;
    e.lines()->selectRow(3); // INC $20
    auto write = child<QComboBox>(*e.editor, "write");
    CHECK(write->isVisible());
    REQUIRE(write->count() == 2);
    write->setCurrentIndex(1);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.kind == ChangeKind::Store);
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0xEA, 0xEA });
    child<QPushButton>(*e.editor, "keep")->click();
    e.lines()->selectRow(0);
    e.lines()->selectRow(3);
    CHECK(write->currentIndex() == 1); // as the recipe has it

    Editing s;
    s.src.stores = true;
    s.editor = std::make_unique<FunctionEditor>(s.src, s.src.rows[0]);
    s.editor->show();
    s.lines()->selectRow(s.lines()->rowCount() - 1); // STA $0D00,X
    write = child<QComboBox>(*s.editor, "write");
    REQUIRE(write->count() == 2);
    CHECK(write->itemText(0) == "Not at all");
    CHECK(write->itemText(1).contains("zero"));
    write->setCurrentIndex(1);
    child<QPushButton>(*s.editor, "apply")->click();
    CHECK(s.src.applied.back().first.kind == ChangeKind::Store);
    CHECK(s.src.applied.back().first.value == std::vector<uint8_t>{ 0x9E, 0x00, 0x0D });
    CHECK(ui::audit(s.editor.get()).join("\n") == "");
}

TEST_CASE("a call: skipped, or sent to a near function in its bank (#35)")
{
    Editing e;
    e.lines()->selectRow(4);
    auto call = child<QComboBox>(*e.editor, "call");
    // Skip, then near functions in bank $80 other than itself and the one it calls already.
    REQUIRE(call->count() == 2);
    CHECK(call->itemText(1).contains("jump"));
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.kind == ChangeKind::Skip);
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>(3, 0xEA));
    call->setCurrentIndex(1);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.back().first.kind == ChangeKind::Redirect);
    CHECK(e.src.applied.back().first.value == std::vector<uint8_t>{ 0x20, 0x00, 0xA1 });
}

TEST_CASE("a change is kept with its hotkey and start, shows as kept, and is removed again")
{
    Editing e;
    e.lines()->selectRow(3);
    child<QComboBox>(*e.editor, "hotkey")->setCurrentIndex(4);
    child<QCheckBox>(*e.editor, "start_on")->setChecked(false);
    auto forget = child<QPushButton>(*e.editor, "forget");
    CHECK_FALSE(forget->isEnabled());
    child<QPushButton>(*e.editor, "keep")->click();
    REQUIRE(e.src.kept_changes.size() == 1);
    CHECK(e.src.kept_changes[0].hotkey == 4);
    CHECK_FALSE(e.src.kept_changes[0].start_on);
    CHECK(e.src.kept_changes[0].note == "scroll (erik)");
    QApplication::processEvents();
    CHECK(e.lines()->item(3, 5)->text().contains("kept, button 4"));
    CHECK(forget->isEnabled());
    forget->click();
    CHECK(e.src.forgotten_changes == std::vector<uint32_t>{ 0x19F4 });
}

TEST_CASE("Change It with corruption off says so and changes nothing")
{
    Editing e;
    e.src.on = false;
    e.editor->refresh();
    CHECK(child<QWidget>(*e.editor, "not_running")->isVisible());
    e.lines()->selectRow(3);
    child<QPushButton>(*e.editor, "apply")->click();
    CHECK(e.src.applied.empty());
    CHECK(message(*e.editor).contains("corruption is off"));
}

TEST_CASE("Change It with nothing to change says so; nothing in it is unnamed for a screen reader")
{
    FakeFunctions src;
    FunctionEditor empty(src, src.rows[1]);
    empty.show();
    CHECK(child<QLabel>(empty, "empty")->isVisible());
    CHECK_FALSE(child<QTableWidget>(empty, "lines")->isVisible());

    Editing e;
    auto issues = ui::audit(e.editor.get());
    CAPTURE(issues.join("\n").toStdString());
    CHECK(issues.isEmpty());
}

TEST_CASE("a change that follows a trigger (#110)")
{
    Editing e;
    e.src.list.game["Airborne"].where = { Target::WRAM, 0x10, 0x10 };
    e.lines()->selectRow(3);
    e.lines()->selectRow(2);
    auto gate = child<QComboBox>(*e.editor, "gate");
    REQUIRE(gate->count() == 3);
    child<QCheckBox>(*e.editor, "timer")->setChecked(true);
    gate->setCurrentIndex(1);
    CHECK_FALSE(child<QCheckBox>(*e.editor, "start_on")->isEnabled());
    child<QPushButton>(*e.editor, "keep")->click();
    REQUIRE(e.src.kept_changes.size() == 1);
    CHECK(e.src.kept_changes[0].gate == Gate{ "Airborne" });
    CHECK(e.src.kept_changes[0].every == 0);
    QApplication::processEvents();
    CHECK(e.lines()->item(2, 5)->text().contains("on while Airborne"));
    e.lines()->selectRow(3);
    CHECK(gate->currentIndex() == 0);
    e.lines()->selectRow(2);
    CHECK(gate->currentIndex() == 1);
}

TEST_CASE("a change kept with a timer; a timer longer than its cycle is refused")
{
    Editing e;
    e.lines()->selectRow(3);
    child<QCheckBox>(*e.editor, "timer")->setChecked(true);
    child<QDoubleSpinBox>(*e.editor, "timer_for")->setValue(1);
    child<QDoubleSpinBox>(*e.editor, "timer_every")->setValue(4);
    child<QPushButton>(*e.editor, "keep")->click();
    REQUIRE(e.src.kept_changes.size() == 1);
    CHECK(e.src.kept_changes[0].for_frames == 60);
    CHECK(e.src.kept_changes[0].every == 240);
    QApplication::processEvents();
    CHECK(e.lines()->item(3, 5)->text().contains("on 1 s every 4 s"));
    child<QDoubleSpinBox>(*e.editor, "timer_for")->setValue(5);
    child<QPushButton>(*e.editor, "keep")->click();
    CHECK(e.src.kept_changes.size() == 1);
    CHECK(message(*e.editor).contains("shorter"));
}

TEST_CASE("Try 5 s Ahead asks for this choice, waits, and shows what happened under the risk (#78)")
{
    Editing e;
    auto t = e.lines();
    t->selectRow(2); // BEQ
    QApplication::processEvents();
    auto line = static_cast<ui::StatusLine *>(child<QWidget>(*e.editor, "try_line"));
    auto button = child<QPushButton>(*e.editor, "try");
    CHECK(line->isHidden());
    CHECK(button->isEnabled());
    CHECK(button->toolTip().contains("unseen"));
    button->click();
    REQUIRE(e.src.tries.size() == 1);
    CHECK(e.src.tries[0].at == 0x19F2);
    CHECK(e.src.tries[0].value == std::vector<uint8_t>{ 0xD0, 0x02 }); // the opposite: BNE
    CHECK(e.src.applied.empty());                                      // trying changes nothing
    CHECK(line->isVisible());
    CHECK(line->text().contains("Trying it 5 s ahead"));
    CHECK_FALSE(button->isEnabled()); // one at a time

    e.src.finish_try(TryResult::Froze, "With it, the game froze after 1.2 s: the picture stopped, and without the "
                                       "change it kept moving.");
    e.editor->refresh(); // the answer is picked up on the next look
    CHECK(button->isEnabled());
    CHECK(line->isVisible());
    CHECK(line->text().contains("Tried 5 s ahead: With it, the game froze after 1.2 s"));
    CHECK(line->tone() == ui::Tone::Error);

    // Another choice for the line: that answer was for the old one.
    child<QComboBox>(*e.editor, "branch")->setCurrentIndex(1); // always
    CHECK(line->isHidden());

    // Running: and it says it's for this moment only.
    button->click();
    e.src.finish_try(TryResult::Running, "Still running after 5.0 s; the picture differs from without it.");
    e.editor->refresh();
    CHECK(line->tone() == ui::Tone::Ok);
    CHECK(line->text().contains("this moment of the game"));

    // An answer for another line isn't shown on this one.
    button->click();
    t->selectRow(0);
    QApplication::processEvents();
    e.src.finish_try(TryResult::Crashed, "With it, the game crashed: CPU stopped. Without it, it didn't.");
    e.editor->refresh();
    CHECK(line->isHidden());

    // With corruption off, there's nothing to try with.
    e.src.on = false;
    e.editor->refresh();
    CHECK_FALSE(button->isEnabled());
}

TEST_CASE("running three times already, that is what Change It shows and asks about: a second stub may not fit")
{
    Editing e;
    e.src.repeats = true;
    e.src.runs = 3;
    e.editor->refresh();
    auto t = child<QTableWidget>(*e.editor, "lines");
    REQUIRE(t->item(0, 1)->text() == "the whole function");
    t->selectRow(0);
    CHECK(child<QComboBox>(*e.editor, "repeat")->currentData().toInt() == 3);
}

TEST_CASE("Change It runs the whole function again (#97)")
{
    Editing e;
    e.src.repeats = true;
    FunctionEditor editor(e.src, e.src.rows[0]);
    editor.show();
    QApplication::processEvents();
    auto t = child<QTableWidget>(editor, "lines");
    REQUIRE(t->rowCount() == 6);
    CHECK(t->item(0, 1)->text() == "the whole function");
    CHECK(t->item(1, 1)->text() == "LDA #$04"); // the same address, after it
    CHECK_FALSE(child<QLabel>(editor, "repeat_note")->isVisible());
    t->selectRow(0);
    QApplication::processEvents();
    auto repeat = child<QComboBox>(editor, "repeat");
    CHECK(repeat->isVisible());
    CHECK(child<QLabel>(editor, "risk_note")->text().contains("four games"));
    repeat->setCurrentIndex(1);
    child<QPushButton>(editor, "apply")->click();
    REQUIRE(e.src.applied.size() == 1);
    auto &c = e.src.applied[0].first;
    CHECK(c.kind == ChangeKind::Repeat);
    CHECK(c.stub.size() == 3);
    CHECK(c.at == 0x19EE);
    e.src.runs = 3;
    wait(700); // the window looks twice a second
    if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        editor.grab().save(QString::fromLocal8Bit(dir) + "/change-it-repeat.png");
    child<QComboBox>(editor, "hotkey")->setCurrentIndex(4);
    child<QPushButton>(editor, "keep")->click();
    REQUIRE(e.src.kept_changes.size() == 1);
    CHECK(e.src.kept_changes[0].hotkey == 4);
    CHECK(e.src.kept_changes[0].stub_at == 0x7F00);
    CHECK(t->item(0, 5)->text().contains("runs 3 times"));
    CHECK(t->item(0, 5)->text().contains("kept, button 4"));
    CHECK(t->item(1, 5)->text() == "moved, still runs");
    // The first instruction's own line doesn't take the repeat for its change.
    t->selectRow(1);
    CHECK_FALSE(child<QPushButton>(editor, "forget")->isEnabled());
    t->selectRow(0);
    CHECK(child<QPushButton>(editor, "forget")->isEnabled());
    child<QPushButton>(editor, "put_back")->click();
    REQUIRE(e.src.applied.size() == 2);
    CHECK_FALSE(e.src.applied[1].second);
    CHECK(e.src.applied[1].first.kind == ChangeKind::Repeat);
}

TEST_CASE("Change It says why the whole function can't run twice (#97)")
{
    Editing e;
    e.src.cant_repeat = "it begins with a branch";
    FunctionEditor editor(e.src, e.src.rows[0]);
    editor.show();
    QApplication::processEvents();
    CHECK(child<QTableWidget>(editor, "lines")->rowCount() == 5);
    auto note = child<QLabel>(editor, "repeat_note");
    CHECK(note->isVisible());
    CHECK(note->text() == "The whole function can't run twice: it begins with a branch.");
}

TEST_CASE("What Does Each Line Do? tries them all, says what each did, and has the choice that did it ready (#108)")
{
    Editing e;
    auto t = e.lines();
    auto button = child<QPushButton>(*e.editor, "try_lines");
    auto view = child<QWidget>(*e.editor, "line");
    constexpr int kTried = 4;
    CHECK(t->isColumnHidden(kTried));
    e.src.now[0x19F4] = 0xC6; // changed now: not tried
    button->click();
    // LDA: less, more; ADC: less, more, SBC; BEQ: the other way; JSR: skipped.
    REQUIRE(e.src.patches.size() == 7);
    CHECK(e.src.patches[0].bytes == std::vector<uint8_t>{ 0xA9, 0x01 });
    CHECK(e.src.patches[4].bytes == std::vector<uint8_t>{ 0xE9, 0x01 });
    CHECK(e.src.patches[6].bytes == std::vector<uint8_t>{ 0xEA, 0xEA, 0xEA });
    CHECK_FALSE(button->isEnabled());
    CHECK(button->text().contains("1 of 7"));
    CHECK_FALSE(t->isColumnHidden(kTried));
    e.src.tried(FunctionEffect::Nothing);
    e.src.tried(FunctionEffect::Shows, 0.25);
    wait(700);
    CHECK(t->item(0, kTried)->text() == "25% differs");
    CHECK(t->item(0, kTried)->toolTip().contains("LDA #$01: the same"));
    CHECK(t->item(1, kTried)->text().isEmpty());
    e.src.tried(FunctionEffect::Shows, 0.01);
    e.src.tried(FunctionEffect::Crashes);
    e.src.tried(FunctionEffect::Shows, 0.4);
    e.src.tried(FunctionEffect::Freezes);
    e.src.tried(FunctionEffect::Nothing);
    wait(700);
    CHECK(button->isEnabled());
    CHECK(message(*e.editor).contains("Tried 4 lines, 7 ways"));
    CHECK(message(*e.editor).contains("2 of them do something"));
    CHECK(t->item(2, kTried)->text() == "stands still");
    CHECK(t->item(3, kTried)->text().isEmpty());

    // The choice that did it is set, and its pictures stand beside it.
    t->selectRow(0);
    CHECK(child<QSpinBox>(*e.editor, "number")->value() == 0x0E);
    CHECK(view->isVisible());
    CHECK(child<QLabel>(*e.editor, "line_text")->text().contains("LDA #$0E"));
    CHECK_FALSE(child<QLabel>(*e.editor, "line_with")->pixmap().isNull());
    if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
        e.editor->grab().save(QString::fromLocal8Bit(dir) + "/change-it-lines.png");
    CHECK(ui::audit(e.editor.get()).isEmpty());
    t->selectRow(1);
    CHECK(child<QSpinBox>(*e.editor, "number")->value() == 1);
    CHECK(child<QCheckBox>(*e.editor, "swap_math")->isChecked());
    t->selectRow(2); // no pictures: no captions of them either
    CHECK_FALSE(child<QLabel>(*e.editor, "line_with")->isVisible());
    CHECK(child<QLabel>(*e.editor, "line_text")->isVisible());
    t->selectRow(3);
    CHECK_FALSE(view->isVisible());

    // The most different first, then the rest; the row still stands for its own line.
    t->sortByColumn(kTried, Qt::AscendingOrder);
    CHECK(t->item(0, 1)->text() == "ADC #$01");
    CHECK(t->item(1, 1)->text() == "LDA #$04");
    CHECK(t->item(2, 1)->text() == "BEQ $99F6");

    // What you're typing when the look ends stays; a line you left alone gets its choice.
    t->selectRow(1);
    auto finish = [&] {
        while (e.src.lines_now.looking)
            e.src.tried(FunctionEffect::Shows, 0.3);
        wait(700);
    };
    button->click();
    child<QSpinBox>(*e.editor, "number")->setValue(0x2A);
    finish();
    CHECK(child<QSpinBox>(*e.editor, "number")->value() == 0x2A);
    CHECK(view->isVisible());
    t->selectRow(0);
    t->selectRow(1);
    CHECK(child<QSpinBox>(*e.editor, "number")->value() != 0x2A);

    // Closing the window stops a look that's still going.
    button->click();
    CHECK(e.src.tries_stopped == 0);
    e.editor->close();
    CHECK(e.src.tries_stopped == 1);
}
