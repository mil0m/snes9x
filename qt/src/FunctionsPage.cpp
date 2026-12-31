#include "FunctionsPage.hpp"
#include "EffectView.hpp"
#include "FunctionEditor.hpp"
#include "StandInWindow.hpp"
#include "WhatIfWindow.hpp"
#include "KnobsWindow.hpp"
#include "UiKit.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QShowEvent>
#include <QStyle>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QStyledItemDelegate>
#include <QKeyEvent>
#include <QPainter>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <optional>
#include <unordered_map>
#include <utility>

#include <cmath>

using namespace corrupt;

namespace
{

enum Col
{
    FunctionCol,
    Now,
    Frames,
    Size,
    Off,
    Without, // what the game did without it, once tried (#106)
    Guard,  // protected (a box), or guarded anyway (#72)
    About,  // the names: yours first, then others' (editable: yours)
    InPlay, // what you did with it
    Cols
};

// The Show filter (#72), in the combo's order.
enum Show
{
    ShowAll,
    ShowRunning,
    ShowOff,
    ShowInPlay,
    ShowEffect,
    ShowGuarded,
    ShowNamed,
    ShowUnnamed,
};

bool shows(const FunctionRow &r, int show)
{
    switch (show)
    {
    case ShowRunning:
        return r.f.now > 0;
    case ShowOff:
        return r.off;
    case ShowInPlay:
        return r.kept || !r.changes.empty() || r.protect;
    case ShowEffect:
        return r.effect && r.effect->kind != FunctionEffect::Nothing;
    case ShowGuarded:
        return r.guarded || r.protect;
    case ShowNamed:
        return !r.label.empty();
    case ShowUnnamed:
        return r.label.empty();
    }
    return true;
}

// The Guard column: a ticked box is the recipe's protect; "auto" is guarded for another reason.
QString guard_text(const FunctionRow &r)
{
    if (r.protect)
        return r.protect->deep ? QObject::tr("+ calls") : QString();
    return r.guarded ? QObject::tr("auto") : QString();
}

QString guard_tip(const FunctionRow &r)
{
    if (!r.body_bytes)
        return QObject::tr("Its code isn't known yet, so there's nothing to protect");
    if (r.protect)
        return r.protect->deep ? QObject::tr("Protected, with what it calls: no rule and no paint changes their code. "
                                             "Untick to stop.")
                               : QObject::tr("Protected: no rule and no paint changes its code. Untick to stop.");
    if (r.guarded)
    {
        QString why = r.off                ? QObject::tr("it's off")
                      : !r.changes.empty() ? QObject::tr("its changes are in play")
                                           : QObject::tr("a protected function calls it, or it was off a moment ago");
        return QObject::tr("Guarded while %1: rules and paint leave its code alone. Tick to protect it for good (kept "
                           "in the recipe).")
            .arg(why);
    }
    return QObject::tr("Tick to protect it from other corruption: no rule and no paint changes its code. Kept in the "
                       "recipe.");
}

QString cpu(const FunctionRow &r)
{
    if (!r.address)
        return QString::fromStdString(hex_address(r.f.entry, Target::ROM));
    return QString("$%1:%2")
        .arg(*r.address >> 16, 2, 16, QChar('0'))
        .arg(*r.address & 0xFFFF, 4, 16, QChar('0'))
        .toUpper();
}

QString how_called(const FunctionRow &r)
{
    QString offset = QString::fromStdString(hex_address(r.f.entry, Target::ROM));
    QString callers = r.f.callers == 1 ? QObject::tr("Called from 1 place")
                                       : QObject::tr("Called from %1 places").arg(r.f.callers);
    switch (r.f.type)
    {
    case CallType::Near:
        return QObject::tr("Called near (JSR): turned off with RTS. %1. ROM offset %2.").arg(callers, offset);
    case CallType::Long:
        return QObject::tr("Called long (JSL): turned off with RTL. %1. ROM offset %2.").arg(callers, offset);
    case CallType::Mixed:
        break;
    }
    return QObject::tr("Called both near and long, so which return would skip it isn't known: it can't be turned "
                       "off safely. ROM offset %1.")
        .arg(offset);
}

// The Name column: its names, then what you do with it.
QString in_play(const FunctionRow &r)
{
    QStringList parts;
    if (r.kept)
    {
        parts << (r.kept->hotkey ? QObject::tr("button %1").arg(r.kept->hotkey) : QObject::tr("switch in the recipe"));
        if (!r.kept->gate.empty())
            parts << QObject::tr("off while %1").arg(ui::gateText(r.kept->gate));
        else if (r.kept->start_off)
            parts << QObject::tr("starts off");
        if (r.kept->every)
            parts << QObject::tr("off %1 s every %2 s").arg(r.kept->for_frames / 60.0).arg(r.kept->every / 60.0);
    }
    if (r.skips)
        parts << QObject::tr("skips %1%").arg(r.skips);
    if (r.stand_in)
        parts << QObject::tr("another one runs instead");
    if (!r.changes.empty())
        parts << (r.changes.size() == 1 ? QObject::tr("1 change") : QObject::tr("%1 changes").arg(r.changes.size()));
    return parts.join(" · "); // protected and guarded have their own column (#72)
}

// The Name column (#67): everyone's names, and yours to type over. The editor starts from your
// own name (the only one you change); an empty name on the selected row says how to give one.
class NameDelegate : public QStyledItemDelegate
{
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    std::function<void(int row, const QString &name)> onRename;

    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        auto editor = QStyledItemDelegate::createEditor(parent, option, index);
        if (auto line = qobject_cast<QLineEdit *>(editor))
            line->setPlaceholderText(QObject::tr("What it does, like \"gravity\""));
        return editor;
    }
    void setEditorData(QWidget *editor, const QModelIndex &index) const override
    {
        if (auto line = qobject_cast<QLineEdit *>(editor))
            line->setText(index.data(Qt::UserRole).toString());
    }
    void setModelData(QWidget *editor, QAbstractItemModel *, const QModelIndex &index) const override
    {
        // The cell shows everyone's names, so it isn't written here: the rename refreshes it.
        if (auto line = qobject_cast<QLineEdit *>(editor); line && onRename)
            onRename(index.row(), line->text().trimmed());
    }
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        if (!(option.state & QStyle::State_Selected) || !index.data(Qt::DisplayRole).toString().isEmpty())
            return;
        painter->save();
        // The selection's own text colour, active or not (the Mac greys an inactive selection).
        auto group = option.state & QStyle::State_Active ? QPalette::Active : QPalette::Inactive;
        QColor hint = option.palette.color(group, QPalette::HighlightedText);
        hint.setAlphaF(0.7f);
        painter->setPen(hint);
        painter->drawText(option.rect.adjusted(6, 0, -6, 0), Qt::AlignLeft | Qt::AlignVCenter,
                          QObject::tr("Double-click to name it"));
        painter->restore();
    }
};

