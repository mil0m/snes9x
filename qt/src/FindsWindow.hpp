#pragma once
#include "CorruptionControl.hpp"

#include <QDialog>

#include <functional>

class EffectView;
class QLabel;
class QListWidget;
class QPushButton;
class QSlider;
class QTimer;
class QWidget;
namespace ui
{
class StatusLine;
}

// What a FindsWindow is about: what it looks for, and what picking one does.
struct FindsSource
{
    const char *name = "";
    QString title, intro, tip; // of the window, and of the pictures
    std::function<std::string(bool more)> look; // an error, or empty
    std::function<void()> stop;
    std::function<FindsState()> state;
    std::function<std::string(size_t i, bool keep)> pick;
    std::function<std::string()> undo;
    std::function<std::string(int, bool done)> turn; // the last one picked, more or less of it (FindsState::off); none: there's no slider
    QString turn_name, turn_tip;
    std::function<QString(int)> turn_text;
    QString once; // what picking one is called; empty: Do It Once
    QString once_tip, keep_tip, undo_tip; // no keep_tip: picked once only
};

// Pictures of what one change to the game's memory makes of the next seconds, each unlike the others; pick one and it happens.
// What else a character could be (#130), a kept moment mixed in (#132).
class FindsWindow : public QDialog
{
  public:
    explicit FindsWindow(FindsSource source, QWidget *parent = nullptr);
    void look(const QString &heading); // from the start, with this above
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

    FindsSource source;
    FindsState state;
    int gallery = -1;
    QTimer *timer;
    QLabel *heading;
    ui::StatusLine *news, *message;
    QListWidget *pictures;
    EffectView *view;
    QWidget *turn_row = nullptr;
    QSlider *turn_slider = nullptr;
    QLabel *turn_now = nullptr;
    QPushButton *once_button, *keep_button, *undo_button, *more_button;
};

// The one about what the processor gets wrong (#138): pictures of what comes of it in one arrangement of places or another.
FindsWindow *wornWindow(CorruptionControl &control, QWidget *parent);
// The same for a single place at a time (#140).
FindsWindow *oneSumWindow(CorruptionControl &control, QWidget *parent);
