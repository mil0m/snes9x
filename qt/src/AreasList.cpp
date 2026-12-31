#include "AreasList.hpp"
#include "MemoryViewer.hpp"
#include "RuleEditor.hpp"
#include "UiKit.hpp"
#include "corrupt/rule_text.h"

#include <QAbstractItemDelegate>
#include <QApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMimeData>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QTimer>
#include <QDropEvent>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <cmath>

using namespace corrupt;

namespace
{

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

// The tree, so the list can tell when a name is being typed (it isn't refilled then), and
// whose drops move rules and areas in the recipe (UX-16) instead of moving its lines: the list
// is made anew from the recipe.
class Tree : public QTreeWidget
{
  public:
    using QTreeWidget::QTreeWidget;
    std::function<bool(QTreeWidgetItem *dragged, QTreeWidgetItem *onto)> can_drop;
    std::function<void(QTreeWidgetItem *dragged, QTreeWidgetItem *onto, bool below)> dropped;
    std::function<bool(QTreeWidgetItem *line)> can_size; // whether its size can be typed
    bool typing_size = false; // the field open last is a size, not a name

  protected:
    // The name and the size can be typed (UX-36, UX-37), each as what it is; the size only by a
    // double-click on it. The edit key means the name wherever on the line the last click was.
    bool edit(const QModelIndex &index, EditTrigger trigger, QEvent *event) override
    {
        bool size = index.column() == 1 && trigger != EditKeyPressed;
        if (index.column() > 1 || (size && !(can_size && can_size(itemFromIndex(index)))))
            return false;
        if (typing()) // one at a time; `typing_size` is about the open one
            return QTreeWidget::edit(index, trigger, event);
        bool opened = QTreeWidget::edit(size ? index : index.siblingAtColumn(0), trigger, event);
        if (opened && typing())
        {
            typing_size = size;
            if (auto field = editor())
                field->setAccessibleName(size ? QObject::tr("Size of the area") : QObject::tr("Name of the area"));
        }
        return opened;
    }
    void dragEnterEvent(QDragEnterEvent *e) override
    {
        QTreeWidget::dragEnterEvent(e); // the auto-scroll and the line where it would go
        // Its own lines only; what may go where is up to dragMoveEvent.
        if (e->mimeData() && e->mimeData()->hasFormat(model()->mimeTypes().value(0)))
            e->acceptProposedAction();
        else
            e->ignore();
    }
    void dragMoveEvent(QDragMoveEvent *e) override
    {
        QTreeWidget::dragMoveEvent(e); // the line where it would go
        if (can_drop && can_drop(currentItem(), itemAt(e->position().toPoint())))
            e->accept();
        else
            e->ignore();
    }
    void dropEvent(QDropEvent *e) override
    {
        QPoint at = e->position().toPoint();
        QTreeWidgetItem *onto = itemAt(at), *dragged = currentItem();
        e->setDropAction(Qt::IgnoreAction);
        e->accept();
        stopAutoScroll();
        setState(NoState);
        viewport()->update();
        if (dropped && onto && dragged && can_drop && can_drop(dragged, onto))
            dropped(dragged, onto, at.y() > visualItemRect(onto).center().y());
    }

  public:
    int columnWish(int column) const { return sizeHintForColumn(column); }
    bool typing() const { return state() == QAbstractItemView::EditingState; }
    // Closes the name or size being typed and returns what was typed so far.
    QString stopTyping()
    {
        QString typed;
        if (!typing())
            return typed;
        if (auto e = editor())
        {
            typed = e->text().trimmed();
            closeEditor(e, QAbstractItemDelegate::RevertModelCache);
        }
        return typed;
    }
    QLineEdit *editor() const // the open field, not a rule's Strength
    {
        for (auto e : viewport()->findChildren<QLineEdit *>())
            if (!qobject_cast<QAbstractSpinBox *>(e->parentWidget()))
                return e;
        return nullptr;
    }
};

// "64 × 32", "4,096 bytes": how big a place is, for the list's second column.
QString sizeText(const Region &where)
{
    if (where.bits != 0xFF && where.length() == 1) // a flag (#90)
    {
        int b = single_bit(where.bits);
        return b >= 0 ? QObject::tr("bit %1").arg(b) : QObject::tr("some bits");
    }
    if (where.shape)
        return where.shape->bytes() == 1 ? QObject::tr("1 byte")
                                         : QObject::tr("%1 bytes").arg(QLocale().toString(qulonglong(where.shape->bytes())));
    if (where.rect)
        return QString("%1 × %2").arg(where.rect->width).arg(where.rect->height);
    // Short for the big ones (a whole ROM): the tooltip has the exact place.
    if (where.length() >= 0x10000 && where.length() % 1024 == 0)
        return QObject::tr("%1 KB").arg(QLocale().toString(qulonglong(where.length() / 1024)));
    return where.length() == 1 ? QObject::tr("1 byte") : QObject::tr("%1 bytes").arg(QLocale().toString(qulonglong(where.length())));
}

// A size as the list shows it or a person types it, for corrupt::resized: "4,096 bytes" and
// "4 096" without what groups the digits, and an x for the times sign.
QString plainSize(QString text)
{
    static const QRegularExpression groups(QString::fromUtf8(R"((?<=\d)[,.'’ \x{A0}\x{202F}](?=\d{3}(\D|$)))"));
    text.replace(groups, QString());
    text.replace(QChar(0xD7), 'x');
    text.replace(QChar(0xA0), ' ');
    text.replace(QChar(0x202F), ' ');
    return text;
}

QString sizeTip(const Region &where, const QString &line)
{
    if (!can_resize(where))
        return line;
    return line + "\n" + (where.rect ? QObject::tr("Double-click the size to change it: width x height, such as 16 x 8. The top-left byte stays.")
                                     : QObject::tr("Double-click the size to change it: 12, $C or 64 KB. The first byte stays."));
}

// What the list's remembered contents are set to, to have it filled anew.
const QString kStale = QStringLiteral("stale");

QString bytesText(size_t n)
{
    return n == 1 ? QObject::tr("1 byte") : QObject::tr("%1 bytes").arg(QLocale().toString(qulonglong(n)));
}

} // namespace

