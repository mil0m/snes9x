#pragma once
#include <QPlainTextEdit>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "CorruptionControl.hpp"

class QLabel;
class QPushButton;
class QTableWidget;
class QTimer;
namespace ui
{
class StatusLine;
}

// How deep a script's line sits, in fours: what is open before it, `else` and `end` one less.
int script_depth(const QStringList &before, const QString &line);

// The script's text field: Return keeps the depth of the block, Tab is four spaces.
class ScriptEdit : public QPlainTextEdit
{
  public:
    using QPlainTextEdit::QPlainTextEdit;
    std::function<void()> onLeft; // the keyboard went elsewhere

  protected:
    void keyPressEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
};

// Script (UX-41): the recipe's script as text, used as soon as it makes sense; until then the last
// version that did goes on. Beside it, what each variable and trigger of its own is right now.
class ScriptPage : public QWidget
{
  public:
    explicit ScriptPage(CorruptionControl &control, QWidget *parent = nullptr);
    void refresh(const PanelStatus &status);
    void look();  // the text, if it changed elsewhere, and the values
    void apply(); // use what is typed, now
    void insertTrigger(const QString &name);
    void insertExample(int which);

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void changeEvent(QEvent *event) override;

  private:
    void showValues(const ScriptLook &look);
    void markLine(int line);
    void sayHow();
    QString jumpTrigger();
    QString freeName(const QString &wanted, bool trigger) const;

    CorruptionControl &control;
    ScriptEdit *edit;
    QPushButton *trigger_button, *example_button;
    QTableWidget *values;
    QLabel *values_empty, *values_note;
    ui::StatusLine *message;
    QTimer *looking, *typing;
    std::string known;     // the recipe's text, as last loaded or set
    uint64_t recipe = 0;   // which recipe that was
    bool loading = false, usable = false;
    std::optional<corrupt::ScriptError> error;
    std::vector<QString> shown_names;
};
