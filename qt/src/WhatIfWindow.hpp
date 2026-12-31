#pragma once
#include "FunctionSource.hpp"

#include <QDialog>

#include <optional>

class EffectView;
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
namespace ui
{
class StatusLine;
}

// What could happen here (#117)? Pictures of the game a moment ahead, each with one more thing in its code changed and
// each unlike all the others. Pick one and it happens; the next pictures are tried on top of it.
class WhatIfWindow : public QDialog
{
  public:
    explicit WhatIfWindow(FunctionSource &source, QWidget *parent = nullptr);
    void open(std::optional<size_t> who); // whatever can happen, or to that one of the characters (#131)
    void refresh();

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    void look(bool more);
    void selectionChanged();
    void pick();
    void undo();
    void say(const QString &text, int tone);
    int selected() const; // -1: none

    FunctionSource &source;
    WhatIfState state;
    int gallery = -1; // the one shown
    QTimer *timer;
    ui::StatusLine *news, *message;
    QLabel *heading, *intro;
    QLabel *in;
    QListWidget *pictures;
    EffectView *view;
    QPushButton *pick_button, *undo_button, *more_button, *again_button;
};