AreasList::AreasList(MemorySource &source, QWidget *parent) : QWidget(parent), source(source)
{
    setObjectName("areas_list");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    // The heading with the picked area's buttons beside it; Add Rule gets the width under the
    // list. Narrow enough for a squeezed Workshop.
    auto head = new QHBoxLayout;
    heading = ui::heading(tr("Areas"), this);
    heading->setObjectName("areas_heading");
    head->addWidget(heading, 1);
    layout->addLayout(head);

    empty_hint = new QLabel(tr("No areas yet. Drag on the picture to pick a place (or press Select All), name it "
                               "here, then add a rule to it or paint in it."),
                            this);
    empty_hint->setObjectName("areas_empty");
    empty_hint->setWordWrap(true);
    ui::setTone(empty_hint, ui::Tone::Secondary);
    layout->addWidget(empty_hint);

    auto t = new Tree(this);
    tree = t;
    tree->setObjectName("areas");
    tree->setColumnCount(3); // the line, its size or Strength, its bin (UX-5)
    tree->setHeaderHidden(true);
    tree->setRootIsDecorated(false);
    tree->setIndentation(14);
    tree->setUniformRowHeights(false);
    tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    tree->setTextElideMode(Qt::ElideRight);
    tree->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
    tree->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    tree->header()->resizeSection(2, ui::rowBinWidth(tree));
    tree->setAccessibleName(tr("Areas of this memory"));
    tree->setToolTip(tr("The places of this memory the recipe works on, each with the rules on it and the paint in "
                        "it. Click one to see it on the picture; double-click its name or its size to change it. The "
                        "selection is listed first until it's kept. Drag a rule up or down in its area, or an "
                        "area above or below another: rules work top to bottom."));
    // Reordering (UX-16): only the recipe's areas and the rules have DragEnabled (rebuild).
    tree->setDragDropMode(QAbstractItemView::InternalMove);
    tree->setDefaultDropAction(Qt::MoveAction);
    tree->setDropIndicatorShown(true);
    tree->invisibleRootItem()->setFlags(tree->invisibleRootItem()->flags() & ~Qt::ItemIsDropEnabled);
    t->can_drop = [this](QTreeWidgetItem *dragged, QTreeWidgetItem *onto) { return canDrop(dragged, onto); };
    t->can_size = [this](QTreeWidgetItem *line) {
        if (!line || line->parent())
            return false;
        int row = line->data(0, RowRole).toInt();
        if (row < 0)
            return pending && can_resize(*pending);
        return size_t(row) < shown.size() && shown[size_t(row)].kind != AreaRow::Kind::Paint && can_resize(shown[size_t(row)].where);
    };
    t->dropped = [this](QTreeWidgetItem *dragged, QTreeWidgetItem *onto, bool below) { dropLine(dragged, onto, below); };
    layout->addWidget(tree, 1);

    add_rule_button = new QPushButton(ui::icon("chevron-down"), tr("+ Rule"), this);
    add_rule_button->setObjectName("area_add_rule");
    add_rule_button->setAccessibleName(tr("Add a rule"));
    add_rule_button->setLayoutDirection(Qt::RightToLeft); // the chevron after the words
    add_rule_button->setAutoDefault(false);
    add_rule_button->setToolTip(tr("Add a rule to the picked area: choose what it does, then adjust it. The "
                                   "selection is kept as an area when it gets its first rule."));
    add_rule_menu = new QMenu(add_rule_button);
    add_rule_menu->setObjectName("area_rule_menu");
    add_rule_menu->setToolTipsVisible(true);
    connect(add_rule_button, &QPushButton::clicked, this, [this] {
        add_rule_menu->popup(add_rule_button->mapToGlobal(QPoint(0, add_rule_button->height())));
    });
    auto icon_button = [this](const char *icon, const char *name, const QString &label, const QString &tip) {
        auto b = new QPushButton(ui::icon(icon), QString(), this);
        b->setObjectName(name);
        b->setAccessibleName(label);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        return b;
    };
    rename_button = icon_button("pencil", "area_rename", tr("Name the area"),
                                tr("Name the picked area: type the name in the list and press Return. Rules on it "
                                   "follow. Naming the selection keeps it as an area of this recipe."));
    keep_button = icon_button("bookmark", "area_keep", tr("Keep for this game"),
                              tr("Keep for This Game: move the picked area into the game's library, where every "
                                 "recipe (and everyone sharing the library) can use it"));
    head->addWidget(rename_button);
    auto foot = new QHBoxLayout;
    foot->addWidget(add_rule_button, 1);
    foot->addWidget(keep_button);
    layout->addLayout(foot);

    confirm = [this](const QString &title, const QString &question) {
        return QMessageBox::question(this, title, question) == QMessageBox::Yes;
    };
    edit = [this](const Rule &rule, const QString &title, bool compact, std::optional<OpType> op) -> std::optional<Rule> {
        SizedMemory sizes;
        sizes.sizes = this->source.sizes();
        RuleEditor editor(rule, this->source.regions(), sizes, this);
        editor.setAreas(this->source.areas());
        editor.setTriggers(this->source.triggers(), this->source.scriptTriggers());
        std::vector<std::pair<uint32_t, QString>> engines;
        for (auto &[site, name] : this->source.scriptChoices())
            engines.push_back({ site, qs(name) });
        editor.setScriptEngines(engines);
        std::vector<std::pair<uint32_t, QString>> states;
        for (auto &[site, name] : this->source.stateChoices())
            states.push_back({ site, qs(name) });
        editor.setStateJumps(states);
        editor.setWords(this->source.wordsKnown());
        editor.setRamKinds(this->source.ramKinds());
        editor.setRamShowing(this->source.ramShowing());
        if (op)
            editor.setOp(*op);
        editor.setCompact(compact);
        editor.setTryer(this->source.ruleTryer());
        editor.setWindowTitle(title);
        if (editor.exec() != QDialog::Accepted)
            return std::nullopt;
        return editor.rule();
    };

    connect(tree, &QTreeWidget::currentItemChanged, this, [this] {
        if (!filling) // being refilled: what's picked is settled when that's done
            pickChanged();
    });
    auto show = [this](QTreeWidgetItem *) {
        if (auto p = picked(); p && onShow)
        {
            clicked = true;
            onShow(p->where);
            clicked = false;
        }
    };
    connect(tree, &QTreeWidget::itemClicked, this, show);
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
        if (item->data(0, RuleRole).isValid())
            editRule(size_t(item->data(0, RuleRole).toULongLong()));
    });
    connect(tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int column) {
        if (filling || column != 0 || !item->data(0, RuleRole).isValid())
            return;
        setRuleOn(size_t(item->data(0, RuleRole).toULongLong()), item->checkState(0) == Qt::Checked);
    });
    // A name typed in the list. Return keeps it, changed or not: the selection becomes an
    // area under the made-up name too. Clicking away keeps it only if something was typed, so
    // looking around the picture doesn't fill the recipe with areas.
    connect(tree->itemDelegate(), &QAbstractItemDelegate::commitData, this, [this](QWidget *editor) {
        if (auto line = qobject_cast<QLineEdit *>(editor))
            typed_name = line->text().trimmed();
    });
    connect(tree->itemDelegate(), &QAbstractItemDelegate::closeEditor, this,
            [this](QWidget *, QAbstractItemDelegate::EndEditHint hint) {
                if (!typed_name)
                    return;
                QString typed = *typed_name;
                typed_name.reset();
                auto p = picked();
                bool by_return = hint != QAbstractItemDelegate::NoHint && hint != QAbstractItemDelegate::RevertModelCache;
                if (static_cast<Tree *>(tree)->typing_size) // UX-37
                {
                    shown_structure = kStale; // the list shows the size as typed: put the real one back
                    QTimer::singleShot(0, this, [this, typed, pick = p, by_return] {
                        if (pick)
                            resizeTyped(*pick, typed, by_return);
                        refresh();
                    });
                    return;
                }
                if (!p || (!by_return && typed == p->name))
                {
                    shown_structure = kStale;
                    QTimer::singleShot(0, this, [this] { refresh(); });
                    return;
                }
                QTimer::singleShot(0, this, [this, typed, pick = *p] {
                    if (auto err = renamePick(pick, typed); !err.isEmpty())
                    {
                        say(tr("Couldn't name it: %1").arg(err), true);
                        shown_structure = kStale; // the list shows the name as typed: put the real one back
                        refresh();
                    }
                });
            });
    connect(rename_button, &QPushButton::clicked, this, [this] { editName(); });
    connect(keep_button, &QPushButton::clicked, this, [this] {
        if (auto err = keepForGame(); !err.isEmpty())
            say(tr("Couldn't keep it: %1").arg(err), true);
    });
    setMemory(target);
}

