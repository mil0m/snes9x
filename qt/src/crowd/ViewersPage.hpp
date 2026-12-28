#pragma once
#include "crowd/ViewersControl.hpp"

#include <QWidget>

#include <array>

class QCheckBox;
class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
namespace ui
{
class StatusLine;
}

// Viewers (#54): where they speak (Twitch chat, another backend), what they may do and how it
// is decided, and what they are doing right now.
class ViewersPage : public QWidget
{
  public:
    explicit ViewersPage(ViewersControl *control, QWidget *parent = nullptr); // null: nothing to run it here
    void refresh(); // twice a second while shown

  private:
    void changed(); // a field was changed: keep and apply them all
    void fill(const crowd::Settings &s);
    void showMode();

    ViewersControl *control;
    QCheckBox *twitch, *backend;
    QLineEdit *channel, *address;
    ui::StatusLine *twitch_state, *backend_state, *now, *last;
    QLabel *votes;
    QPushButton *pause, *copy;
    QFormLayout *deciding;
    QComboBox *mode;
    QSpinBox *gap, *wait, *round, *most;
    std::array<QComboBox *, crowd::kVerbs> who;
    std::string problem; // why the last change didn't take; shown until the next
    bool problem_is_backend = false;
    bool filling = false;
    crowd::Settings shown; // what the fields were filled from
    int copied = 0; // ticks left of saying so
};
