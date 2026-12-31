#pragma once
#include "FunctionSource.hpp"
#include "KnobRunner.hpp"

#include <QDialog>

#include <vector>

class QCheckBox;
class QLabel;
class QPushButton;
class QScrollArea;
class QSlider;
class QTimer;
class QVBoxLayout;
namespace ui
{
class StatusLine;
}

// The game's own knobs (#126): numbers in its code and tables that make things go faster, further or elsewhere when
// they're turned, found by trying, each with a slider that turns it in the running game.
class KnobsWindow : public QDialog
{
  public:
    explicit KnobsWindow(FunctionSource &source, QWidget *parent = nullptr);
    void refresh();
    KnobRunner *knobRunner() { return runner; }

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    struct Row
    {
        std::vector<corrupt::Knob> parts; // turned as one
        QWidget *widget;
        QLabel *picture, *words, *value;
        QSlider *slider;
        QPushButton *back;
        bool shown_picture = false;
    };
    void find();
    void take(const KnobRunner::Found &f);
    void addRow(const KnobRunner::Found &f);
    void describe(Row &r);
    void showValue(Row &r);
    void turn(Row &r, int steps);
    std::optional<int> now(const Row &r) const; // where the game has it; nothing: somewhere else
    void allBack();
    void say(const QString &text, int tone);

    FunctionSource &source;
    KnobRunner *runner;
    std::vector<std::unique_ptr<Row>> rows;
    size_t taken = 0;
    int shown_search = 0;
    std::string game; // the one they were found in
    QTimer *timer;
    ui::StatusLine *news, *message;
    QScrollArea *scroll;
    QVBoxLayout *list;
    QLabel *none;
    QCheckBox *places;
    QPushButton *find_button, *back_button;
};