QSize AreasList::sizeHint() const
{
    // Room for a rule's line beside its Strength when the window has it; it can be narrower.
    return QSize(300, QWidget::sizeHint().height());
}

void AreasList::say(const QString &text, bool error)
{
    if (onSay)
        onSay(text, error);
}

bool AreasList::editing() const
{
    return static_cast<const Tree *>(tree)->typing();
}

void AreasList::setMemory(Target t)
{
    static_cast<Tree *>(tree)->stopTyping(); // a name being typed was for the other memory
    target = t;
    heading->setToolTip(tr("The places of %1 this recipe works on").arg(target_name(t)));
    pending.reset();
    suggested_name.clear();

    // What a rule can do, as the rule editor's What has it; the code ones only for the ROM, the states only for work RAM.
    add_rule_menu->clear();
    for (auto &group : opGroups())
    {
        if (auto only = group.ops.empty() ? std::nullopt : opMemory(group.ops.front()); only && t != *only)
            continue;
        auto title = add_rule_menu->addAction(group.heading);
        title->setEnabled(false);
        title->setToolTip(group.tip);
        QFont bold = title->font();
        bold.setBold(true);
        title->setFont(bold);
        for (auto op : group.ops)
        {
            if (!opWorksOn(op, t))
                continue;
            auto action = add_rule_menu->addAction(opLabel(op));
            action->setObjectName(QString("add_%1").arg(op_name(op)));
            action->setToolTip(opTip(op));
            connect(action, &QAction::triggered, this, [this, op] { askRule(op, true); });
        }
    }
    add_rule_menu->addSeparator();
    auto more = add_rule_menu->addAction(tr("More…"));
    more->setObjectName("add_more");
    more->setToolTip(tr("The whole rule editor, starting on the picked area: every setting, a typed range too"));
    connect(more, &QAction::triggered, this, [this] { askRule(OpType::Random, false); });

    shown_structure = kStale;
    refresh();
}

bool AreasList::canDrop(QTreeWidgetItem *dragged, QTreeWidgetItem *onto) const
{
    if (!dragged || !onto || dragged == onto || !dragged->flags().testFlag(Qt::ItemIsDragEnabled))
        return false;
    if (dragged->data(0, RuleRole).isValid()) // a rule: among the rules of its own area
        return onto->data(0, RuleRole).isValid() && areaItem(onto) == areaItem(dragged);
    auto recipe_area = [this](QTreeWidgetItem *item) {
        int row = item ? item->data(0, RowRole).toInt() : -1;
        return item && !item->parent() && row >= 0 && size_t(row) < shown.size() && shown[size_t(row)].kind == AreaRow::Kind::Recipe;
    };
    QTreeWidgetItem *target = areaItem(onto);
    return recipe_area(dragged) && target != dragged && recipe_area(target);
}

