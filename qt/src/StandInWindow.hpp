#pragma once
#include "FunctionSource.hpp"

#include <QDialog>

class EffectView;
class QComboBox;
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
namespace ui
{
class StatusLine;
}

// Another function in its place (#116): tries a few dozen of the game's other functions in this one's place,
// unseen, and shows a picture of what comes of each that does something of its own. One of them can be put in.
class StandInWindow : public QDialog
{
  public:
    StandInWindow(FunctionSource &source, const FunctionRow &row, QWidget *parent = nullptr);
    void refresh();
    static constexpr int kAtOnce = 40;

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    void start();
    void take(size_t i);
    void selectionChanged();
    void use();
    void putBack();
    void keep();
    void say(const QString &text, int tone);
    int selected() const; // into asked, -1: none
    QString nameOf(uint32_t entry) const;

    FunctionSource &source;
    FunctionRow function;
    std::vector<corrupt::StandIn> asked;
    TriesState state;
    size_t taken = 0; // answers dealt with, the first is the function off
    uint64_t seed = 0;
    uint32_t ask = 0;
    int same = 0, broke = 0; // did only what off does or another one did; stopped or crashed the game
    bool looking = false;
    QTimer *timer;
    ui::StatusLine *news, *message;
    QListWidget *pictures;
    EffectView *view;
    QComboBox *hotkey;
    QPushButton *use_button, *back_button, *keep_button, *more_button;
};