QString size_text(const FunctionRow &r)
{
    if (!r.body_bytes)
        return QString::fromUtf8("–");
    return QObject::tr("%1 B").arg(r.body_bytes);
}

QString size_tip(const FunctionRow &r)
{
    if (!r.body_bytes)
        return QObject::tr("Its code isn't known yet: the code map hasn't seen it run");
    QString text = r.runs.size() == 1 ? QObject::tr("Its code: %1 bytes in one piece").arg(r.body_bytes)
                                      : QObject::tr("Its code: %1 bytes in %2 pieces").arg(r.body_bytes).arg(r.runs.size());
    if (r.open_ended)
        text += QObject::tr(", and it goes on through a table of routines (not counted)");
    return text + ".";
}

} // namespace

FunctionsPage::FunctionsPage(FunctionSource &source, QWidget *parent) : QWidget(parent), source(source)
{
    setWindowTitle(tr("Functions"));
    auto layout = new QVBoxLayout(this);

    layout->addWidget(ui::heading(tr("Functions"), this));
    auto intro = new QLabel(tr("The game's own functions, as it calls them, busiest right now first. Tick <b>Off</b> "
                               "and the game skips that function: it returns as soon as it's called. Gravity, "
                               "collision, enemy AI, the scroll: try the busy ones and watch what stops. Untick to "
                               "put it back. If one breaks the game, the crash guard turns it back on. Off, Guard, buttons "
                               "and changes are saved in the recipe; names are shared with everyone who plays this game."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);

    not_running = new ui::StatusLine(this);
    not_running->setObjectName("not_running");
    not_running->setMessage(tr("Switches work while corruption is on: press Corrupt (F7) in the panel first."),
                            ui::Tone::Warning);
    layout->addWidget(not_running);

    empty_label = new QLabel(tr("No functions yet. Play for a moment: the game's functions show up here as it "
                                "calls them, and more as you reach new places."),
                             this);
    empty_label->setObjectName("empty");
    empty_label->setWordWrap(true);
    layout->addWidget(empty_label);

    auto filter_row = new QWidget(this);
    filter_row->setObjectName("filter_row");
    auto filter_layout = new QHBoxLayout(filter_row);
    filter_layout->setContentsMargins(0, 0, 0, 0);
    filter = new QLineEdit(filter_row);
    filter->setObjectName("filter");
    filter->setPlaceholderText(tr("Find by address or name"));
    filter->setAccessibleName(tr("Find a function"));
    filter->setToolTip(tr("Show only the functions whose address or name has this text"));
    show_filter = new QComboBox(filter_row);
    show_filter->setObjectName("show_filter");
    show_filter->setAccessibleName(tr("Show which functions"));
    // In the order of Show.
    show_filter->addItems({ tr("All functions"), tr("Running now"), tr("Off"), tr("In play"),
                            tr("Does something"), tr("Guarded"),
                            tr("Named"), tr("Not named yet") });
    show_filter->setToolTip(tr("Which functions the table shows"));
    show_filter->setItemData(ShowAll, tr("Every function the game was seen calling"), Qt::ToolTipRole);
    show_filter->setItemData(ShowOff, tr("Turned off right now"), Qt::ToolTipRole);
    show_filter->setItemData(ShowNamed, tr("Functions someone gave a name"), Qt::ToolTipRole);
    show_filter->setItemData(ShowUnnamed, tr("Functions nobody has named yet"), Qt::ToolTipRole);
    show_filter->setItemData(ShowRunning, tr("Ran in the last 5 seconds"), Qt::ToolTipRole);
    show_filter->setItemData(ShowInPlay, tr("A switch or button in the recipe, changes, or protected"),
                             Qt::ToolTipRole);
    show_filter->setItemData(ShowEffect, tr("The game looked, sounded or ran differently without it when What Do They "
                                           "Do? tried"),
                             Qt::ToolTipRole);
    show_filter->setItemData(ShowGuarded, tr("Rules and paint leave its code alone"), Qt::ToolTipRole);
    count = new QLabel(filter_row);
    count->setObjectName("count");
    ui::setTone(count, ui::Tone::Secondary);
    filter_layout->addWidget(filter, 1);
    filter_layout->addWidget(show_filter);
    filter_layout->addWidget(count);
    layout->addWidget(filter_row);
    // What the app finds by itself, on a row of their own.
    auto finders = new QWidget(this);
    auto finders_layout = new QHBoxLayout(finders);
    finders_layout->setContentsMargins(0, 0, 0, 0);
    // Every one tried ahead with it off (#106).
    effects_button = new QPushButton(ui::icon("eye"), tr("What Do They Do?"), finders);
    effects_button->setObjectName("effects");
    effects_button->setAutoDefault(false);
    effects_button->setToolTip(tr("Plays the next seconds of the game unseen, once for each function that runs right "
                                  "now, with that one off, and shows what became of it. Ten seconds or so; the game plays "
                                  "on meanwhile and nothing in it changes. Do it where something is going on."));
    finders_layout->addWidget(effects_button);
    surprise_button = new QPushButton(ui::icon("bolt"), tr("Surprise Me"), finders);
    surprise_button->setObjectName("surprise");
    surprise_button->setAutoDefault(false);
    surprise_button->setToolTip(tr("Finds three lines of the running code that do something you can see or hear when they're changed, and that "
                                   "the game goes on with, by trying them unseen. Then it changes them: in your recipe and in the game. "
                                   "Again: others in their place."));
    finders_layout->addWidget(surprise_button);
    what_if_button = new QPushButton(ui::icon("eye"), tr("What If…"), finders);
    what_if_button->setObjectName("what_if");
    what_if_button->setAutoDefault(false);
    what_if_button->setToolTip(tr("Shows pictures of what the game could do in the next seconds, each with one thing in its code or data changed and each "
                                  "unlike the others. Pick one and it happens, then pick what happens on top of it."));
    finders_layout->addWidget(what_if_button);
    worn_button = new QPushButton(tr("Worn CPU"), finders);
    worn_button->setObjectName("worn");
    worn_button->setAutoDefault(false);
    worn_button->setToolTip(tr("Pictures of the game on a processor that gets some of its sums wrong, always in the same places: one of them, or many. "
                               "Not a byte of the game is changed. Pick one and play on with it."));
    {
        auto menu = new QMenu(worn_button);
        menu->setObjectName("worn_menu");
        menu->setToolTipsVisible(true);
        auto item = [&](const char *name, const QString &text, const QString &tip, bool one) {
            auto a = menu->addAction(text);
            a->setObjectName(name);
            a->setToolTip(tip);
            connect(a, &QAction::triggered, this, [this, one] {
                if (onWorn)
                    onWorn(one);
            });
        };
        item("worn_one", tr("One Sum at a Time…"), tr("Each picture has a single place where the game adds, compares or counts wrong: one thing goes off, the rest is as it was"), true);
        item("worn_many", tr("Many at Once…"), tr("Each picture has a share of all those places wrong, others each time: wilder, and it may crash"), false);
        worn_button->setMenu(menu);
    }
    finders_layout->addWidget(worn_button);
    knobs_button = new QPushButton(ui::icon("adjustments-horizontal"), tr("Knobs"), finders);
    knobs_button->setObjectName("knobs");
    knobs_button->setAutoDefault(false);
    knobs_button->setToolTip(tr("Finds the numbers in the game that are speeds, gravity and the like, by turning each one up and down unseen, and gives you a "
                                "slider for each"));
    finders_layout->addWidget(knobs_button);
    rot_button = new QPushButton(tr("Slow Rot"), finders);
    rot_button->setObjectName("rot");
    rot_button->setAutoDefault(false);
    rot_button->setToolTip(tr("Surprise Me that goes on: every so often one more line of the running code is changed, tried unseen first, on "
                              "top of those before. With ten in, the oldest is mended for each new one. The lines are in your recipe."));
    addRotMenu();
    finders_layout->addWidget(rot_button);
    finders_layout->addStretch(1);
    layout->addWidget(finders);

    table = new QTableWidget(0, Cols, this);
    table->setObjectName("functions");
    table->setAccessibleName(tr("Functions"));
    table->setToolTip(tr("The game's functions, as the tracer found them. Select one to switch it, guard it or "
                         "change its code; double-click a name to rename it."));
    table->setHorizontalHeaderLabels(
        { tr("Function"), tr("Now"), tr("Frames"), tr("Size"), tr("Off"), tr("Without it"), tr("Guard"), tr("Name"), tr("In play") });
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    // Only the Name cells are editable (their flags): double-click, or Return on the row (#67).
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    auto names = new NameDelegate(table);
    names->onRename = [this](int row, const QString &text) { rename(row, text); };
    table->setItemDelegateForColumn(About, names);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setWordWrap(true);
    table->verticalHeader()->hide();
    // Sized once per refresh, not per cell: ResizeToContents measures every row again on each
    // change, which froze the app for a minute on a game with 545 functions.
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table->horizontalHeader()->setSectionResizeMode(About, QHeaderView::Stretch);
    table->horizontalHeaderItem(Now)->setToolTip(tr("Of the last 5 seconds, how many frames it ran in"));
    table->horizontalHeaderItem(Frames)->setToolTip(tr("Frames it ran in, in all (everyone's play)"));
    table->horizontalHeaderItem(Size)->setToolTip(tr("How many bytes of its own code the code map knows"));
    table->horizontalHeaderItem(Without)->setToolTip(tr("What became of the game without it, when What Do They Do? tried: "
                                                        "how much of the picture differed at most, or that it stopped"));
    table->horizontalHeaderItem(Guard)->setToolTip(tr("Ticked: protected, no rule and no paint changes its code "
                                                      "(+ calls: what it calls too). auto: guarded anyway, while "
                                                      "it's off or changed."));
    table->horizontalHeaderItem(About)->setToolTip(tr("What people called it: yours first, then others' with their "
                                                      "names. Double-click to give it yours; everyone sharing the "
                                                      "library sees it."));
    table->horizontalHeaderItem(InPlay)->setToolTip(tr("What you did with it: a switch or a button, a timer, "
                                                       "changes"));
    layout->addWidget(table, 1);

    // The selected function.
    details = new QWidget(this);
    auto details_layout = new QVBoxLayout(details);
    details_layout->setContentsMargins(0, 0, 0, 0);
    selected_label = ui::heading(QString(), details);
    selected_label->setObjectName("selected");
    details_layout->addWidget(selected_label);
    auto form = ui::form();
    auto columns = new QHBoxLayout;
    columns->addLayout(form, 1);
    effect_view = new EffectView("effect", tr("Without it"), tr("The same moment and the same buttons, with this function off"), details);
    columns->addWidget(effect_view);
    details_layout->addLayout(columns);

    name = new QLineEdit(details);
    name->setObjectName("name");
    name->setPlaceholderText(tr("What it does, like \"gravity\""));
    name->setToolTip(tr("Your name for it. Saved in the library (names.<you>.json), so everyone who shares it sees "
                        "it next to their own names."));
    form->addRow(tr("&Name"), name);

    auto guard_row = new QWidget(details);
    auto guard_layout = new QHBoxLayout(guard_row);
    guard_layout->setContentsMargins(0, 0, 0, 0);
    protect = new QCheckBox(tr("Protect it from other corruption"), guard_row);
    protect->setObjectName("protect");
    protect->setToolTip(tr("No rule and no paint changes its code. Switches and your own changes still work. "
                           "Kept in the recipe."));
    deep = new QCheckBox(tr("And what it calls"), guard_row);
    deep->setObjectName("deep");
    deep->setToolTip(tr("Also protect the functions it calls, and theirs (up to 32). Shared helpers can be "
                        "large: this can guard a lot of the ROM."));
    guard_layout->addWidget(protect);
    guard_layout->addWidget(deep);
    guard_layout->addStretch(1);
    form->addRow(tr("Guard"), guard_row);

    auto switch_row = new QWidget(details);
    auto switch_layout = new QHBoxLayout(switch_row);
    switch_layout->setContentsMargins(0, 0, 0, 0);
    hotkey = new QComboBox(switch_row);
    hotkey->setObjectName("hotkey");
    hotkey->setAccessibleName(tr("Button for the switch"));
    hotkey->addItem(tr("No button"));
    for (int k = 1; k <= 9; k++)
        hotkey->addItem(tr("Button %1").arg(k));
    hotkey->setToolTip(tr("A button in the corruption panel (and on the remote page) that turns the function "
                          "off, and on again"));
    ui::itemTips(hotkey, { tr("No button: it stays as Starts off says"),
                           tr("Button 1 in the panel or on the remote page"), tr("Button 2 in the panel or on the remote page"),
                           tr("Button 3 in the panel or on the remote page"), tr("Button 4 in the panel or on the remote page"),
                           tr("Button 5 in the panel or on the remote page"), tr("Button 6 in the panel or on the remote page"),
                           tr("Button 7 in the panel or on the remote page"), tr("Button 8 in the panel or on the remote page"),
                           tr("Button 9 in the panel or on the remote page") });

    start_off = new QCheckBox(tr("Starts off"), switch_row);
    start_off->setObjectName("start_off");
    start_off->setToolTip(tr("Off from the start of every run"));
    keep_button = new QPushButton(ui::icon("pin"), tr("Keep in Recipe"), switch_row);
    keep_button->setObjectName("keep");
    keep_button->setAutoDefault(false);
    keep_button->setToolTip(tr("Keep the switch in the recipe, with its button, Starts off and timer"));
    forget_button = new QPushButton(ui::icon("pinned-off"), tr("Remove"), switch_row);
    forget_button->setObjectName("forget");
    forget_button->setAutoDefault(false);
    forget_button->setToolTip(tr("Take the switch out of the recipe. The function stays as it is now."));
    switch_layout->addWidget(hotkey);
    switch_layout->addWidget(start_off);
    switch_layout->addStretch(1);
    switch_layout->addWidget(keep_button);
    switch_layout->addWidget(forget_button);
    form->addRow(tr("Switch"), switch_row);

    // A timer (#61): off for a while, again and again.
    auto timer_row = new QWidget(details);
    auto timer_layout = new QHBoxLayout(timer_row);
    timer_layout->setContentsMargins(0, 0, 0, 0);
    timer_check = new QCheckBox(tr("Off for"), timer_row);
    timer_check->setObjectName("timer");
    timer_check->setToolTip(tr("Kept with the switch: it turns off and on by itself, counted from the start of the "
                               "run. Short times make it flicker."));
    auto seconds = [&](const char *name, double value, const QString &what) {
        auto s = new QDoubleSpinBox(timer_row);
        s->setObjectName(name);
        s->setRange(0.1, 600);
        s->setDecimals(1);
        s->setSingleStep(0.5);
        s->setSuffix(tr(" s"));
        s->setValue(value);
        s->setAccessibleName(what);
        return s;
    };
    timer_for = seconds("timer_for", 2, tr("Off for how long"));
    timer_every = seconds("timer_every", 10, tr("Every how long"));
    timer_for->setToolTip(tr("How long the function stays off each time, in seconds"));
    timer_every->setToolTip(tr("How often it goes off, in seconds from the start of the run"));
    timer_layout->addWidget(timer_check);
    timer_layout->addWidget(timer_for);
    timer_layout->addWidget(new QLabel(tr("every"), timer_row));
    timer_layout->addWidget(timer_every);
    timer_layout->addStretch(1);
    form->addRow(tr("Timer"), timer_row);

    // Following the game (#110): off while one of its triggers is true.
    gate = new QComboBox(details);
    gate->setObjectName("gate");
    gate->setAccessibleName(tr("The trigger the switch follows"));
    gate->setToolTip(tr("Kept with the switch: the function is off while something in the game is so, and on again when it "
                        "isn't. In the air, nearly dead: make such triggers on the Triggers page, or in the Script."));
    gate->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    gate->setMinimumContentsLength(18);
    form->addRow(tr("Follows"), gate);
    connect(gate, &QComboBox::currentIndexChanged, this, &FunctionsPage::gateChanged);

    // Skipped beats (#105): off in some frames only.
    auto skip_row = new QWidget(details);
    auto skip_layout = new QHBoxLayout(skip_row);
    skip_layout->setContentsMargins(0, 0, 0, 0);
    skip_slider = new QSlider(Qt::Horizontal, skip_row);
    skip_slider->setObjectName("skip");
    skip_slider->setAccessibleName(tr("How often the game skips it"));
    skip_slider->setRange(0, 100);
    skip_slider->setSingleStep(5);
    skip_slider->setPageStep(25);
    skip_slider->setToolTip(tr("The game skips the function in this share of its frames, others each time: at half, what "
                               "it does goes at half the speed, or gets unreliable. It's a rule in the recipe, and this "
                               "is its strength, so a pad, a trigger or the music can move it too. All the way left "
                               "takes the rule out."));
    skip_text = new QLabel(skip_row);
    skip_text->setObjectName("skip_text");
    skip_text->setMinimumWidth(skip_text->fontMetrics().horizontalAdvance(tr("100% of frames")) + 4);
    skip_layout->addWidget(skip_slider, 1);
    skip_layout->addWidget(skip_text);
    form->addRow(tr("Skip"), skip_row);

    auto actions = new QHBoxLayout;
    show_button = new QPushButton(ui::icon("eye"), tr("Show in ROM"), details);
    show_button->setObjectName("show");
    show_button->setAutoDefault(false);
    show_button->setToolTip(tr("Open the memory viewer on the ROM with its code selected and the Functions colours"));
    change_button = new QPushButton(ui::icon("adjustments-horizontal"), tr("Change It…"), details);
    change_button->setObjectName("change");
    change_button->setAutoDefault(false);
    change_button->setToolTip(tr("Change how it works instead of turning it off: its numbers, its decisions, its "
                                 "sums, the functions it calls"));
    hold_button = new QPushButton(ui::icon("power"), tr("Hold to Turn Off (H)"), details);
    hold_button->setObjectName("hold");
    hold_button->setAutoDefault(false);
    hold_button->setToolTip(tr("The game skips the function while you hold this, and has it back when you let go. In the "
                               "table, hold H and press the arrow down to go through them one by one."));
    actions->addWidget(hold_button);
    stand_in_button = new QPushButton(ui::icon("users"), tr("Stand In…"), details);
    stand_in_button->setObjectName("stand_in");
    stand_in_button->setAutoDefault(false);
    stand_in_button->setToolTip(tr("Let another of the game's functions run in this one's place. The app tries a few dozen unseen and shows "
                                   "you pictures of what comes of them."));
    actions->addWidget(change_button);
    actions->addWidget(stand_in_button);
    actions->addWidget(show_button);
    actions->addStretch(1);
    details_layout->addLayout(actions);
    layout->addWidget(details);

    message = new ui::StatusLine(this);
    message->setObjectName("message");
    layout->addWidget(message);
    layout->addStretch(0); // takes the slack only when the table is hidden


    timer = new QTimer(this);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, this, &FunctionsPage::updateRows);
    connect(table, &QTableWidget::itemChanged, this, &FunctionsPage::itemChanged);
    connect(table, &QTableWidget::itemSelectionChanged, this, &FunctionsPage::selectionChanged);
    connect(table->horizontalHeader(), &QHeaderView::sectionResized, table, [this](int col) {
        if (col == About)
            table->resizeRowsToContents();
    });
    connect(filter, &QLineEdit::textChanged, this, &FunctionsPage::applyFilter);
    connect(show_filter, &QComboBox::currentIndexChanged, this, &FunctionsPage::applyFilter);
    connect(effects_button, &QPushButton::clicked, this, &FunctionsPage::findEffects);
    connect(surprise_button, &QPushButton::clicked, this, [this] {
        if (auto err = this->source.surprise(); !err.empty())
            return say(tr("No surprise: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
        updateSurprise();
    });
    connect(what_if_button, &QPushButton::clicked, this, [this] { openWhatIf({}); });
    connect(knobs_button, &QPushButton::clicked, this, [this] {
        if (!knobs)
            knobs = new KnobsWindow(this->source, this); // kept: what it found is there again
        knobs->show();
        knobs->raise();
    });
    connect(skip_slider, &QSlider::valueChanged, this, &FunctionsPage::skipChanged);
    connect(keep_button, &QPushButton::clicked, this, &FunctionsPage::keepSelected);
    connect(forget_button, &QPushButton::clicked, this, &FunctionsPage::forgetSelected);
    connect(name, &QLineEdit::editingFinished, this, &FunctionsPage::nameSelected);
    connect(protect, &QCheckBox::toggled, this, &FunctionsPage::protectChanged);
    connect(deep, &QCheckBox::toggled, this, &FunctionsPage::protectChanged);
    connect(show_button, &QPushButton::clicked, this, &FunctionsPage::showSelected);
    connect(change_button, &QPushButton::clicked, this, &FunctionsPage::changeSelected);
    connect(stand_in_button, &QPushButton::clicked, this, [this] {
        int row = selectedRow();
        if (row < 0)
            return;
        auto window = new StandInWindow(this->source, shown[size_t(row)], this);
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
    });
    connect(hold_button, &QPushButton::pressed, this, [this] {
        holding = true;
        auditionSelected();
    });
    connect(hold_button, &QPushButton::released, this, &FunctionsPage::endAudition); // also when the mouse leaves it
    table->installEventFilter(this);
    message->hide();
    refresh();
}

void FunctionsPage::openWhatIf(std::optional<size_t> who)
{
    if (!what_if)
    {
        what_if = new WhatIfWindow(source, this);
        what_if->setAttribute(Qt::WA_DeleteOnClose);
    }
    static_cast<WhatIfWindow *>(what_if.data())->open(who);
}

void FunctionsPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (!event->spontaneous())
        refresh(); // busiest right now first again, with any new functions; never under the mouse
    timer->start();
}

void FunctionsPage::hideEvent(QHideEvent *event)
{
    timer->stop();
    endAudition();
    QWidget::hideEvent(event);
}

FunctionsPage::~FunctionsPage()
{
    if (held)
        source.holdOff(std::nullopt);
}

bool FunctionsPage::eventFilter(QObject *watched, QEvent *event)
{
    switch (event->type())
    {
    case QEvent::KeyPress:
    case QEvent::KeyRelease:
    {
        auto key = static_cast<QKeyEvent *>(event);
        if (key->key() != Qt::Key_H || (event->type() == QEvent::KeyPress && (key->modifiers() & ~Qt::ShiftModifier)))
            break;
        if (key->isAutoRepeat())
            return true;
        if (event->type() == QEvent::KeyRelease)
            endAudition();
        else
        {
            holding = true;
            auditionSelected();
        }
        return true; // the table would look for a row starting with it
    }
    case QEvent::FocusOut: // another window or field: the key's release goes there
        endAudition();
        break;
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

void FunctionsPage::showHeld(uint32_t entry, bool off)
{
    for (size_t i = 0; i < shown.size(); i++)
        if (shown[i].f.entry == entry)
        {
            shown[i].off = off;
            fill(int(i), shown[i]);
        }
}

void FunctionsPage::auditionSelected()
{
    int row = selectedRow();
    std::optional<uint32_t> want;
    if (row >= 0)
        want = shown[size_t(row)].f.entry;
    if (want == held && held)
        return;
    if (held) // the last one comes back whatever happens with this one
    {
        source.holdOff(std::nullopt);
        showHeld(*held, false);
        held.reset();
    }
    if (!want)
        return;
    if (!source.running())
    {
        not_running->show();
        return;
    }
    QString name = cpu(shown[size_t(row)]);
    if (auto err = source.holdOff(want); !err.empty())
        return say(tr("%1 isn't turned off: %2.").arg(name, QString::fromStdString(err)), int(ui::Tone::Warning));
    held = want;
    showHeld(*held, true);
    if (source.paused())
        say(tr("%1 is off while you hold, but the game is paused, so nothing shows. To play on beside this window, untick "
               "Pause emulation when window is not focused in the settings (General).").arg(name),
            int(ui::Tone::Warning));
    else
        say(tr("%1 is off while you hold. Arrow down goes on to the next one.").arg(name));
}

void FunctionsPage::endAudition()
{
    holding = false;
    if (!held)
        return;
    uint32_t entry = *held;
    held.reset();
    source.holdOff(std::nullopt);
    showHeld(entry, false);
    for (auto &r : shown)
        if (r.f.entry == entry)
            say(tr("%1 is back on. Was that the one? Name it, or tick Off to keep it off.").arg(cpu(r)));
}

void FunctionsPage::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}

void FunctionsPage::fill(int row, const FunctionRow &r)
{
    filling = true;
    auto item = [&](int col) {
        auto *it = table->item(row, col);
        if (!it)
        {
            it = new QTableWidgetItem;
            it->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled); // only names are typed in (below)
            table->setItem(row, col, it);
        }
        return it;
    };
    // Only what changed: every set is a repaint, and this runs twice a second for every row.
    auto set = [](QTableWidgetItem *it, const QString &text, const QString &tip) {
        if (it->text() != text)
            it->setText(text);
        if (it->toolTip() != tip)
            it->setToolTip(tip);
    };
    auto *fn = item(FunctionCol);
    if (fn->text().isEmpty())
        fn->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    set(fn, cpu(r), how_called(r));
    auto *now = item(Now);
    if (now->text().isEmpty())
        now->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    set(now, QString("%1%").arg(r.f.now * 100 / CallKeeper::kNowFrames), {});
    auto *frames = item(Frames);
    if (frames->text().isEmpty())
        frames->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    set(frames, QLocale().toString(qulonglong(r.f.frames)),
        r.f.callers == 1 ? tr("Called from 1 place") : tr("Called from %1 places").arg(r.f.callers));
    auto *size = item(Size);
    if (size->text().isEmpty())
        size->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    set(size, size_text(r), size_tip(r));
    auto *off = item(Off);
    if (r.f.type == CallType::Mixed)
    {
        off->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        off->setData(Qt::CheckStateRole, QVariant());
        off->setToolTip(how_called(r));
    }
    else
    {
        auto flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable;
        if (off->flags() != flags)
            off->setFlags(flags);
        auto state = r.off ? Qt::Checked : Qt::Unchecked;
        if (off->data(Qt::CheckStateRole).isNull() || off->checkState() != state)
            off->setCheckState(state);
        QString tip = r.pending ? (r.off ? tr("Turns off when the game runs its next frame")
                                         : tr("Back on when the game runs its next frame"))
                      : r.off ? tr("Off: the game skips it. Untick to put it back.")
                              : tr("Tick to turn it off: the game skips it");
        if (off->toolTip() != tip)
            off->setToolTip(tip);
    }
    QString did = r.effect ? effect_short(*r.effect) : QString();
    set(item(Without), did, r.effect ? effect_long(*r.effect) : QString());
    without_grew = without_grew || table->fontMetrics().horizontalAdvance(did) + 16 > table->columnWidth(Without);
    auto *guard = item(Guard);
    if (!r.body_bytes)
    {
        if (guard->flags() & Qt::ItemIsUserCheckable)
            guard->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        if (!guard->data(Qt::CheckStateRole).isNull())
            guard->setData(Qt::CheckStateRole, QVariant());
    }
    else
    {
        auto flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsUserCheckable;
        if (guard->flags() != flags)
            guard->setFlags(flags);
        auto state = r.protect ? Qt::Checked : Qt::Unchecked;
        if (guard->data(Qt::CheckStateRole).isNull() || guard->checkState() != state)
            guard->setCheckState(state);
    }
    set(guard, guard_text(r), guard_tip(r));
    auto *ab = item(About);
    auto name_flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled | Qt::ItemIsEditable;
    if (ab->flags() != name_flags)
        ab->setFlags(name_flags);
    QString label = QString::fromStdString(r.label), mine = QString::fromStdString(r.my_name);
    if (ab->text() != label)
        ab->setText(label);
    if (ab->data(Qt::UserRole).toString() != mine)
        ab->setData(Qt::UserRole, mine);
    auto *state = item(InPlay);
    QString text = in_play(r);
    if (state->text() != text)
    {
        state->setText(text);
        in_play_grew = in_play_grew || table->fontMetrics().horizontalAdvance(text) + 16 > table->columnWidth(InPlay);
    }
    filling = false;
}

void FunctionsPage::refresh()
{
    std::optional<uint32_t> selected;
    if (int row = selectedRow(); row >= 0)
        selected = shown[size_t(row)].f.entry; // still selected after the re-sort
    shown = source.functions();
    filling = true;
    table->setRowCount(int(shown.size()));
    filling = false;
    for (size_t i = 0; i < shown.size(); i++)
        fill(int(i), shown[i]);
    for (int col : { int(FunctionCol), int(Now), int(Frames), int(Size), int(Off), int(Without), int(Guard), int(InPlay) })
        table->resizeColumnToContents(col);
    // Frames keeps counting while the page is shown: room for 46 hours of play, so the
    // numbers never outgrow the column between re-sorts.
    int frames_room = table->fontMetrics().horizontalAdvance(QLocale().toString(9999999)) +
                      2 * table->style()->pixelMetric(QStyle::PM_FocusFrameHMargin) + 12;
    if (table->columnWidth(Frames) < frames_room)
        table->setColumnWidth(Frames, frames_room);
    int now_room = frames_room + table->fontMetrics().horizontalAdvance("100%") -
                   table->fontMetrics().horizontalAdvance(QLocale().toString(9999999));
    if (table->columnWidth(Now) < now_room) // a function that gets busier
        table->setColumnWidth(Now, now_room);
    table->resizeRowsToContents();
    bool any = !shown.empty();
    table->setVisible(any);
    filter->parentWidget()->setVisible(any);
    empty_label->setVisible(!any);
    not_running->setVisible(!source.running());
    applyFilter();
    if (selected)
        for (size_t i = 0; i < shown.size(); i++)
            if (shown[i].f.entry == *selected)
            {
                table->selectRow(int(i));
                table->scrollToItem(table->item(int(i), 0));
            }
    selectionChanged();
}

void FunctionsPage::updateRows()
{
    auto now = source.functions();
    std::unordered_map<uint32_t, const FunctionRow *> by_entry;
    for (auto &r : now)
        by_entry[r.f.entry] = &r;
    // The first ones turned up, or another game's are here: the rows are someone else's.
    if (!now.empty() && std::none_of(shown.begin(), shown.end(), [&](auto &r) { return by_entry.count(r.f.entry); }))
        return refresh();
    for (size_t i = 0; i < shown.size(); i++)
        if (auto it = by_entry.find(shown[i].f.entry); it != by_entry.end())
        {
            shown[i] = *it->second;
            fill(int(i), shown[i]);
        }
    // Its rule's Strength may have been changed in the panel, or the rule taken out (#105).
    if (int row = selectedRow(); row >= 0 && !skip_slider->isSliderDown() && skip_slider->value() != shown[size_t(row)].skips)
    {
        QSignalBlocker block(skip_slider);
        int skips = shown[size_t(row)].skips;
        skip_slider->setValue(skips);
        skip_text->setText(skips ? tr("%1% of frames").arg(skips) : tr("Never"));
    }
    if (std::exchange(without_grew, false))
        table->resizeColumnToContents(Without);
    if (in_play_grew) // a switch kept or a function protected since the last re-sort
    {
        in_play_grew = false;
        table->resizeColumnToContents(InPlay);
    }
    not_running->setVisible(!source.running());
    updateEffects();
}

void FunctionsPage::findEffects()
{
    if (auto err = source.findEffects(); !err.empty())
        return say(tr("They can't be tried: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    say(tr("Trying each function that runs now. Keep playing."));
    updateEffects();
}

static QString linesText(size_t n)
{
    return n == 1 ? QObject::tr("1 line") : QObject::tr("%1 lines").arg(n);
}

void FunctionsPage::addRotMenu()
{
    auto menu = new QMenu(rot_button);
    menu->setObjectName("rot_menu");
    menu->setToolTipsVisible(true);
    auto item = [&](const char *name, const QString &text, const QString &tip, std::function<std::string()> act) {
        auto a = menu->addAction(text);
        a->setObjectName(name);
        a->setToolTip(tip);
        connect(a, &QAction::triggered, this, [this, act] {
            if (auto err = act(); !err.empty())
                say(tr("Slow Rot: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
            surprise_seen = source.surprised().looks; // what it says is said
            updateSurprise();
        });
        return a;
    };
    for (auto &[seconds, text] : { std::pair{ 10, tr("A Line Every 10 Seconds") }, { 30, tr("A Line Every 30 Seconds") },
                                   { 120, tr("A Line Every 2 Minutes") } })
    {
        auto a = item(qPrintable(QString("rot_%1").arg(seconds)), text,
                      tr("Starts it at this pace, or changes the pace. Only time in the game counts: none while it's paused."),
                      [this, seconds = seconds] {
                          auto err = source.rot(seconds);
                          if (err.empty())
                              say(tr("Slow rot: looking for a line. Keep playing."));
                          return err;
                      });
        a->setCheckable(true);
        rot_paces.push_back({ seconds, a });
    }
    menu->addSeparator();
    rot_stop = item("rot_stop", tr("Stop Here"), tr("No more lines. Those that are in stay, in the recipe and in the game."), [this] {
        say(tr("Slow rot stopped with %1 changed. They stay, in the recipe and in the game.").arg(linesText(source.surprised().rotted)));
        return source.rot(0);
    });
    rot_last = item("rot_last", tr("Take the Last One Back"), tr("The newest line is the game's own again, and out of the recipe. The rot goes on."), [this] {
        auto err = source.mendRot(false);
        if (err.empty())
            say(tr("The last line is the game's own again."), int(ui::Tone::Ok));
        return err;
    });
    rot_mend = item("rot_mend", tr("Mend It All"), tr("Stops, and all its lines are the game's own again and out of the recipe. What they did to the game's memory stays: "
                                                      "Back to Normal goes back to before."), [this] {
        auto err = source.mendRot(true);
        if (err.empty())
            say(tr("Slow rot stopped, and its lines are the game's own again."), int(ui::Tone::Ok));
        return err;
    });
    for (auto a : { rot_stop, rot_last, rot_mend })
        a->setEnabled(false);
    rot_button->setMenu(menu);
}

void FunctionsPage::updateSurprise()
{
    auto s = source.surprised();
    surprise_button->setEnabled(!s.looking && !s.rot);
    rot_button->setEnabled(!s.looking || s.rot);
    for (auto &[seconds, a] : rot_paces)
        a->setChecked(seconds == s.rot);
    rot_stop->setEnabled(s.rot > 0);
    rot_last->setEnabled(s.rotted > 0);
    rot_mend->setEnabled(s.rotted > 0);
    if (auto text = s.rot ? tr("Rotting: %1").arg(s.rotted) : tr("Slow Rot"); rot_button->text() != text)
        rot_button->setText(text);
    surprise_were |= s.rot > 0; // a quick look can come and go between two of ours
    if (s.looking && s.rot)
    {
        if (!s.rotted) // later ones come unannounced
            say(tr("Slow rot: %1. Keep playing.").arg(s.doing.empty() ? tr("looking for a line") : QString::fromStdString(s.doing)));
        return;
    }
    if (s.looking)
    {
        surprise_were = true;
        return say(s.doing.empty() ? tr("Looking for a surprise. Keep playing.")
                                   : tr("Looking for a surprise: %1. Keep playing.").arg(QString::fromStdString(s.doing)));
    }
    if (s.looks == surprise_seen)
        return;
    surprise_seen = s.looks;
    if (!std::exchange(surprise_were, false))
        return;
    if (s.rot && s.news.empty() && !s.what.empty())
        return say(tr("Rotted: %1. %2 now, in the recipe.").arg(QString::fromStdString(s.what.back()), linesText(s.rotted)), int(ui::Tone::Ok));
    if (!s.news.empty())
        return say(QString::fromStdString(s.news), int(ui::Tone::Warning));
    if (s.what.empty())
        return message->hide(); // another game
    QStringList what;
    for (auto &w : s.what)
        what << QString::fromStdString(w);
    say(tr("Changed: %1. They're in the recipe; press again for others in their place.").arg(what.join(", ")), int(ui::Tone::Ok));
}

void FunctionsPage::updateEffects()
{
    updateSurprise();
    auto e = source.effects();
    effects_button->setEnabled(!e.looking);
    QString text = !e.looking ? tr("What Do They Do?")
                   : e.of     ? tr("Trying %1 of %2…").arg(std::min(e.tried + 1, e.of)).arg(e.of)
                              : tr("Trying…");
    if (effects_button->text() != text)
        effects_button->setText(text);
    int row = selectedRow();
    showEffect(row >= 0 ? &shown[size_t(row)] : nullptr);
    if (e.looking)
        effects_were = true;
    if (e.looking || e.looks == effects_seen)
        return;
    effects_seen = e.looks;
    if (!std::exchange(effects_were, false))
        return; // finished before the page was here
    table->resizeColumnToContents(Without);
    applyFilter(); // "Does something" has more to show now
    if (!e.news.empty())
        say(QString::fromStdString(e.news), int(ui::Tone::Warning));
    else if (e.of) // else another game was loaded meanwhile
        say(tr("Tried %1. Without %2 of them something was different: choose Does something in the list above.").arg(e.of).arg(e.different),
            int(ui::Tone::Ok));
}

void FunctionsPage::showEffect(const FunctionRow *r)
{
    effect_view->setEffect(r ? r->effect : nullptr);
}

int FunctionsPage::selectedRow() const
{
    auto rows = table->selectionModel() ? table->selectionModel()->selectedRows() : QModelIndexList{};
    if (rows.isEmpty() || size_t(rows.front().row()) >= shown.size())
        return -1;
    return rows.front().row();
}

void FunctionsPage::itemChanged(QTableWidgetItem *item)
{
    if (filling || size_t(item->row()) >= shown.size())
        return;
    if (item->column() == Off)
        offChanged(item);
    else if (item->column() == Guard)
        guardChanged(item);
}

void FunctionsPage::guardChanged(QTableWidgetItem *item)
{
    auto &r = shown[size_t(item->row())];
    bool on = item->checkState() == Qt::Checked;
    if (on == r.protect.has_value() || !r.body_bytes)
        return;
    auto err = source.protect(r.f.entry, on, false); // with what it calls: the box below the table
    if (!err.empty())
    {
        fill(item->row(), r);
        say(tr("Couldn't protect it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
        return;
    }
    say(on ? tr("Protected %1: no rule and no paint changes its code now. Save the recipe to keep it.").arg(cpu(r))
           : tr("%1 isn't protected any more.").arg(cpu(r)),
        int(ui::Tone::Ok));
    updateRows();
    if (item->row() == selectedRow())
        selectionChanged(); // the Protect box below agrees
}

void FunctionsPage::offChanged(QTableWidgetItem *item)
{
    auto &r = shown[size_t(item->row())];
    bool want_off = item->checkState() == Qt::Checked;
    if (want_off == r.off)
        return;
    if (!source.running())
    {
        fill(item->row(), r); // back as it was
        not_running->show();
        return;
    }
    auto err = source.flip(r.f.entry);
    if (!err.empty())
    {
        fill(item->row(), r);
        say(tr("Couldn't switch it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    }
    else
    {
        r.off = want_off; // what it will be after the next frame; the timer reads it back
        say(want_off ? tr("Turned %1 off; its code is guarded from other corruption while it's off. Watch the "
                          "game: if nothing changes, try the next one.")
                           .arg(cpu(r))
                     : tr("Turned %1 back on.").arg(cpu(r)));
    }
}

void FunctionsPage::selectionChanged()
{
    int row = selectedRow();
    if (holding)
        auditionSelected(); // the arrows go on to the next one
    details->setVisible(row >= 0);
    showEffect(row >= 0 ? &shown[size_t(row)] : nullptr);
    if (row < 0)
        return;
    auto &r = shown[size_t(row)];
    selecting = true;
    QString label = QString::fromStdString(r.label);
    selected_label->setText(label.isEmpty() ? cpu(r) : cpu(r) + " · " + label);
    name->setText(QString::fromStdString(r.my_name));
    protect->setChecked(r.protect.has_value());
    deep->setChecked(r.protect && r.protect->deep);
    deep->setEnabled(r.protect.has_value());
    protect->setEnabled(r.body_bytes > 0);
    bool can_switch = r.f.type != CallType::Mixed;
    keep_button->setEnabled(can_switch);
    hold_button->setEnabled(can_switch || holding);
    forget_button->setEnabled(r.kept.has_value());
    hotkey->setCurrentIndex(r.kept ? r.kept->hotkey : 0);
    start_off->setChecked(r.kept && r.kept->start_off);
    {
        QSignalBlocker quiet(gate);
        gate->clear();
        gate->addItem(tr("No trigger"), QString());
        gate->setItemData(0, tr("Only you, the button, Starts off and the timer turn it off"), Qt::ToolTipRole);
        ui::addTriggers(gate, source.triggers(), r.kept ? ui::gateKey(r.kept->gate) : QString(),
                        { tr("Off while %1"), tr("Off while not %1"), tr("Off in frames where %1"),
                          tr("Off in frames where it is not so that %1"),
                          tr("The switch follows a trigger this game doesn't have: it stays on. Make it on the Triggers page "
                             "or in the script, or pick another.") });
    }
    timer_check->setChecked(r.kept && r.kept->every);
    if (r.kept && r.kept->every)
    {
        timer_for->setValue(r.kept->for_frames / 60.0);
        timer_every->setValue(r.kept->every / 60.0);
    }
    skip_slider->setEnabled(can_switch);
    skip_slider->setValue(r.skips);
    skip_text->setText(r.skips ? tr("%1% of frames").arg(r.skips) : tr("Never"));
    show_button->setEnabled(!r.runs.empty());
    change_button->setEnabled(r.body_bytes > 0);
    stand_in_button->setEnabled(r.body_bytes > 0 && can_switch);
    selecting = false;
    gateChanged();
}

// A switch that follows a trigger has no start and no timer of its own.
void FunctionsPage::gateChanged()
{
    bool own = ui::gateOf(gate).empty();
    for (QWidget *w : std::initializer_list<QWidget *>{ start_off, timer_check, timer_for, timer_every })
        w->setEnabled(own);
}

void FunctionsPage::applyFilter()
{
    QString want = filter->text().trimmed().toLower().remove('$').remove(':');
    int show = show_filter->currentIndex(), visible = 0;
    for (size_t i = 0; i < shown.size(); i++)
    {
        auto &r = shown[i];
        QString fn = cpu(r).toLower().remove('$').remove(':');
        QString offset = QString::fromStdString(hex_address(r.f.entry, Target::ROM)).toLower();
        QString text = QString::fromStdString(r.label).toLower();
        if (r.kept)
            text += " " + QString::fromStdString(r.kept->note).toLower();
        bool match = (want.isEmpty() || fn.contains(want) || offset.contains(want) || text.contains(want)) &&
                     shows(r, show);
        table->setRowHidden(int(i), !match);
        visible += match;
    }
    // Some hidden: say how many are left, so an empty table never reads as "no functions".
    count->setText(tr("%1 of %2").arg(visible).arg(shown.size()));
    count->setVisible(size_t(visible) < shown.size());
}

void FunctionsPage::nameSelected()
{
    int row = selectedRow();
    if (row < 0 || selecting)
        return;
    rename(row, name->text().trimmed());
}

void FunctionsPage::rename(int row, const QString &text)
{
    if (row < 0 || size_t(row) >= shown.size())
        return;
    auto &r = shown[size_t(row)];
    std::string want = text.toStdString();
    if (want == r.my_name)
        return;
    auto err = source.setName(r.f.entry, want);
    if (!err.empty())
        say(tr("Couldn't save the name: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    else
        say(want.empty() ? tr("Name removed.")
                         : tr("Named %1 \"%2\": everyone who shares the library sees it.").arg(cpu(r), text),
            int(ui::Tone::Ok));
    updateRows();
    if (row == selectedRow() && name->text().trimmed() != text)
    {
        QSignalBlocker block(name);
        name->setText(text); // the field under the table agrees with the cell
    }
    table->resizeRowsToContents();
}

void FunctionsPage::protectChanged()
{
    int row = selectedRow();
    if (row < 0 || selecting)
        return;
    auto &r = shown[size_t(row)];
    bool on = protect->isChecked();
    deep->setEnabled(on);
    auto err = source.protect(r.f.entry, on, on && deep->isChecked());
    if (!err.empty())
    {
        say(tr("Couldn't protect it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
        selecting = true;
        protect->setChecked(r.protect.has_value());
        selecting = false;
        return;
    }
    say(on ? tr("Protected: no rule and no paint changes its code now. Save the recipe to keep it.")
           : tr("Not protected any more."),
        int(ui::Tone::Ok));
    updateRows();
}

void FunctionsPage::keepSelected()
{
    int row = selectedRow();
    if (row < 0)
        return;
    auto &r = shown[size_t(row)];
    std::string note = name->text().trimmed().toStdString();
    if (note.empty())
        note = r.label;
    uint32_t every = 0, for_frames = 0;
    auto follows = ui::gateOf(gate);
    if (follows.empty() && timer_check->isChecked())
    {
        every = uint32_t(std::lround(timer_every->value() * 60));
        for_frames = uint32_t(std::lround(timer_for->value() * 60));
        if (for_frames >= every)
        {
            say(tr("The timer's off time has to be shorter than its cycle."), int(ui::Tone::Warning));
            return;
        }
    }
    auto err = source.keep(r.f.entry, hotkey->currentIndex(), follows.empty() && start_off->isChecked(), note, every, for_frames, follows);
    if (!err.empty())
        say(tr("Couldn't keep it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    else
        say(!follows.empty() ? tr("Kept in the recipe: off while %1, from the next frame. Save the recipe to keep it.").arg(ui::gateText(follows))
            : hotkey->currentIndex()
                ? tr("Kept in the recipe on button %1. Save the recipe to keep it.").arg(hotkey->currentIndex())
                : tr("Kept in the recipe. Save the recipe to keep it."),
            int(ui::Tone::Ok));
    updateRows();
    selectionChanged();
}

void FunctionsPage::skipChanged(int percent)
{
    int row = selectedRow();
    if (row < 0 || selecting)
        return;
    auto &r = shown[size_t(row)];
    bool had = r.skips > 0;
    auto err = source.skip(r.f.entry, percent);
    if (!err.empty())
    {
        say(tr("It can't be skipped: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
        QSignalBlocker block(skip_slider);
        skip_slider->setValue(r.skips);
        return;
    }
    skip_text->setText(percent ? tr("%1% of frames").arg(percent) : tr("Never"));
    if (!percent)
        say(tr("It works in every frame again. Its rule is out of the recipe."), int(ui::Tone::Ok));
    else if (!source.running())
        not_running->show();
    if (percent && !had)
        say(tr("A rule in the recipe skips it now and then. Its Strength in the panel is this slider."), int(ui::Tone::Ok));
    updateRows();
}

void FunctionsPage::forgetSelected()
{
    int row = selectedRow();
    if (row < 0)
        return;
    source.forget(shown[size_t(row)].f.entry);
    say(tr("Removed from the recipe. The function stays as it is now."));
    updateRows();
    selectionChanged();
}

void FunctionsPage::changeSelected()
{
    int row = selectedRow();
    if (row < 0)
        return;
    auto editor = new FunctionEditor(source, shown[size_t(row)], this);
    editor->setAttribute(Qt::WA_DeleteOnClose);
    editor->show();
}

void FunctionsPage::showSelected()
{
    int row = selectedRow();
    if (row < 0 || shown[size_t(row)].runs.empty())
        return;
    auto &r = shown[size_t(row)];
    // The piece holding the entry: a body's pieces can be far apart.
    auto piece = r.runs.front();
    for (auto &p : r.runs)
        if (r.f.entry >= p.first && r.f.entry <= p.second)
            piece = p;
    if (onShowInRom)
        onShowInRom(piece.first, piece.second);
}