void AreasList::dropLine(QTreeWidgetItem *dragged, QTreeWidgetItem *onto, bool below)
{
    if (!canDrop(dragged, onto))
        return;
    std::string err;
    std::optional<size_t> moved_rule;
    QString moved_area;
    if (dragged->data(0, RuleRole).isValid())
    {
        size_t from = dragged->data(0, RuleRole).toULongLong(), at = onto->data(0, RuleRole).toULongLong();
        size_t to = from < at ? (below ? at : at - 1) : (below ? at + 1 : at);
        err = source.moveRule(from, to);
        moved_rule = to;
    }
    else
    {
        // Among the recipe's areas of every memory: this list shows one memory's.
        std::string name = shown[size_t(dragged->data(0, RowRole).toInt())].name;
        QTreeWidgetItem *target = areaItem(onto);
        std::string onto_name = shown[size_t(target->data(0, RowRole).toInt())].name;
        if (onto != target)
            below = true; // over its rules: after it
        auto all = source.areas();
        auto index_of = [&](const std::string &n) {
            return size_t(std::find_if(all.begin(), all.end(), [&](auto &a) { return a.name == n; }) - all.begin());
        };
        size_t from = index_of(name), at = index_of(onto_name);
        if (from >= all.size() || at >= all.size())
            return;
        size_t to = from < at ? (below ? at : at - 1) : (below ? at + 1 : at);
        err = source.moveArea(name, to);
        moved_area = qs(name);
    }
    if (!err.empty())
    {
        say(tr("Couldn't move it: %1").arg(qs(err)), true);
        return;
    }
    // Made anew once the drop is over: the lines it was dragged with go away.
    QTimer::singleShot(0, this, [this, moved_rule, moved_area] {
        refresh();
        if (moved_rule)
            pickRule(*moved_rule);
        else
            pick(moved_area);
    });
}

QString AreasList::structure() const
{
    QString key = pending ? QString("P:%1;").arg(pending_name) : QString();
    for (auto &row : shown)
    {
        key += QString("%1:%2:").arg(int(row.kind)).arg(qs(row.name));
        for (auto &r : row.rules)
            key += QString("%1,").arg(r.index);
        key += row.painted ? "p;" : ";";
    }
    return key;
}

void AreasList::refresh()
{
    if (editing() || second_click_due)
        return; // a name is being typed: refilling would take the field away
    shown = source.areaRows(target);
    if (pending)
        for (auto &row : shown)
            if (row.kind != AreaRow::Kind::Paint && row.where.same_place(*pending))
            {
                pending.reset(); // the selection is one of the areas now
                suggested_name.clear();
                break;
            }
    if (structure() != shown_structure)
        rebuild();
    else
        updateTexts();
    bool empty = shown.empty() && !pending;
    empty_hint->setVisible(empty);
    tree->setVisible(!empty);
    pickChanged();
}

QTreeWidgetItem *AreasList::areaItem(QTreeWidgetItem *item) const
{
    return item && item->parent() ? item->parent() : item;
}

std::optional<AreasList::Pick> AreasList::picked() const
{
    auto item = tree->currentItem();
    auto top = areaItem(item);
    if (!top)
        return std::nullopt;
    Pick p;
    int row = top->data(0, RowRole).toInt();
    if (row < 0)
    {
        if (!pending)
            return std::nullopt;
        p.pending = true;
        p.name = pending_name;
        p.where = *pending;
        return p;
    }
    if (row >= int(shown.size()))
        return std::nullopt;
    p.kind = shown[size_t(row)].kind;
    p.name = qs(shown[size_t(row)].name);
    p.where = shown[size_t(row)].where;
    if (item->data(0, RuleRole).isValid())
        p.rule = size_t(item->data(0, RuleRole).toULongLong());
    p.paint = item->data(0, PaintRole).toBool();
    return p;
}

