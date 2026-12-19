#pragma once
#include "corrupt/memory.h"
#include "corrupt/strength_map.h"

#include <QDialog>
#include <functional>
#include <vector>

class QComboBox;
class QLabel;
class QTableWidget;

// A rule's strength map (UX-19): inputs that set, raise or lower its strength while you play.
// One row an input: the input (a key or button, or the game pad's), what it does, the value,
// and a bin. Every change is applied at once through onChanged.
class StrengthMapDialog : public QDialog
{
  public:
    // `target`: the rule's memory; Revert is greyed where it doesn't suit (UX-21).
    StrengthMapDialog(const QString &rule_name, std::vector<corrupt::StrengthMapEntry> map, corrupt::Target target,
                      QWidget *parent = nullptr);

    const std::vector<corrupt::StrengthMapEntry> &map() const { return entries; }

    // Listens for the front end's next input and calls back with its name ("Keyboard q"), or
    // an empty name when it was Escape. Unset (tests): Map to a Key or Button is greyed.
    std::function<void(std::function<void(QString)>)> listen;
    std::function<void()> stopListening;
    std::function<void(const std::vector<corrupt::StrengthMapEntry> &)> onChanged;

    // The game pad dialog's choice; replaceable in tests. Returns false when cancelled.
    std::function<bool(corrupt::MapInput &)> choosePad;

    void addEntry(); // + Input
    void listenFor(int row); // Map to a Key or Button
    void padFor(int row);    // Map to the Game Pad
    void heard(int row, const QString &key); // what listen() called back with

    // "Keyboard q", "P2: A", "Unassigned"; with_not: "Not held: …" when it counts while up.
    static QString inputText(const corrupt::MapInput &input, bool with_not = true);
    static QString changeTip(corrupt::MapChange change, bool not_held = false);

  protected:
    void done(int result) override;

  private:
    void rebuild();
    void showInput(int row);
    void fitColumns();
    void labelChanges(QComboBox *change, bool not_held); // the choices' words and tips // its button's words and menu, after the input changed
    void changed();
    std::vector<corrupt::StrengthMapEntry> entries;
    QTableWidget *table;
    QLabel *empty;
    int listening = -1;
    corrupt::Target target;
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
