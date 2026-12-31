#pragma once
#include <QWidget>

#include "corrupt/recipe_areas.h"

#include <functional>
#include <optional>
#include <vector>

struct MemorySource;
class QLabel;
class QMenu;
class QPushButton;
class QTreeWidget;
class QTreeWidgetItem;

// The Memory page's Areas list (the areas plan, UX-12 to UX-15): the places of one memory
// the recipe works on, each with the rules on it and the paint inside it. The view's
// selection is listed first, as an area not kept yet: naming it, adding a rule to it or
// painting in it keeps it in the recipe. An area is the Where and only that: a rule keeps
// its What, When and How Much.
class AreasList : public QWidget
{
  public:
    explicit AreasList(MemorySource &source, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    void setMemory(corrupt::Target target); // which memory's areas to list
    corrupt::Target memory() const { return target; }
    void refresh(); // from the source; the list is rebuilt only when what it lists changed

    // The view's selection. One of the listed areas: that one is picked. Anything else is
    // listed first as an area not kept yet, under `suggested` or a made-up name.
    void setSelection(const std::optional<corrupt::Region> &where, const QString &suggested = {});
    // Opens the picked area's name for typing (right after a drag, and from Rename).
    void editName();
    bool typingName() const { return editing(); }

    // What's picked: an area, and the line of it (a rule or paint line counts as its area).
    struct Pick
    {
        bool pending = false; // the selection, not an area of the recipe yet
        corrupt::AreaRow::Kind kind = corrupt::AreaRow::Kind::Recipe;
        QString name;
        corrupt::Region where;
        std::optional<size_t> rule; // the rule's index in the recipe, on a rule's line
        bool paint = false;         // on the paint line
    };
    std::optional<Pick> picked() const;
    void pick(const QString &name);                         // an area by its name
    void pickRule(size_t index);                            // a rule's line
    const std::vector<corrupt::AreaRow> &rows() const { return shown; }
    bool hasPending() const { return pending.has_value(); }

    // What the buttons do. Each returns an error, or empty when it worked.
    QString rename(const QString &to); // the picked area; the selection becomes an area by that name
    // The picked area's or the selection's new size (UX-37), as typed: "12", "$C", "64 KB", "16 x 8".
    // The first byte stays and its rules follow; a place rules share becomes an area.
    QString resizeTo(const QString &size);
    // Makes sure the picked place is an area of the recipe or the game: the selection is kept
    // under its name. `name` gets the area's name.
    QString keepPicked(QString *name = nullptr);
    corrupt::Rule ruleFor(corrupt::OpType op) const; // what + Rule starts from, on the picked area
    QString addRule(corrupt::Rule rule);             // onto the picked area (kept first, if it's the selection)
    QString removePicked();                          // the picked rule, paint or area
    QString keepForGame();                           // the picked area into the game's library
    void setRuleOn(size_t index, bool on);
    void setRuleStrength(size_t index, int percent);
    void askRule(corrupt::OpType op, bool compact); // + Rule: the editor on the picked area, then addRule
    void editRule(size_t index);                    // a rule's line double-clicked: the full editor

    std::function<void(const corrupt::Region &)> onShow;       // show this place in the view
    std::function<void(const QString &text, bool error)> onSay; // a line for the page's status
    std::function<void()> onPicked;                             // another area is picked, or the areas changed
    // Dialogs, so tests can answer them: a yes/no question, and the rule editor (the rule as
    // edited, or nothing when cancelled).
    std::function<bool(const QString &title, const QString &question)> confirm;
    std::function<std::optional<corrupt::Rule>(const corrupt::Rule &rule, const QString &title, bool compact,
                                               std::optional<corrupt::OpType> op)>
        edit;

  private:
    enum Role
    {
        RowRole = Qt::UserRole, // index into `shown`, or -1 for the selection
        RuleRole,               // the rule's index in the recipe, on a rule's line
        PaintRole,              // true on the paint line
    };
    QString renamePick(const Pick &pick, const QString &to);
    QString resizePick(const Pick &pick, const QString &size);
    void resizeTyped(const Pick &pick, const QString &typed, bool by_return); // and says what went wrong
    void finishTyping(); // keeps a name being typed, if one was typed, and closes its field
    void rebuild();
    void updateTexts();
    void pickChanged();
    void say(const QString &text, bool error = false);
    bool editing() const;
    QTreeWidgetItem *areaItem(QTreeWidgetItem *item) const; // the area's line of any line
    QString structure() const;
    // Reordering by dragging (UX-16): a rule among its area's rules, a recipe's area among the
    // recipe's areas. The recipe changes; the list is made anew from it.
    bool canDrop(QTreeWidgetItem *dragged, QTreeWidgetItem *onto) const;
    void dropLine(QTreeWidgetItem *dragged, QTreeWidgetItem *onto, bool below);

    MemorySource &source;
    corrupt::Target target = corrupt::Target::WRAM;
    std::vector<corrupt::AreaRow> shown;
    std::optional<corrupt::Region> pending;
    QString pending_name;
    QString suggested_name; // what the selection would be called, if nobody types another
    QString shown_structure = QStringLiteral("stale");
    std::optional<QString> typed_name; // a name just typed in the list, until its field closes
    bool filling = false;
    bool second_click_due = false; // the lines stay where they are for a double-click
    bool clicked = false; // showing the place of a line just clicked
    int settling = 0; // several steps of one change: the page hears what's picked once, at the end

    QLabel *heading;
    QLabel *empty_hint;
    QTreeWidget *tree;
    QPushButton *add_rule_button;
    QMenu *add_rule_menu;
    QPushButton *rename_button;
    QPushButton *keep_button;
};
