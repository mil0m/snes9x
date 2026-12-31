#pragma once
#include "CorruptionControl.hpp"

#include <QDialog>

#include <functional>

class EffectView;
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
namespace ui
{
class StatusLine;
}

// What else could this one be (#130)? Pictures of one of the characters with the numbers beside its position changed, each unlike the
// others. Pick one and it happens, once or for as long as the rule is on.
class SelvesWindow : public QDialog
{
  public:
    explicit SelvesWindow(CorruptionControl &control, QWidget *parent = nullptr);
    void look(size_t who, const QString &name);
    void refresh();
    std::function<void(bool)> onPlay; // while it is open the game plays, though this window is in front

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    void more();
    void become(bool keep);
    void undo();
    void selectionChanged();
    int selected() const; // -1: none
    void say(const QString &text, bool good);

    CorruptionControl &control;
    SelvesState state;
    size_t who = 0;
    int gallery = -1;
    QTimer *timer;
    QLabel *heading;
    ui::StatusLine *news, *message;
    QListWidget *pictures;
    EffectView *view;
    QPushButton *once_button, *keep_button, *undo_button, *more_button;
};