void AreasList::rebuild()
{
    // What was picked, to pick it again: the lines are made anew.
    auto before = picked();
    filling = true;
    tree->clear();
    // UX-5: each line that can be removed has its own bin, named for tests and screen readers
    // after what it removes. It picks its line first, so the question names the right thing.
    auto bin = [&](QTreeWidgetItem *line, const QString &name, const QString &what) {
        auto b = ui::rowBin(what, tree);
        b->setObjectName(name);
        connect(
            b, &QPushButton::clicked, this,
            [this, b] {
                for (QTreeWidgetItemIterator it(tree); *it; ++it)
                    if (tree->itemWidget(*it, 2) == b)
                    {
                        tree->setCurrentItem(*it);
                        if (auto err = removePicked(); !err.isEmpty())
                            say(tr("Couldn't remove it: %1").arg(err), true);
                        return;
                    }
            },
            Qt::QueuedConnection);
        tree->setItemWidget(line, 2, b);
    };
    auto area_line = [&](int row, const QString &name, bool editable) {
        auto item = new QTreeWidgetItem(tree);
        item->setData(0, RowRole, row);
        item->setText(0, name);
        item->setFlags(editable ? item->flags() | Qt::ItemIsEditable : item->flags() & ~Qt::ItemIsEditable);
        bool movable = row >= 0 && shown[size_t(row)].kind == AreaRow::Kind::Recipe; // the recipe's order
        item->setFlags(movable ? item->flags() | Qt::ItemIsDragEnabled : item->flags() & ~Qt::ItemIsDragEnabled);
        item->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
        return item;
    };
    if (pending)
    {
        auto item = area_line(-1, pending_name, true);
        QFont italic = item->font(0);
        italic.setItalic(true);
        item->setFont(0, italic);
    }
    for (size_t i = 0; i < shown.size(); i++)
    {
        auto &row = shown[i];
        bool paint_only = row.kind == AreaRow::Kind::Paint;
        auto item = area_line(int(i), paint_only ? tr("Other paint") : qs(row.name), !paint_only);
        if (paint_only)
            item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
        if (row.kind == AreaRow::Kind::Library)
            item->setIcon(0, ui::icon("bookmark"));
        if (paint_only)
        {
            item->setData(0, PaintRole, true);
            bin(item, QString("area_remove_%1").arg(i), tr("Forget the paint that's in no area (asks first)"));
        }
        else if (row.kind == AreaRow::Kind::Recipe)
            bin(item, QString("area_remove_%1").arg(i),
                tr("Remove the area \"%1\". Its rules and paint stay where they are, without the name.").arg(qs(row.name)));
        else if (row.kind == AreaRow::Kind::Library)
            bin(item, QString("area_remove_%1").arg(i),
                tr("Delete \"%1\" from this game's library, for every recipe (asks first)").arg(qs(row.name)));
        for (auto &r : row.rules)
        {
            auto line = new QTreeWidgetItem(item);
            line->setData(0, RowRole, int(i));
            line->setData(0, RuleRole, qulonglong(r.index));
            line->setFlags((line->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled) & ~Qt::ItemIsEditable);
            auto spin = new QSpinBox(tree);
            spin->setRange(0, 100);
            spin->setSingleStep(5);
            spin->setSuffix(tr(" %"));
            spin->setFrame(false);
            spin->setButtonSymbols(QAbstractSpinBox::NoButtons); // room for the rule's words; type, or the arrow keys
            spin->setAlignment(Qt::AlignRight);
            spin->setObjectName(QString("area_strength_%1").arg(r.index));
            spin->setAccessibleName(tr("Strength of %1").arg(qs(r.rule.name)));
            size_t index = r.index;
            connect(spin, &QSpinBox::valueChanged, this, [this, index](int percent) {
                if (!filling)
                    setRuleStrength(index, percent);
            });
            tree->setItemWidget(line, 1, spin);
            bin(line, QString("rule_remove_%1").arg(r.index),
                tr("Remove the rule \"%1\" from the recipe (asks first)").arg(qs(r.rule.name)));
        }
        if (row.painted && !paint_only)
        {
            auto line = new QTreeWidgetItem(item);
            line->setData(0, RowRole, int(i));
            line->setData(0, PaintRole, true);
            line->setFlags(line->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsDragEnabled));
            bin(line, QString("paint_remove_%1").arg(i), tr("Forget the paint in \"%1\" (asks first)").arg(qs(row.name)));
        }
    }
    tree->expandAll();
    shown_structure = structure();
    filling = false;
    updateTexts();
    tree->resizeColumnToContents(1);

    // The same line again, or at least its area.
    if (before)
    {
        QTreeWidgetItem *again = nullptr;
        for (int i = 0; i < tree->topLevelItemCount() && !again; i++)
        {
            auto top = tree->topLevelItem(i);
            int row = top->data(0, RowRole).toInt();
            bool same = before->pending ? row < 0
                                        : row >= 0 && shown[size_t(row)].kind == before->kind &&
                                              qs(shown[size_t(row)].name) == before->name &&
                                              shown[size_t(row)].where.same_place(before->where);
            if (!same)
                continue;
            again = top;
            for (int c = 0; c < top->childCount(); c++)
            {
                auto child = top->child(c);
                if ((before->rule && child->data(0, RuleRole).isValid() &&
                     size_t(child->data(0, RuleRole).toULongLong()) == *before->rule) ||
                    (before->paint && !before->rule && child->data(0, PaintRole).toBool()))
                    again = child;
            }
        }
        if (again)
        {
            QSignalBlocker quiet(tree);
            tree->setCurrentItem(again);
        }
    }
}

void AreasList::updateTexts()
{
    filling = true;
    QColor quiet = ui::toneColor(ui::Tone::Secondary, palette());
    for (int i = 0; i < tree->topLevelItemCount(); i++)
    {
        auto top = tree->topLevelItem(i);
        int row = top->data(0, RowRole).toInt();
        if (row < 0)
        {
            if (!pending)
                continue;
            top->setText(0, pending_name);
            top->setText(1, sizeText(*pending));
            top->setForeground(1, quiet);
            top->setToolTip(0, tr("The selection: %1 in %2. Not an area yet: name it (double-click, type, Return), "
                                  "add a rule to it or paint in it, and it's kept in the recipe.")
                                   .arg(placeText(*pending), target_name(pending->target)));
            top->setToolTip(1, sizeTip(*pending, top->toolTip(0)));
            continue;
        }
        auto &area = shown[size_t(row)];
        QString kind = area.kind == AreaRow::Kind::Recipe    ? tr("An area of this recipe")
                       : area.kind == AreaRow::Kind::Library ? tr("An area kept for this game, for every recipe")
                       : area.kind == AreaRow::Kind::Implied ? tr("Where these rules are. Name it to make it an "
                                                                  "area that can be moved and painted in")
                                                             : tr("Painted bytes that are in no area");
        if (area.kind == AreaRow::Kind::Paint)
        {
            top->setText(1, bytesText(area.painted));
            top->setToolTip(0, kind + tr(": %1, kept in the recipe and put in as every run starts.").arg(bytesText(area.painted)));
        }
        else
        {
            top->setText(1, sizeText(area.where));
            top->setToolTip(0, kind + tr(": %1 in %2.").arg(placeText(area.where), target_name(area.where.target)));
        }
        top->setForeground(1, quiet);
        top->setToolTip(1, area.kind == AreaRow::Kind::Paint ? top->toolTip(0) : sizeTip(area.where, top->toolTip(0)));
        for (int c = 0; c < top->childCount(); c++)
        {
            auto line = top->child(c);
            if (line->data(0, PaintRole).toBool())
            {
                line->setText(0, tr("Paint"));
                line->setText(1, bytesText(area.painted));
                line->setForeground(1, quiet);
                line->setTextAlignment(1, Qt::AlignRight | Qt::AlignVCenter);
                line->setToolTip(0, tr("Painted bytes inside this area: %1, kept in the recipe and put in as "
                                       "every run starts.")
                                        .arg(bytesText(area.painted)));
                continue;
            }
            size_t index = size_t(line->data(0, RuleRole).toULongLong());
            for (auto &r : area.rules)
            {
                if (r.index != index)
                    continue;
                line->setText(0, tr("%1 · %2").arg(opLabel(r.rule.op.type), qs(describe_trigger(r.rule.when))));
                line->setCheckState(0, r.rule.enabled ? Qt::Checked : Qt::Unchecked);
                line->setToolTip(0, tr("%1: %2.\n%3\nThe box turns it on and off; double-click for all its settings.")
                                        .arg(qs(r.rule.name), qs(describe_rule(r.rule)), qs(describe_strength(r.rule))));
                if (auto spin = qobject_cast<QSpinBox *>(tree->itemWidget(line, 1)))
                {
                    int percent = int(std::lround(r.rule.intensity * 100.0));
                    if (!spin->hasFocus() && spin->value() != percent)
                        spin->setValue(percent);
                    spin->setToolTip(tr("Strength: how hard this rule hits, 0 to 100 %. Type a number, or use the arrow keys or the wheel. %1")
                                         .arg(qs(describe_strength(r.rule))));
                }
            }
        }
    }
    // A longer size than the column was made for ("64 bytes" where "1 byte" was) isn't cut off.
    if (static_cast<Tree *>(tree)->columnWish(1) > tree->columnWidth(1))
        tree->resizeColumnToContents(1);
    filling = false;
}

