#pragma once
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

#include "CorruptionControl.hpp"

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTableWidget;
namespace ui
{
class StatusLine;
}

// Find (#89): where in work RAM does the game keep a number? Start remembers every byte;
// after each thing that happens in the game, an answer (stayed, changed, went up, went
// down, is N) throws out the places that don't fit. The places left are listed with their
// values live; one can be checked (Set Now), named for the game, or shown on the Memory page.
// Since #90 the search can be for one bit (a flag: turned on, turned off, is on, is off), and
// a place can be kept as a memory trigger (Make a Trigger…) for a rule's When to wait on.
class FindPage : public QWidget
{
  public:
    static constexpr size_t kListed = 200; // places listed at most

    explicit FindPage(CorruptionControl &control, QWidget *parent = nullptr);
    void refresh(const PanelStatus &status);

    std::function<void(uint32_t first, uint32_t last)> onShowInMemory; // the Memory page, that place selected
    std::function<void(uint32_t first, uint32_t last)> onWhoSets; // Who Sets It?: the window that watches the place (#112)
    std::function<void(const corrupt::Rule &)> makeRule; // Follow It…: opens the rule editor on it (#102)
    // The name for a place, or nothing when cancelled (a dialog; tests answer it).
    std::function<std::optional<QString>(const QString &title, const QString &label)> askName;
    // A trigger for a place (#90): its name and when it is true. `width` as the search's (0: a
    // bit). Nothing when cancelled (a dialog; tests answer it).
    struct TriggerAsked
    {
        QString name;
        corrupt::TriggerTest test = corrupt::TriggerTest::Is;
        uint32_t value = 1;
    };
    std::function<std::optional<TriggerAsked>(const corrupt::ValueHit &place, int width)> askTrigger;

  private:
    void answer(corrupt::ValueTest test);
    void show(const FindState &state, bool game_loaded);
    void fill(const FindState &state);
    std::optional<corrupt::ValueHit> selected() const;
    int width() const; // the size chosen: 1 or 2 bytes, or 0 for one bit
    void word(bool bits); // the answers' words: a number's, or a flag's
    void say(const std::string &error, const QString &done = {});

    CorruptionControl &control;
    QComboBox *size_combo;
    QPushButton *start_button;
    QPushButton *same_button, *changed_button, *up_button, *down_button;
    QSpinBox *number_spin;
    QPushButton *is_button, *is_off_button;
    QLabel *ask_label, *is_label;
    QPushButton *undo_button;
    QLabel *steer_label;
    QPushButton *across_button, *down_way_button;
    ui::StatusLine *count_line;
    QTableWidget *table;
    QSpinBox *set_spin;
    QPushButton *follow_button, *who_button;
    QPushButton *set_button, *name_button, *trigger_button, *memory_button;
    int worded = -1; // 1: the buttons read as for a flag; 0: as for a number
    ui::StatusLine *message;
    std::string steer_said; // the news of the d-pad already shown
    std::vector<corrupt::ValueHit> shown;
    bool game_loaded = false;
    bool filling = false;

    enum { kAddress, kWas, kNow, kColumns };
};
