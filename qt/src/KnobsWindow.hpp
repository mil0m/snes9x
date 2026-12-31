#pragma once
#include "FunctionSource.hpp"
#include "KnobRunner.hpp"

#include <QDialog>

#include <vector>

class QCheckBox;
class QLabel;
class QLineEdit;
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
        std::vector<uint32_t> known; // of those, the ones in the list; the rest were filled in
        QLabel *picture, *words, *value;
        QLineEdit *name;
        QSlider *slider;
        QPushButton *back, *forget;
        std::string my_name;
        bool has_picture = false;
        bool in_recipe = false;
        std::optional<int> surprised; // where Surprise Me turned it
    };
    void find();
    void sync(); // the rows, to what is known of the game
    Row &addRow(const KnobShown &k);
    void describe(Row &r, const std::vector<KnobShown> &all);
    void rename(Row &r);
    void forget(Row &r);
    void showValue(Row &r);
    void turn(Row &r, int steps);
    void putBack(Row &r); // also when the slider is there already
    std::optional<int> now(const Row &r) const; // where the game has it; nothing: somewhere else
    std::vector<corrupt::Change> changesFor(const Row &r, int steps) const;
    void surprise();
    void allBack();
    void say(const QString &text, int tone);

    FunctionSource &source;
    KnobRunner *runner;
    std::vector<std::unique_ptr<Row>> rows;
    size_t taken = 0, fresh = 0; // of what the search found: handed over, and not known before
    int shown_search = 0;
    std::string game;  // the one the search is in
    std::string shown; // what the rows were made from
    std::string rows_of; // the game they're of
    QTimer *timer;
    ui::StatusLine *news, *message;
    QScrollArea *scroll;
    QVBoxLayout *list;
    QLabel *none;
    QCheckBox *places;
    QPushButton *find_button, *surprise_button, *back_button;
    corrupt::Rng dice;
};