void AreasList::pickChanged()
{
    auto p = picked();
    bool area_line = p && !p->rule && !p->paint;
    add_rule_button->setEnabled(p.has_value());
    rename_button->setEnabled(p && (p->pending || p->kind != AreaRow::Kind::Paint));
    keep_button->setEnabled(p && (p->pending || p->kind == AreaRow::Kind::Recipe || p->kind == AreaRow::Kind::Implied));
    // An area's own line: a name can be taken away (the recipe's, the game's); the selection
    // and a place rules share have none to take.
    if (onPicked && !settling)
        onPicked();
}

void AreasList::finishTyping()
{
    if (!editing())
        return;
    auto p = picked();
    QString typed = static_cast<Tree *>(tree)->stopTyping();
    if (p && static_cast<Tree *>(tree)->typing_size)
    {
        shown_structure = kStale;
        // Once what's happening now is done: it may be a new selection.
        QTimer::singleShot(0, this, [this, typed, pick = *p] { resizeTyped(pick, typed, false); });
        return;
    }
    if (!p || typed.isEmpty() || typed == p->name)
        return;
    if (auto err = renamePick(*p, typed); !err.isEmpty())
        say(tr("Couldn't name it: %1").arg(err), true);
}

void AreasList::setSelection(const std::optional<Region> &where, const QString &suggested)
{
    finishTyping(); // a name being typed was for what was picked before this
    if (!where || where->target != target)
    {
        if (!pending)
            return;
        pending.reset();
        shown_structure = kStale;
        refresh();
        return;
    }
    // One of the areas: it's the one being worked on.
    for (size_t i = 0; i < shown.size(); i++)
    {
        if (shown[i].kind == AreaRow::Kind::Paint || !shown[i].where.same_place(*where))
            continue;
        bool had = pending.has_value();
        pending.reset();
        if (had && clicked)
        {
            // The line above it goes when a second click can't be on its way: it would land on
            // the next line.
            second_click_due = true;
            QTimer::singleShot(QApplication::doubleClickInterval(), this, [this] {
                second_click_due = false;
                refresh();
            });
        }
        else if (had)
            rebuild();
        for (int t = 0; t < tree->topLevelItemCount(); t++)
            if (tree->topLevelItem(t)->data(0, RowRole).toInt() == int(i) && areaItem(tree->currentItem()) != tree->topLevelItem(t))
                tree->setCurrentItem(tree->topLevelItem(t));
        return;
    }
    bool fresh = !pending;
    pending = *where;
    if (!suggested.isEmpty())
        pending_name = suggested;
    else
    {
        if (suggested_name.isEmpty())
            suggested_name = qs(source.freeAreaName());
        pending_name = suggested_name;
    }
    if (fresh || structure() != shown_structure)
        rebuild();
    else
        updateTexts();
    empty_hint->hide();
    tree->show();
    if (tree->topLevelItemCount() && areaItem(tree->currentItem()) != tree->topLevelItem(0))
        tree->setCurrentItem(tree->topLevelItem(0));
}

void AreasList::editName()
{
    auto top = areaItem(tree->currentItem());
    if (!top || !(top->flags() & Qt::ItemIsEditable))
        return;
    tree->setCurrentItem(top);
    tree->editItem(top, 0);
}

void AreasList::pick(const QString &name)
{
    for (int t = 0; t < tree->topLevelItemCount(); t++)
    {
        int row = tree->topLevelItem(t)->data(0, RowRole).toInt();
        if (row >= 0 && qs(shown[size_t(row)].name) == name && shown[size_t(row)].kind != AreaRow::Kind::Paint)
            return tree->setCurrentItem(tree->topLevelItem(t));
    }
}

void AreasList::pickRule(size_t index)
{
    for (int t = 0; t < tree->topLevelItemCount(); t++)
        for (int c = 0; c < tree->topLevelItem(t)->childCount(); c++)
        {
            auto line = tree->topLevelItem(t)->child(c);
            if (line->data(0, RuleRole).isValid() && size_t(line->data(0, RuleRole).toULongLong()) == index)
                return tree->setCurrentItem(line);
        }
}

QString AreasList::rename(const QString &to)
{
    auto p = picked();
    if (!p)
        return tr("pick an area first");
    static_cast<Tree *>(tree)->stopTyping(); // this is the name, whatever was being typed
    return renamePick(*p, to);
}

