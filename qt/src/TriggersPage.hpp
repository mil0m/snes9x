#pragma once
#include <QDialog>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

#include "CorruptionControl.hpp"

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTimer;
namespace ui
{
class StatusLine;
}

// Triggers (UX-25): the game's memory triggers (#90) in one list, each with a mark that is lit
// while it is true. A trigger is made here from an address someone knows (a RAM map says $7E0072);
// the Find page makes one from a place it found.
class TriggersPage : public QWidget
{
  public:
    explicit TriggersPage(CorruptionControl &control, QWidget *parent = nullptr);
    void refresh(const PanelStatus &status); // reads the library again now and then
    void look();                             // what the triggers read now

    std::function<void(corrupt::Target target, uint32_t first, uint32_t last)> onShowInMemory;
    // The trigger window and the question before a delete (dialogs; tests answer them).
    struct Asked
    {
        std::string name;
        corrupt::MemoryTrigger trigger;
    };
    std::function<std::optional<Asked>(const std::string &was, const corrupt::MemoryTrigger &start)> ask;
    std::function<bool(const QString &title, const QString &question)> confirm;

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    // By value: the list, and what a name points into, may be filled again while a window is open.
    void edit(std::string was);
    void remove(std::string name);
    void fill(std::vector<TriggerLook> looks);
    void say(const std::string &error, const QString &done = {});
    const TriggerLook *selected() const;
    void select(const std::string &name);
    void enable();

    enum Columns
    {
        kName,
        kReads,
        kWhile,
        kNow,
        kRemove,
        kColumns,
    };
    CorruptionControl &control;
    QTimer *timer;
    QPushButton *add_button, *edit_button, *memory_button;
    QTableWidget *table;
    QLabel *empty_label;
    QWidget *actions_row;
    ui::StatusLine *message;
    std::vector<TriggerLook> shown;
    PanelStatus last;
    std::string shown_game;
    int ticks = 0;
    int mark_size = 16;
    unsigned marks_on = 0; // the background the marks were drawn for
};

// + Trigger and Edit: the name, the place and when it is true, checked as it is typed, with
// what the place holds right now.
class TriggerDialog : public QDialog
{
  public:
    // `was`: the trigger being changed, empty for a new one.
    TriggerDialog(CorruptionControl &control, const std::string &was, const corrupt::MemoryTrigger &start,
                  QWidget *parent = nullptr);
    TriggersPage::Asked asked() const;
    void look(); // checks it and reads the place

  private:
    enum Kind
    {
        kFlag,
        kSmall,
        kBig,
    };
    void fillAreas(const std::string &chosen);
    void areaPicked();
    void showKind();
    corrupt::Target target() const;
    const corrupt::Region *area() const;
    int kind() const;
    // What is wrong with it as typed, or nothing.
    QString wrong() const;

    CorruptionControl &control;
    std::string was;
    corrupt::MemoryTriggers taken;
    corrupt::Regions regions;
    QFormLayout *form;
    QLineEdit *name, *address, *values; // `values`: a list, for “is one of” (UX-39)
    QComboBox *memory, *place, *kind_combo, *bit, *flag, *test;
    QSpinBox *value;
    QWidget *number_row;
    ui::StatusLine *now;
    QPushButton *ok;
};
