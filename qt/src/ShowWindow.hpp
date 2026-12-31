#pragma once
#include "CorruptionControl.hpp"
#include "corrupt/show.h"

#include <QDialog>

#include <functional>

class ExploreRunner;
class QCheckBox;
class QLabel;
class QProgressBar;
class QPushButton;
class QTimer;
namespace ui
{
class StatusLine;
}

// The show (#135): the explorer's finds play in the game one after another while you watch and
// say which are good. When it runs short it has the explorer look for more. A button on the pad
// takes over, and Go On carries on.
class ShowWindow : public QDialog
{
  public:
    ShowWindow(CorruptionControl &control, ExploreRunner &runner, QWidget *parent = nullptr);
    void begin();
    void refresh(); // five times a second while it's open
    std::function<void(bool)> onPlay; // the game plays on though this window is in front

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    enum class Now
    {
        Waiting, // nothing to show yet
        Playing,
        Yours, // somebody took over
    };
    void next();
    void readList();
    void keepFirst();
    bool play(const corrupt::ShowPick &pick);
    void rate(bool good);
    void keep();
    void lookForMore();
    void showOne();
    void say(const QString &text, bool good = true);

    CorruptionControl &control;
    ExploreRunner &runner;
    corrupt::ShowOrder order;
    corrupt::ShowOrder::List list;
    std::optional<corrupt::ShowPick> on; // what's on
    size_t back = 0;                     // how many Previous went back from the last
    Now now = Now::Waiting;
    uint64_t takeovers = 0, over = 0, failed = 0; // the session's counts when what's on was asked for
    bool took_over = false;  // it's theirs by the pad, with what the find had done still in
    bool kept_first = false; // a first moment was kept by this window
    std::vector<corrupt::ShowPick> broken; // don't play here
    std::string game;
    bool started_runner = false; // the search that runs is this window's
    int ticks = 0;
    QTimer *timer;
    QLabel *heading, *about, *strip, *search;
    QProgressBar *progress;
    QPushButton *good_button, *not_button, *previous_button, *again_button, *next_button, *keep_button;
    QCheckBox *more_check;
    ui::StatusLine *message;
};
