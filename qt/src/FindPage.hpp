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
class FindPage : public QWidget
{
  public:
    static constexpr size_t kListed = 200; // places listed at most

    explicit FindPage(CorruptionControl &control, QWidget *parent = nullptr);
    void refresh(const PanelStatus &status);

    std::function<void(uint32_t first, uint32_t last)> onShowInMemory; // the Memory page, that place selected
    // The name for a place, or nothing when cancelled (a dialog; tests answer it).
    std::function<std::optional<QString>(const QString &title, const QString &label)> askName;

  private:
    void answer(corrupt::ValueTest test);
    void show(const FindState &state, bool game_loaded);
    void fill(const FindState &state);
    std::optional<corrupt::ValueHit> selected() const;
    int width() const; // the size chosen: 1 or 2
    void say(const std::string &error, const QString &done = {});

    CorruptionControl &control;
    QComboBox *size_combo;
    QPushButton *start_button;
    QPushButton *same_button, *changed_button, *up_button, *down_button;
    QSpinBox *number_spin;
    QPushButton *is_button;
    QPushButton *undo_button;
    ui::StatusLine *count_line;
    QTableWidget *table;
    QSpinBox *set_spin;
    QPushButton *set_button, *name_button, *memory_button;
    ui::StatusLine *message;
    std::vector<corrupt::ValueHit> shown;
    bool game_loaded = false;
    bool filling = false;

    enum { kAddress, kWas, kNow, kColumns };
};
