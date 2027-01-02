#pragma once
#include "corrupt/memory.h"
#include "corrupt/memory_trigger.h"
#include "corrupt/strength_map.h"
#include "corrupt/trigger.h"

#include <QDialog>
#include <functional>
#include <vector>

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QTableWidget;

// A rule's strength map (UX-19): inputs that set, raise or lower its strength while you play.
// One row an input: the input (a key or button, or the game pad's), what it does, the value,
// and a bin. Every change is applied at once through onChanged.
class StrengthMapDialog : public QDialog
{
  public:
    // `target`: the rule's memory; Revert is greyed where it doesn't suit (UX-21). `reset`: the
    // base strength on reset, 0..100 or -1 for none (UX-23); `strength`: the rule's now, 0..100,
    // what the base starts at.
    StrengthMapDialog(const QString &rule_name, std::vector<corrupt::StrengthMapEntry> map, int reset, int strength,
                      corrupt::Target target, QWidget *parent = nullptr);

    // The same window for the inputs that reset the whole recipe (UX-40): a list of inputs, with
    // nothing to change or set; every change goes to onInputs.
    StrengthMapDialog(const std::vector<corrupt::MapInput> &inputs, QWidget *parent = nullptr);
    std::function<void(const std::vector<corrupt::MapInput> &)> onInputs;

    const std::vector<corrupt::StrengthMapEntry> &map() const { return entries; }
    int reset() const { return base; }

    // Listens for the front end's next input and calls back with its name ("Keyboard q"), or
    // an empty name when it was Escape. Unset (tests): Map to a Key or Button is greyed.
    std::function<void(std::function<void(QString)>)> listen;
    std::function<void()> stopListening;
    std::function<void(const std::vector<corrupt::StrengthMapEntry> &, int reset)> onChanged;

    // Only while (UX-43): the trigger the rule waits for, at the top. The rule's When says what it
    // is now, and whether it can wait at all (not as the run starts, nor each time a trigger turns).
    void setWhen(const corrupt::Trigger &when);
    std::function<void(const std::string &name, bool negated)> onOnlyWhile; // empty: always

    // The game pad dialog's choice; replaceable in tests. Returns false when cancelled.
    std::function<bool(corrupt::MapInput &)> choosePad;

    void addEntry(); // + Input
    void listenFor(int row); // Map to a Key or Button
    void padFor(int row);    // Map to the Game Pad
    void heard(int row, const QString &key); // what listen() called back with
    // The game's memory triggers (#92), for Map to a Trigger. Until it is called, a trigger
    // input isn't said to be missing.
    void setTriggers(corrupt::MemoryTriggers triggers, std::vector<std::string> scripted = {}); // and the script's own (UX-41)
    void triggerFor(int row, const std::string &name); // Map to a Trigger: that one

    // "Keyboard q", "P2: A", "Unassigned"; with_not: "Not held: …" when it counts while up.
    static QString inputText(const corrupt::MapInput &input, bool with_not = true);
    // trigger (#92): said for a trigger, true and false in place of held and released.
    static QString changeTip(corrupt::MapChange change, bool not_held = false, bool trigger = false);

  protected:
    void done(int result) override;

  private:
    void rebuild();
    void showInput(int row);
    void fitColumns();
    void labelChanges(QComboBox *change, const corrupt::MapInput &input); // the choices' words and tips
    QString tipForNot(const corrupt::MapInput &input) const;
    QString rowText(const corrupt::MapInput &input) const; // inputText, and a trigger the game doesn't have
    void changed();
    void setBase(int value); // -1: none
    std::vector<corrupt::StrengthMapEntry> entries;
    int base = -1;
    bool only_inputs = false; // the reset's
    void fillOnlyWhile();
    corrupt::Trigger when;
    QLabel *intro;
    QLabel *while_label;
    QComboBox *while_combo;
    QPushButton *add;
    QDialogButtonBox *box;
    QCheckBox *reset_on;
    QSlider *reset_slider;
    QSpinBox *reset_value;
    QTableWidget *table;
    QLabel *empty;
    void stopHearing();
    int listening = -1;
    corrupt::Target target;
    corrupt::MemoryTriggers game_triggers;
    std::vector<std::string> scripted;
    bool triggers_known = false;
};

// Which pad and which button (UX-19): P1 to P5 or any, and one of the SNES pad's twelve.
class PadDialog : public QDialog
{
  public:
    explicit PadDialog(const corrupt::MapInput &start, QWidget *parent = nullptr);
    corrupt::MapInput input() const;

  private:
    QComboBox *pad;
    uint16_t button = 0;
};
