#pragma once
#include <QDialog>
#include <QPointer>
#include <QWidget>

#include "FunctionSource.hpp"

#include <functional>
#include <optional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class EffectView;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTableWidgetItem;
class QSlider;
class QTimer;
namespace ui
{
class StatusLine;
}

// Kill switches (#34) and what came after (#58, #59): the functions the game runs, busiest now
// first. Tick one off and the game skips it; name it for everyone using the library; protect
// it from other corruption; put it on a hotkey and keep it in the recipe; see its code in the
// ROM. While open it updates twice a second in place (rows keep their order, and the filters
// apply, until it's shown again or a filter changes, so nothing moves under the mouse).
class FunctionsPage : public QWidget
{
  public:
    explicit FunctionsPage(FunctionSource &source, QWidget *parent = nullptr);
    ~FunctionsPage() override;
    std::function<void(bool one)> onWorn; // Worn CPU (#138), a single place at a time (#140)
    void refresh();    // reload, busiest now first
    void updateRows(); // the same rows, their numbers and states now (the timer, twice a second)
    void openWhatIf(std::optional<size_t> who); // the pictures window: whatever can happen, or to that character (#131)
    void rename(int row, const QString &name); // your name for that row's function; empty removes it

    // Show in ROM: the memory viewer on the ROM, the Functions overlay, these bytes selected.
    std::function<void(uint32_t first, uint32_t last)> onShowInRom;

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override; // the audition's key, in the table

  private:
    void fill(int row, const FunctionRow &r);
    void itemChanged(QTableWidgetItem *item); // a box in Off or Guard
    void offChanged(QTableWidgetItem *item);
    void guardChanged(QTableWidgetItem *item);
    void selectionChanged();
    void applyFilter();
    void keepSelected();
    void skipChanged(int percent);
    void findEffects(); // what does each do (#106)
    void updateSurprise(); // (#109)
    void addRotMenu();     // (#113)
    void updateEffects();
    void showEffect(const FunctionRow *r); // the two pictures beside the selected one's settings
    void forgetSelected();
    void nameSelected();
    void protectChanged();
    void showSelected();
    // Audition (#95): hold H, or the button, and the selected function is off; let go and it's back.
    void auditionSelected();
    void endAudition();
    void showHeld(uint32_t entry, bool off);
    void changeSelected();
    int selectedRow() const;
    void say(const QString &text, int tone = 0); // ui::Tone as int, to keep UiKit out of here

    FunctionSource &source;
    std::vector<FunctionRow> shown;
    bool without_grew = false;
    bool in_play_grew = false; // an In play cell outgrew its column
    std::optional<uint32_t> held; // off while the key or the button is down
    bool holding = false;         // one of them is down (the selected one may not be possible)
    bool filling = false;
    bool selecting = false; // the controls are being set from the selected row
    QTimer *timer;
    QLabel *empty_label;
    ui::StatusLine *not_running;
    QLineEdit *filter;
    QComboBox *show_filter; // which functions (#72)
    QLabel *count;          // "12 of 545" while some are hidden
    QTableWidget *table;
    QWidget *details;
    QLabel *selected_label;
    QLineEdit *name;
    QCheckBox *protect;
    QCheckBox *deep;
    QComboBox *hotkey;
    QComboBox *gate; // the trigger the switch follows (#110)
    void gateChanged();
    QCheckBox *start_off;
    QCheckBox *timer_check;
    QDoubleSpinBox *timer_for;
    QDoubleSpinBox *timer_every;
    QPushButton *keep_button;
    QPushButton *forget_button;
    QPushButton *show_button;
    QPushButton *hold_button;
    QPushButton *effects_button; // #106
    QPushButton *surprise_button; // #109
    QPushButton *what_if_button;  // #117
    QPushButton *worn_button;     // #138
    QPushButton *knobs_button;    // #126
    QPointer<QDialog> knobs;
    QPointer<QDialog> what_if;
    QPushButton *rot_button;      // #113
    std::vector<std::pair<int, QAction *>> rot_paces; // seconds
    QAction *rot_stop, *rot_last, *rot_mend;
    int surprise_seen = -1;
    bool surprise_were = false;
    int effects_seen = -1;       // the finished look the page has shown
    bool effects_were = false;   // one is on
    EffectView *effect_view;
    QSlider *skip_slider; // #105
    QLabel *skip_text;
    QPushButton *change_button;
    QPushButton *stand_in_button; // #116
    ui::StatusLine *message;
};