QString AreasList::renamePick(const Pick &picked_one, const QString &to)
{
    Pick now = picked_one;
    if (now.pending)
    {
        // Kept meanwhile (painting in it, a rule on it): this names that area.
        for (auto &row : source.areaRows(target))
            if (row.kind == AreaRow::Kind::Recipe && row.where.same_place(now.where))
            {
                now.pending = false;
                now.kind = row.kind;
                now.name = qs(row.name);
            }
    }
    const Pick *p = &now;
    std::string name = to.trimmed().toStdString();
    std::string error;
    if (p->pending || p->kind == AreaRow::Kind::Paint)
    {
        // A new area: under a name that's taken it would move that one here instead.
        bool taken = source.regions().count(name) > 0;
        for (auto &a : source.areas())
            taken = taken || a.name == name;
        if (taken)
            return tr("there's already an area called \"%1\"").arg(qs(name));
        error = source.saveArea({ name, p->where });
    }
    else if (name == p->name.toStdString())
        return {};
    else if (p->kind == AreaRow::Kind::Recipe)
        error = source.renameArea(p->name.toStdString(), name);
    else if (p->kind == AreaRow::Kind::Library)
        error = source.renameRegion(p->name.toStdString(), name);
    else // a place rules share: an area by that name, with them on it
    {
        std::vector<size_t> rules;
        for (auto &row : shown)
            if (row.kind == AreaRow::Kind::Implied && row.where.same_place(p->where))
                for (auto &r : row.rules)
                    rules.push_back(r.index);
        error = source.nameRulesPlace(rules, name);
    }
    if (!error.empty())
        return qs(error);
    if (p->pending && pending && pending->same_place(p->where))
    {
        pending.reset();
        suggested_name.clear();
    }
    else if (p->pending)
        suggested_name.clear(); // that made-up name is taken now
    shown_structure = kStale;
    settling++; // one "what's picked" for the page, once the renamed area is picked again
    refresh();
    if (!pending) // unless a newer selection is being drawn
        pick(qs(name));
    settling--;
    pickChanged();
    say(p->pending ? tr("Kept the selection as the area \"%1\"").arg(qs(name)) : tr("Named \"%1\"").arg(qs(name)));
    return {};
}

void AreasList::resizeTyped(const Pick &pick, const QString &typed, bool by_return)
{
    if (typed.isEmpty() || typed == sizeText(pick.where))
        return;
    if (!by_return && !pick.pending && pick.kind == AreaRow::Kind::Library)
        return say(tr("\"%1\" keeps its size: it's every recipe's, so press Return to change it").arg(pick.name), true);
    if (auto err = resizePick(pick, typed); !err.isEmpty())
        say(tr("Couldn't resize it: %1").arg(err), true);
}

QString AreasList::resizeTo(const QString &size)
{
    auto p = picked();
    if (!p)
        return tr("pick an area first");
    static_cast<Tree *>(tree)->stopTyping();
    return resizePick(*p, size);
}

QString AreasList::resizePick(const Pick &p, const QString &size)
{
    if (!p.pending && p.kind == AreaRow::Kind::Paint)
        return tr("this area has no size to type");
    auto made = resized(p.where, plainSize(size).toStdString(), source.sizes()[size_t(target)]);
    if (!made.error.empty())
        return qs(made.error);
    Region where = made.where;
    QString now = made.cut ? tr("%1, all that fits there").arg(sizeText(where)) : sizeText(where);
    if (where.same_place(p.where))
    {
        if (made.cut)
            say(tr("\"%1\" is %2").arg(p.name, now));
        return {};
    }
    auto before = picked();
    if (p.pending)
    {
        if (!pending || !pending->same_place(p.where))
            return {}; // another place is selected by now
        if (onShow)
            onShow(where); // the view selects it, and the list hears of it as of any selection
        else
            setSelection(where);
        if (made.cut) // else the page's own line says it, addresses and all
            say(tr("The selection is %1").arg(now));
        return {};
    }
    std::string name = p.name.toStdString(), error;
    if (p.kind == AreaRow::Kind::Library)
    {
        QStringList users;
        for (auto &u : source.regionUsers(name))
            users << qs(u);
        if (!users.isEmpty() && !confirm(tr("Resize area"), tr("Make \"%1\" %2? It's kept for this game, so its rules change in "
                                                              "every recipe that uses it: %3.")
                                                               .arg(p.name, now, users.join(", "))))
            return {};
        error = source.saveRegion(name, where);
    }
    else if (p.kind == AreaRow::Kind::Implied) // a place rules share becomes an area, as when one is added there
    {
        std::vector<size_t> rules;
        for (auto &row : shown)
            if (row.kind == AreaRow::Kind::Implied && row.where.same_place(p.where))
                for (auto &r : row.rules)
                    rules.push_back(r.index);
        bool taken = validate_region_name(name) || source.regions().count(name);
        for (auto &a : source.areas())
            taken = taken || a.name == name;
        if (taken)
            name = source.freeAreaName();
        error = source.nameRulesPlace(rules, name);
        if (error.empty() && !(error = source.saveArea({ name, where })).empty())
            source.deleteArea(name); // as it was
    }
    else
        error = source.saveArea({ name, where });
    if (!error.empty())
        return qs(error);
    // Still the one being worked on: it stays picked, and the view shows its new size.
    bool still = before && !before->pending && before->kind == p.kind && before->name == p.name;
    shown_structure = kStale;
    settling++;
    refresh();
    if (still)
    {
        pick(qs(name));
        if (onShow)
            onShow(where);
    }
    settling--;
    pickChanged();
    if (made.cut || !still || !onShow) // else the page's own line says it, addresses and all
        say(tr("\"%1\" is %2 now").arg(qs(name), now));
    return {};
}

QString AreasList::keepPicked(QString *name)
{
    finishTyping();
    auto p = picked();
    if (!p)
        return tr("pick an area first");
    if (!p->pending && (p->kind == AreaRow::Kind::Recipe || p->kind == AreaRow::Kind::Library))
    {
        if (name)
            *name = p->name;
        return {};
    }
    // The selection under its name; a place rules share under its first rule's name when
    // that works as an area's name, else a made-up one.
    QString wanted = p->pending ? pending_name : p->name;
    if (!p->pending && (p->kind == AreaRow::Kind::Paint || validate_region_name(wanted.toStdString())))
        wanted = qs(source.freeAreaName());
    auto rule = p->rule;
    settling++;
    auto err = rename(wanted);
    if (!err.isEmpty())
    {
        // The made-up name is always free; a typed or borrowed one may be taken.
        wanted = qs(source.freeAreaName());
        err = rename(wanted);
    }
    if (err.isEmpty() && rule)
        pickRule(*rule);
    settling--;
    pickChanged();
    if (!err.isEmpty())
        return err;
    if (name)
        *name = wanted;
    return {};
}

