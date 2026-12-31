#pragma once
#include <QDialog>

#include "FunctionSource.hpp"
#include "corrupt/line_tries.h"

#include <map>

class EffectView;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class QTimer;
namespace ui
{
class StatusLine;
}

// Change a function (#60, with #35): its code line by line, and for the selected line what it
// can become: another number, the opposite branch (or always, or never), the other half of a
// math pair, or a call skipped or sent to another function. Apply changes it at the next
// frame, Put Back undoes it, Keep in Recipe keeps it (on a hotkey, starting on or not).
// Try 5 s Ahead (#78) plays it ahead, unseen, and once without it, and says what happened.
class FunctionEditor : public QDialog
{
  public:
    FunctionEditor(FunctionSource &source, const FunctionRow &function, QWidget *parent = nullptr);
    void refresh(); // the options again, and each line's state now
    bool pick(uint32_t at); // selects the line at this ROM offset; false when it can't change

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    void update(); // each line's state now
    void selectionChanged();
    int selectedRow() const;     // the selected line's option, or -1
    int optionAt(int row) const; // the option a table row shows (rows can be sorted), or -1
    // The change the editor describes for the selected line; nullopt (with why) if none.
    std::optional<corrupt::Change> wanted(QString &why) const;
    void tryAhead();
    void forgetTry(); // the shown try is for another choice now
    void showTry(const TriedChange &t);
    void tryLines();    // what does each line do (#108)
    void updateLines(); // how far that is
    // The choice tried for this line that did the most, or nothing.
    struct LineResult
    {
        corrupt::LineTry what;
        std::shared_ptr<const corrupt::FunctionEffect> effect;
    };
    const LineResult *best(const corrupt::ChangeOption &o) const;
    void apply();
    void putBack();
    void keep();
    void forget();
    void say(const QString &text, int tone = 0);
    const corrupt::Change *kept(const corrupt::ChangeOption &o) const;

    FunctionSource &source;
    FunctionRow function;
    std::vector<corrupt::ChangeOption> options;
    std::vector<corrupt::FeedReading> feeds; // what each option's value goes into (#77)
    std::vector<FunctionRow> callable; // functions a call may go to, busiest first
    QTimer *timer;
    ui::StatusLine *not_running;
    QLabel *function_note; // the busiest functions break more easily (#77)
    QLabel *empty_label;
    QLabel *repeat_note; // why the whole function can't run twice (#97)
    QTableWidget *table;
    QPushButton *lines_button; // (#108)
    EffectView *line_view;
    std::vector<corrupt::LineTry> lines_asked;     // in the order the answers come, with...
    std::vector<uint32_t> lines_at;                // ...where each is
    std::map<uint32_t, std::vector<LineResult>> line_results; // by the line's place
    size_t lines_taken = 0; // answers in line_results
    int lines_seen = 0;     // finished looks when it was asked
    uint32_t lines_ask = 0; // which asking it was
    QString repeat_why;     // why it can't run twice, empty: it can
    bool lines_on = false;
    std::vector<double> choices() const; // every field of the line picked, as numbers
    std::vector<double> choices_filled;  // ...as selectionChanged() left them
    void showLine(const corrupt::ChangeOption &o);
    QWidget *editor;
    QStackedWidget *pages;
    QComboBox *gate; // the trigger the change follows (#110)
    void gateChanged();
    QSpinBox *number;
    QCheckBox *swap_math; // a number's instruction can also swap (ADC # -> SBC #)
    QComboBox *branch;
    QLabel *risk_note;
    ui::StatusLine *try_line;           // what the last try of this line did (#78)
    std::optional<uint64_t> try_after;  // waiting for a try newer than this id
    std::optional<corrupt::Change> try_shown; // the change try_line answers for
    QPushButton *try_button;
    QLabel *math_label;
    QWidget *write_row;
    QComboBox *write; // a write to memory (#111): the sum the other way, not done, zero, another register; its data is the opcode
    QComboBox *repeat; // how many times the whole function runs
    QComboBox *call;
    std::vector<uint8_t> kept_call; // a kept redirect to a function that isn't in the list: its bytes
    QComboBox *hotkey;
    QCheckBox *start_on;
    QCheckBox *timer_check;
    QDoubleSpinBox *timer_for;
    QDoubleSpinBox *timer_every;
    QPushButton *apply_button;
    QPushButton *put_back_button;
    QPushButton *keep_button;
    QPushButton *forget_button;
    ui::StatusLine *message;
};