Rule AreasList::ruleFor(OpType op) const
{
    Rule r = default_rule();
    auto p = picked();
    if (p)
    {
        set_place(r, p->where);
        r.name = (opLabel(op) + tr(" on ") + (p->kind == AreaRow::Kind::Paint && !p->pending ? QString(target_name(target)) : p->name))
                     .toStdString();
    }
    return r;
}

QString AreasList::addRule(Rule rule)
{
    finishTyping();
    auto p = picked();
    if (!p)
        return tr("pick an area first");
    // On the picked area when it's still there after editing; a rule moved elsewhere in the
    // full editor is added where it says.
    if (place_of(rule).same_place(p->where))
    {
        QString name;
        if (auto err = keepPicked(&name); !err.isEmpty())
            return err;
        auto now = picked();
        rule.area.clear();
        rule.region.clear();
        if (now && now->kind == AreaRow::Kind::Library)
            rule.region = name.toStdString();
        else
            rule.area = name.toStdString();
    }
    if (auto err = source.addRule(rule); !err.empty())
        return qs(err);
    shown_structure = kStale;
    settling++;
    refresh();
    for (auto &row : shown)
        for (auto &r : row.rules)
            if (r.rule.name == rule.name && place_of(r.rule).same_place(place_of(rule)))
                pickRule(r.index);
    settling--;
    pickChanged();
    say(tr("Added rule \"%1\" to the recipe").arg(qs(rule.name)));
    return {};
}

void AreasList::askRule(OpType op, bool compact)
{
    auto p = picked();
    if (!p)
        return;
    auto made = edit(ruleFor(op), compact ? tr("%1 on %2").arg(opLabel(op), p->name) : tr("New Rule on %1").arg(p->name),
                     compact, op);
    if (!made)
        return;
    if (auto err = addRule(*made); !err.isEmpty())
        say(tr("Couldn't add the rule: %1").arg(err), true);
}

void AreasList::editRule(size_t index)
{
    for (auto &row : shown)
        for (auto &r : row.rules)
        {
            if (r.index != index)
                continue;
            auto edited = edit(r.rule, tr("Edit Rule"), false, std::nullopt);
            if (!edited)
                return;
            auto err = source.replaceRule(index, *edited);
            if (!err.empty())
                say(tr("Couldn't change the rule: %1").arg(qs(err)), true);
            shown_structure = kStale;
            refresh();
            return;
        }
}

void AreasList::setRuleOn(size_t index, bool on)
{
    source.setRuleEnabled(index, on);
    refresh();
}

void AreasList::setRuleStrength(size_t index, int percent)
{
    source.setRuleIntensity(index, std::clamp(percent, 0, 100) / 100.0);
}

QString AreasList::removePicked()
{
    finishTyping();
    auto p = picked();
    if (!p)
        return tr("pick something first");
    std::string error;
    QString done;
    if (p->rule)
    {
        QString name;
        for (auto &row : shown)
            for (auto &r : row.rules)
                if (r.index == *p->rule)
                    name = qs(r.rule.name);
        if (!confirm(tr("Remove rule"), tr("Remove the rule \"%1\" from the recipe?").arg(name)))
            return {};
        error = source.removeRule(*p->rule);
        done = tr("Removed rule \"%1\"").arg(name);
    }
    else if (p->paint)
    {
        bool loose = p->kind == AreaRow::Kind::Paint;
        if (!confirm(tr("Remove paint"),
                     loose ? tr("Forget the paint that's in no area? The bytes stay as they are until the next run "
                                "starts.")
                           : tr("Forget the paint in \"%1\"? The bytes stay as they are until the next run starts.")
                                 .arg(p->name)))
            return {};
        error = loose ? source.removeLoosePaint(target) : source.removePaintIn(p->where);
        done = tr("Forgot the paint; the next run starts without it");
    }
    else if (p->pending || p->kind == AreaRow::Kind::Implied)
        return tr("there's no name to take away: remove its rules one at a time");
    else if (p->kind == AreaRow::Kind::Library)
    {
        auto users = source.regionUsers(p->name.toStdString());
        QStringList names;
        for (auto &u : users)
            names << qs(u);
        QString used = users.empty() ? tr("No recipe uses it.") : tr("Used by: %1.").arg(names.join(", "));
        if (!confirm(tr("Delete area"), tr("Delete \"%1\" from this game's library? %2\nRecipes using it keep "
                                           "its place, just without the name.")
                                            .arg(p->name, used)))
            return {};
        error = source.deleteRegion(p->name.toStdString());
        done = tr("Deleted \"%1\"").arg(p->name);
    }
    else
    {
        error = source.deleteArea(p->name.toStdString()); // nothing is lost: its rules keep their place
        done = tr("Removed the area \"%1\"; its rules keep their place").arg(p->name);
    }
    if (!error.empty())
        return qs(error);
    shown_structure = kStale;
    refresh();
    say(done);
    return {};
}

QString AreasList::keepForGame()
{
    QString name;
    if (auto err = keepPicked(&name); !err.isEmpty())
        return err;
    auto p = picked();
    if (p && p->kind == AreaRow::Kind::Library)
        return tr("it's kept for this game already");
    if (auto err = source.keepArea(name.toStdString()); !err.empty())
        return qs(err);
    shown_structure = kStale;
    settling++;
    refresh();
    pick(name);
    settling--;
    pickChanged();
    say(tr("Kept \"%1\" for this game: every recipe can use it").arg(name));
    return {};
}
