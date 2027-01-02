#include "StrengthMapDialog.hpp"
#include "TriggerCombo.hpp"
#include "UiKit.hpp"
#include "corrupt/revert_log.h"

#include <algorithm>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{

enum
{
    kInput,
    kNot, // UX-20
    kChange,
    kValue,
    kRemove,
    kColumns
};

constexpr MapChange kChanges[] = { MapChange::SetWhileHeld,      MapChange::Set,          MapChange::Add,
                                   MapChange::Subtract,          MapChange::AddWhileHeld, MapChange::SubtractWhileHeld,
                                   MapChange::RevertWhileHeld,   MapChange::Revert };

// The choice in words; not_held (UX-22): for an input that counts while it's up. A trigger
// (#92) is true or false, not held or released.
QString changeLabel(MapChange change, bool not_held, bool trigger)
{
    if (trigger)
    {
        QString word = not_held ? QObject::tr("false") : QObject::tr("true");
        switch (change)
        {
        case MapChange::SetWhileHeld: return QObject::tr("Set while %1").arg(word);
        case MapChange::Set: return QObject::tr("Set when it turns %1").arg(word);
        case MapChange::Add: return QObject::tr("Add when it turns %1").arg(word);
        case MapChange::Subtract: return QObject::tr("Subtract when it turns %1").arg(word);
        case MapChange::AddWhileHeld: return QObject::tr("Add every frame %1").arg(word);
        case MapChange::SubtractWhileHeld: return QObject::tr("Subtract every frame %1").arg(word);
        case MapChange::RevertWhileHeld: return QObject::tr("Revert every frame %1").arg(word);
        case MapChange::Revert: return QObject::tr("Revert when it turns %1").arg(word);
        }
    }
    if (not_held)
        switch (change)
        {
        case MapChange::SetWhileHeld: return QObject::tr("Set while not held");
        case MapChange::Set: return QObject::tr("Set on release");
        case MapChange::Add: return QObject::tr("Add on release");
        case MapChange::Subtract: return QObject::tr("Subtract on release");
        case MapChange::AddWhileHeld: return QObject::tr("Add every frame not held");
        case MapChange::SubtractWhileHeld: return QObject::tr("Subtract every frame not held");
        case MapChange::RevertWhileHeld: return QObject::tr("Revert every frame not held");
        case MapChange::Revert: return QObject::tr("Revert on release");
        }
    switch (change)
    {
    case MapChange::SetWhileHeld: return QObject::tr("Set while held");
    case MapChange::Set: return QObject::tr("Set");
    case MapChange::Add: return QObject::tr("Add");
    case MapChange::Subtract: return QObject::tr("Subtract");
    case MapChange::AddWhileHeld: return QObject::tr("Add while held");
    case MapChange::SubtractWhileHeld: return QObject::tr("Subtract while held");
    case MapChange::RevertWhileHeld: return QObject::tr("Revert while held");
    case MapChange::Revert: return QObject::tr("Revert");
    }
    return {};
}

QString qs(const std::string &s) { return QString::fromStdString(s); }

} // namespace

QString StrengthMapDialog::inputText(const MapInput &input, bool with_not)
{
    if (!input.assigned())
        return QObject::tr("Unassigned");
    MapInput shown = input;
    shown.not_held = shown.not_held && with_not;
    return qs(describe_input(shown));
}

QString StrengthMapDialog::changeTip(MapChange change, bool not_held, bool trigger)
{
    const QString revert_warning =
        QObject::tr("A byte the game or another rule has changed since is left as it is, so a revert may stop short of "
                    "normal. The strength stays: map Subtract too for both");
    if (trigger)
    {
        QString word = not_held ? QObject::tr("false") : QObject::tr("true");
        QString other = not_held ? QObject::tr("true") : QObject::tr("false");
        switch (change)
        {
        case MapChange::SetWhileHeld:
            return QObject::tr("While the trigger is %1, the rule's strength is the value; when it turns %2 it's back "
                               "to what it was")
                .arg(word, other);
        case MapChange::Set:
            return QObject::tr("Each time the trigger turns %1, the rule's strength is set to the value, and it stays").arg(word);
        case MapChange::Add:
            return QObject::tr("Each time the trigger turns %1, the value is added to the rule's strength (up to 100)").arg(word);
        case MapChange::Subtract:
            return QObject::tr("Each time the trigger turns %1, the value is taken off the rule's strength (down to 0)").arg(word);
        case MapChange::AddWhileHeld:
            return QObject::tr("Every frame the trigger is %1 adds the value (60 frames a second: 0.5 adds 30 a second)").arg(word);
        case MapChange::SubtractWhileHeld:
            return QObject::tr("Every frame the trigger is %1 takes the value off (60 frames a second: 0.5 takes 30 a "
                               "second)")
                .arg(word);
        case MapChange::RevertWhileHeld:
            return QObject::tr("Puts the rule's own changes back every frame the trigger is %1, newest first: the value "
                               "is how many firings (or bytes) a frame. The rule doesn't corrupt while it reverts")
                       .arg(word) +
                   "\n" + revert_warning;
        case MapChange::Revert:
            return QObject::tr("Each time the trigger turns %1, the rule's own changes go back, newest first: the value "
                               "is how many firings (or bytes)")
                       .arg(word) +
                   "\n" + revert_warning;
        }
    }
    if (not_held)
        switch (change)
        {
        case MapChange::SetWhileHeld:
            return QObject::tr("While it isn't held, the rule's strength is the value; press it and it's back to what it was");
        case MapChange::Set: return QObject::tr("Each release sets the rule's strength to the value, and it stays");
        case MapChange::Add: return QObject::tr("Each release adds the value to the rule's strength (up to 100)");
        case MapChange::Subtract: return QObject::tr("Each release takes the value off the rule's strength (down to 0)");
        case MapChange::AddWhileHeld:
            return QObject::tr("Every frame it isn't held adds the value (60 frames a second: 0.5 adds 30 a second)");
        case MapChange::SubtractWhileHeld:
            return QObject::tr("Every frame it isn't held takes the value off (60 frames a second: 0.5 takes 30 a second)");
        case MapChange::RevertWhileHeld:
            return QObject::tr("Puts the rule's own changes back every frame it isn't held, newest first: the value is "
                               "how many firings (or bytes) a frame. The rule doesn't corrupt while it reverts") +
                   "\n" + revert_warning;
        case MapChange::Revert:
            return QObject::tr("Each release puts the rule's own changes back, newest first: the value is how many "
                               "firings (or bytes)") +
                   "\n" + revert_warning;
        }
    switch (change)
    {
    case MapChange::SetWhileHeld:
        return QObject::tr("While it's down, the rule's strength is the value; let go and it's back to what it was");
    case MapChange::Set: return QObject::tr("Each press sets the rule's strength to the value, and it stays");
    case MapChange::Add: return QObject::tr("Each press adds the value to the rule's strength (up to 100)");
    case MapChange::Subtract: return QObject::tr("Each press takes the value off the rule's strength (down to 0)");
    case MapChange::AddWhileHeld:
        return QObject::tr("Every frame it's down adds the value (60 frames a second: 0.5 adds 30 a second)");
    case MapChange::SubtractWhileHeld:
        return QObject::tr("Every frame it's down takes the value off (60 frames a second: 0.5 takes 30 a second)");
    case MapChange::RevertWhileHeld:
    case MapChange::Revert:
        return (change == MapChange::RevertWhileHeld
                    ? QObject::tr("Puts the rule's own changes back while it's down, newest first: the value is how many "
                                  "firings (or bytes) a frame. The rule doesn't corrupt while it reverts")
                    : QObject::tr("Each press puts the rule's own changes back, newest first: the value is how many "
                                  "firings (or bytes)")) +
               "\n" + revert_warning;
    }
    return {};
}

StrengthMapDialog::StrengthMapDialog(const QString &rule_name, std::vector<StrengthMapEntry> map, int reset,
                                     int strength, Target target, QWidget *parent)
    : QDialog(parent), entries(std::move(map)), base(std::clamp(reset, -1, 100)), target(target)
{
    setObjectName("strength_map");
    setWindowTitle(tr("Strength Map: %1").arg(rule_name));
    auto layout = new QVBoxLayout(this);

    intro = new QLabel(tr("When <b>%1</b> may fire, and what moves its strength or puts its changes back while you corrupt. "
                               "A game pad input or a trigger replays with a kept moment; a key doesn't.")
                                .arg(rule_name.toHtmlEscaped()),
                            this);
    intro->setObjectName("intro");
    intro->setWordWrap(true);
    layout->addWidget(intro);

    // Only while (#90, here since UX-43): a gate on the rule's When, above what moves its strength.
    auto while_row = new QHBoxLayout;
    while_label = new QLabel(tr("Only while"), this);
    while_combo = new QComboBox(this);
    while_combo->setObjectName("while");
    while_combo->setAccessibleName(tr("Only while this trigger is true"));
    while_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    while_label->setBuddy(while_combo);
    while_row->addWidget(while_label);
    while_row->addWidget(while_combo, 1);
    layout->addLayout(while_row);
    connect(while_combo, &QComboBox::currentIndexChanged, this, [this] {
        auto key = while_combo->currentData().toString();
        when.only_while = TriggerCombo::name(key);
        when.only_while_not = key.startsWith('!');
        if (onOnlyWhile)
            onOnlyWhile(when.only_while, when.only_while_not);
    });
    fillOnlyWhile();

    // Base strength on reset (UX-23): where each run starts, so a map's changes don't carry over.
    auto reset_row = new QHBoxLayout;
    reset_on = new QCheckBox(tr("Base strength on reset"), this);
    reset_on->setObjectName("reset_on");
    reset_on->setToolTip(tr("Ticked: each time you start corrupting, the rule's strength starts here, wherever the "
                            "map took it last time. Unticked: it starts where it was left"));
    reset_slider = new QSlider(Qt::Horizontal, this);
    reset_slider->setObjectName("reset_slider");
    reset_slider->setRange(0, 100);
    reset_slider->setToolTip(tr("The strength each run starts at, 0 to 100"));
    reset_slider->setAccessibleName(tr("Base strength on reset"));
    reset_value = new QSpinBox(this);
    reset_value->setObjectName("reset_value");
    reset_value->setRange(0, 100);
    reset_value->setToolTip(tr("The strength each run starts at, 0 to 100"));
    reset_value->setAccessibleName(tr("Base strength on reset"));
    int shown = base >= 0 ? base : std::clamp(strength, 0, 100);
    reset_slider->setValue(shown);
    reset_value->setValue(shown);
    reset_on->setChecked(base >= 0);
    reset_slider->setEnabled(base >= 0);
    reset_value->setEnabled(base >= 0);
    reset_row->addWidget(reset_on);
    reset_row->addWidget(reset_slider, 1);
    reset_row->addWidget(reset_value);
    layout->addLayout(reset_row);
    connect(reset_slider, &QSlider::valueChanged, this, [this](int v) {
        reset_value->setValue(v);
        if (reset_on->isChecked())
            setBase(v);
    });
    connect(reset_value, &QSpinBox::valueChanged, this, [this](int v) { reset_slider->setValue(v); });
    connect(reset_on, &QCheckBox::toggled, this, [this](bool on) {
        reset_slider->setEnabled(on);
        reset_value->setEnabled(on);
        setBase(on ? reset_slider->value() : -1);
    });

    auto head = new QHBoxLayout;
    head->addWidget(ui::heading(tr("Inputs"), this));
    head->addStretch(1);
    add = new QPushButton(ui::icon("plus"), tr("Input"), this);
    add->setObjectName("add_input");
    add->setAutoDefault(false);
    add->setToolTip(tr("Adds an input to the map: pick what it is in its first column"));
    connect(add, &QPushButton::clicked, this, &StrengthMapDialog::addEntry);
    head->addWidget(add);
    layout->addLayout(head);

    table = new QTableWidget(0, kColumns, this);
    table->setObjectName("inputs");
    table->setHorizontalHeaderLabels({ tr("Input"), tr("Not held"), tr("Change"), tr("Strength"), QString() });
    table->horizontalHeaderItem(kInput)->setToolTip(tr("What moves the strength: a key or button, the game pad's, or one of the game's triggers"));
    table->horizontalHeaderItem(kNot)->setToolTip(tr("Ticked: the input counts while it is up, and letting go is its press; a trigger counts while it is false"));
    table->horizontalHeaderItem(kChange)->setToolTip(tr("What a press does to the rule's strength"));
    table->horizontalHeaderItem(kValue)->setToolTip(tr("The value it sets, adds or takes off: 0 to 100. For Revert: how many firings or bytes go back"));
    table->verticalHeader()->setVisible(false);
    auto header = table->horizontalHeader();
    header->setSectionResizeMode(kInput, QHeaderView::Stretch);
    header->setSectionResizeMode(kNot, QHeaderView::Fixed); // fitColumns() sizes them
    header->setSectionResizeMode(kChange, QHeaderView::Fixed);
    header->setSectionResizeMode(kValue, QHeaderView::Fixed);
    header->setSectionResizeMode(kRemove, QHeaderView::Fixed);
    header->setHighlightSections(false);
    table->setColumnWidth(kRemove, ui::rowBinWidth(table));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setFocusPolicy(Qt::NoFocus);
    table->setToolTip(tr("The map's inputs, applied top to bottom each frame"));
    table->setAccessibleName(tr("Inputs"));
    layout->addWidget(table, 1);

    empty = new QLabel(tr("No inputs yet: + Input adds one."), this);
    ui::setTone(empty, ui::Tone::Secondary);
    layout->addWidget(empty);

    box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    box->button(QDialogButtonBox::Close)->setToolTip(tr("Closes the map; every change is already in the recipe"));
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(box);

    choosePad = [this](MapInput &input) {
        PadDialog pad(input, this);
        if (pad.exec() != QDialog::Accepted)
            return false;
        input = pad.input();
        return true;
    };

    resize(720, 320);
    rebuild();
}

StrengthMapDialog::StrengthMapDialog(const std::vector<MapInput> &inputs, QWidget *parent)
    : StrengthMapDialog(QString(), {}, -1, 0, Target::ROM, parent)
{
    only_inputs = true;
    for (auto &input : inputs)
        entries.push_back({ .input = input, .change = MapChange::Set });
    setObjectName("reset_inputs");
    setWindowTitle(tr("What Resets the Recipe"));
    intro->setText(tr("Each press of one of these does what <b>Reset to Normal and Continue Corrupting</b> does: "
                      "everything goes back, paint too, and the rules start again from there. A trigger's press is "
                      "the moment it turns true, such as a level that starts to load."));
    for (QWidget *w : std::initializer_list<QWidget *>{ while_label, while_combo, reset_on, reset_slider, reset_value })
        w->hide();
    add->setToolTip(tr("Adds an input: pick what it is in its first column"));
    table->horizontalHeaderItem(kInput)->setToolTip(tr("What puts everything back: a key or button, the game pad's, or one of the game's triggers"));
    table->horizontalHeaderItem(kNot)->setToolTip(tr("Ticked: letting go resets; for a trigger, turning false"));
    table->setToolTip(tr("The inputs that reset the recipe: any of them does"));
    table->setColumnHidden(kChange, true);
    table->setColumnHidden(kValue, true);
    box->button(QDialogButtonBox::Close)->setToolTip(tr("Closes the list; every change is already in the recipe"));
    resize(520, 300);
    rebuild();
}

void StrengthMapDialog::addEntry()
{
    if (entries.size() >= kMaxMapEntries)
        return;
    entries.push_back({});
    if (entries.size() == 1 && base < 0 && !only_inputs)
    {
        QSignalBlocker block(reset_on); // one change, not two
        reset_on->setChecked(true);
        reset_slider->setEnabled(true);
        reset_value->setEnabled(true);
        base = reset_slider->value(); // a new map starts its runs at the rule's strength
    }
    changed();
    rebuild();
}

void StrengthMapDialog::setBase(int value)
{
    if (value == base)
        return;
    base = value;
    changed();
}

void StrengthMapDialog::listenFor(int row)
{
    if (row < 0 || row >= int(entries.size()) || !listen)
        return;
    listening = row;
    if (auto b = qobject_cast<QPushButton *>(table->cellWidget(row, kInput)))
        b->setText(tr("Press a key or button… (Esc: none)"));
    listen([this, row](QString key) { heard(row, key); });
}

void StrengthMapDialog::heard(int row, const QString &key)
{
    listening = -1;
    if (row >= 0 && row < int(entries.size()) && !key.isEmpty())
    {
        entries[size_t(row)].input = MapInput{ .key = key.toStdString(), .not_held = entries[size_t(row)].input.not_held };
        changed();
    }
    showInput(row);
}

namespace
{
QString notHeldTip(const MapInput &input)
{
    if (!input.trigger.empty())
        return QObject::tr("Counts while the trigger is false instead: Add every frame then adds whenever it isn't true, "
                           "and a one-press change happens when it turns false");
    return QObject::tr("Counts while the input is up instead: Add while held then adds whenever it isn't held, "
                       "and a one-press change happens when you let go. A key counts as up while the game window "
                       "doesn't have the keys");
}
} // namespace

QString StrengthMapDialog::tipForNot(const MapInput &input) const
{
    if (!only_inputs)
        return notHeldTip(input);
    return input.trigger.empty() ? tr("Resets when you let go instead of when you press")
                                 : tr("Resets when the trigger turns false instead of when it turns true");
}

QString StrengthMapDialog::rowText(const MapInput &input) const
{
    QString text = inputText(input, false);
    if (!input.trigger.empty() && triggers_known && !game_triggers.count(input.trigger) &&
        std::find(scripted.begin(), scripted.end(), input.trigger) == scripted.end())
        text += " " + tr("(this game has no such trigger)");
    return text;
}

void StrengthMapDialog::showInput(int row)
{
    if (row < 0 || row >= int(entries.size()))
        return;
    auto &input = entries[size_t(row)].input;
    if (auto b = qobject_cast<QPushButton *>(table->cellWidget(row, kInput)))
    {
        b->setText(rowText(input));
        if (b->menu())
            for (auto a : b->menu()->actions())
                if (a->objectName() == "unassign")
                    a->setEnabled(input.assigned());
    }
    // The words of Change and Not held follow the kind of input (#92).
    if (auto cell = table->cellWidget(row, kChange))
        if (auto change = cell->findChild<QComboBox *>(QString("change_%1").arg(row)))
            labelChanges(change, input);
    if (auto cell = table->cellWidget(row, kNot))
        if (auto not_held = cell->findChild<QCheckBox *>(QString("not_held_%1").arg(row)))
            not_held->setToolTip(tipForNot(input));
    fitColumns();
}

void StrengthMapDialog::setTriggers(MemoryTriggers triggers, std::vector<std::string> from_script)
{
    game_triggers = std::move(triggers);
    scripted = std::move(from_script);
    for (auto &name : scripted)
        game_triggers.erase(name); // the script's goes before the game's
    triggers_known = true;
    fillOnlyWhile();
    rebuild();
}

void StrengthMapDialog::setWhen(const Trigger &rule_when)
{
    when = rule_when;
    fillOnlyWhile();
}

void StrengthMapDialog::fillOnlyWhile()
{
    QSignalBlocker quiet(while_combo); // filling it isn't a choice
    while_combo->clear();
    while_combo->addItem(tr("Always (no trigger)"), QString());
    while_combo->setItemData(0, tr("The rule fires on its own timing, whatever the game is doing"), Qt::ToolTipRole);
    TriggerCombo{ game_triggers, scripted, "%1", tr("Not %1"), tr("Only in frames where %1"),
                  tr("Only in frames where it is not so that %1") }
        .fill(while_combo, TriggerCombo::key(when.only_while, when.only_while_not));
    bool can_wait = when.type != TriggerType::AtLoad && !when.on_turn();
    while_combo->setEnabled(can_wait);
    while_combo->setToolTip(
        can_wait ? tr("Makes the rule wait for the game: it only fires in frames where this trigger is true (Airborne: "
                      "every frame Mario is in the air). It keeps its own timing, so let it fire every frame for \"the "
                      "whole time\". The strength below goes on moving while it waits. Triggers are made on the "
                      "Workshop's Triggers page, or on Find for a place you don't know yet.")
        : when.on_turn() ? tr("Greyed: this rule fires each time a trigger turns, and one trigger is enough")
                         : tr("Greyed: this rule fires once as the run starts, before the game has run"));
}

void StrengthMapDialog::triggerFor(int row, const std::string &name)
{
    if (row < 0 || row >= int(entries.size()) || name.empty())
        return;
    if (listening == row && stopListening)
        stopListening();
    if (listening == row)
        listening = -1;
    entries[size_t(row)].input = MapInput{ .trigger = name, .not_held = entries[size_t(row)].input.not_held };
    changed();
    showInput(row);
}

void StrengthMapDialog::padFor(int row)
{
    if (row < 0 || row >= int(entries.size()) || !choosePad)
        return;
    MapInput input = entries[size_t(row)].input;
    bool not_held = input.not_held;
    if (!choosePad(input))
        return;
    if (listening == row)
        stopHearing();
    input.not_held = not_held; // a new input, the same way of counting
    entries[size_t(row)].input = input;
    changed();
    showInput(row);
}

void StrengthMapDialog::done(int result)
{
    stopHearing();
    QDialog::done(result);
}

// The next key isn't for this dialog any more. The app's listener holds on to it until told.
void StrengthMapDialog::stopHearing()
{
    if (listening >= 0 && stopListening)
        stopListening();
    listening = -1;
}

void StrengthMapDialog::labelChanges(QComboBox *change, const MapInput &input)
{
    QStringList tips;
    bool not_held = input.not_held, trigger = !input.trigger.empty();
    for (size_t c = 0; c < std::size(kChanges) && int(c) < change->count(); c++)
    {
        change->setItemText(int(c), changeLabel(kChanges[c], not_held, trigger));
        QString tip = changeTip(kChanges[c], not_held, trigger);
        if (is_revert(kChanges[c]) && !revert_suits(target))
            tip += "\n\n" + tr("Greyed: not on %1. Putting an old value back into the game's live memory can crash it; "
                               "Revert is for the rom, picture, vram, cgram and oam")
                                .arg(qs(target_name(target)));
        tips << tip;
    }
    ui::itemTips(change, tips);
}

void StrengthMapDialog::fitColumns()
{
    // The cell widgets' sizes changed (Revert's by-choice came or went): fit the columns again.
    for (int c : { int(kNot), int(kChange), int(kValue) })
    {
        auto header_text = table->horizontalHeaderItem(c) ? table->horizontalHeaderItem(c)->text() : QString();
        int width = table->horizontalHeader()->fontMetrics().horizontalAdvance(header_text) + 16;
        for (int r = 0; r < table->rowCount(); r++)
            if (auto w = table->cellWidget(r, c))
                width = std::max(width, w->sizeHint().width() + 4);
        table->setColumnWidth(c, width);
    }
}

void StrengthMapDialog::changed()
{
    if (only_inputs)
    {
        std::vector<MapInput> inputs;
        for (auto &e : entries)
            inputs.push_back(e.input);
        if (onInputs)
            onInputs(inputs);
        return;
    }
    if (onChanged)
        onChanged(entries, base);
}

void StrengthMapDialog::rebuild()
{
    table->setRowCount(0);
    table->setRowCount(int(entries.size()));
    for (int i = 0; i < int(entries.size()); i++)
    {
        auto &e = entries[size_t(i)];

        auto input = new QPushButton(rowText(e.input), table);
        input->setObjectName(QString("input_%1").arg(i));
        input->setAutoDefault(false);
        input->setToolTip(only_inputs
                              ? tr("What puts everything back: click to pick a key or button, the game pad's, or a trigger")
                              : tr("What moves the strength: click to map a key or button, the game pad's, or a trigger"));
        auto menu = new QMenu(input);
        menu->setToolTipsVisible(true);
        auto key = menu->addAction(tr("Map to a Key or Button…"), this, [this, i] { listenFor(i); });
        key->setObjectName("map_key");
        key->setToolTip(tr("Listens for the next key, or a joystick's button, as Settings > Shortcuts does"));
        key->setEnabled(bool(listen));
        // listen may be set after the rows are built (the panel sets it after opening): ask again.
        connect(menu, &QMenu::aboutToShow, key, [this, key] { key->setEnabled(bool(listen)); });
        auto pad = menu->addAction(tr("Map to the Game Pad…"), this, [this, i] { padFor(i); });
        pad->setObjectName("map_pad");
        pad->setToolTip(tr("A button of the game's own pad (P1 to P5, or any): what the game sees, whatever is mapped to it"));
        // The game's triggers (#92): held while true.
        auto triggers = menu->addMenu(tr("Map to a Trigger"));
        triggers->setToolTipsVisible(true);
        triggers->menuAction()->setObjectName("map_trigger");
        for (auto &name : scripted)
        {
            auto one = triggers->addAction(qs(name), this, [this, i, name] { triggerFor(i, name); });
            one->setToolTip(tr("Held while the recipe's script has %1 on").arg(qs(name)));
        }
        for (auto &[name, trigger] : game_triggers)
        {
            auto one = triggers->addAction(qs(name), this, [this, i, name] { triggerFor(i, name); });
            one->setToolTip(tr("Held while %1").arg(qs(describe_memory_trigger(trigger))));
        }
        triggers->menuAction()->setEnabled(!game_triggers.empty() || !scripted.empty());
        triggers->menuAction()->setToolTip(
            game_triggers.empty() && scripted.empty()
                ? tr("This game has no triggers yet: make one on the Workshop's Triggers page, or on Find when you don't know the address")
                : tr("One of the game's triggers: it counts as held while it is true, as the game's memory says"));
        auto none = menu->addAction(tr("Unassign"), this, [this, i] {
            if (listening == i)
                stopHearing();
            entries[size_t(i)].input = {};
            changed();
            showInput(i);
        });
        none->setObjectName("unassign");
        none->setToolTip(tr("No input: the entry does nothing until it has one"));
        none->setEnabled(e.input.assigned());
        input->setMenu(menu);
        table->setCellWidget(i, kInput, input);

        // Not held (UX-20): the input counts while it is up. Centred in its cell.
        auto not_box = new QWidget(table);
        auto not_row = new QHBoxLayout(not_box);
        not_row->setContentsMargins(0, 0, 0, 0);
        auto not_held = new QCheckBox(not_box);
        not_held->setObjectName(QString("not_held_%1").arg(i));
        not_held->setChecked(e.input.not_held);
        not_held->setToolTip(tipForNot(e.input));
        not_held->setAccessibleName(tr("Not held"));
        connect(not_held, &QCheckBox::toggled, this, [this, i](bool on) {
            entries[size_t(i)].input.not_held = on;
            changed();
        });
        not_row->addStretch(1);
        not_row->addWidget(not_held);
        not_row->addStretch(1);
        table->setCellWidget(i, kNot, not_box);

        auto change = new QComboBox(table);
        change->setObjectName(QString("change_%1").arg(i));
        QStringList tips;
        for (size_t c = 0; c < std::size(kChanges); c++)
            change->addItem(QString());
        labelChanges(change, e.input);
        // Revert where it suits (UX-21): greyed on the RAMs (labelChanges says why).
        if (!revert_suits(target))
            if (auto model = qobject_cast<QStandardItemModel *>(change->model()))
                for (int c = 0; c < int(std::size(kChanges)); c++)
                    if (is_revert(kChanges[c]) && kChanges[c] != e.change)
                        model->item(c)->setEnabled(false);
        // Not held reworded (UX-22): the same choices, said for an input that's up.
        connect(not_held, &QCheckBox::toggled, this, [this, change, i](bool) {
            labelChanges(change, entries[size_t(i)].input);
            fitColumns();
        });
        change->setToolTip(tr("What a press does to the rule's strength, or Revert: its changes put back"));
        change->setCurrentIndex(int(std::find(std::begin(kChanges), std::end(kChanges), e.change) - std::begin(kChanges)));

        // Revert's step (UX-21): beside it, only for Revert.
        auto by = new QComboBox(table);
        by->setObjectName(QString("by_%1").arg(i));
        by->addItem(tr("by firing"));
        by->addItem(tr("by byte"));
        ui::itemTips(by, { tr("One step is all the bytes one firing changed: an area comes back whole"),
                           tr("One step is one byte, the newest first: an area comes back bit by bit") });
        by->setToolTip(tr("What one step of the revert puts back"));
        by->setCurrentIndex(e.by == RevertBy::Byte ? 1 : 0);
        by->setVisible(is_revert(e.change));
        connect(by, &QComboBox::currentIndexChanged, this, [this, i](int index) {
            entries[size_t(i)].by = index == 1 ? RevertBy::Byte : RevertBy::Firing;
            changed();
        });
        connect(change, &QComboBox::currentIndexChanged, this, [this, i, by](int index) {
            if (index >= 0 && index < int(std::size(kChanges)))
            {
                entries[size_t(i)].change = kChanges[index];
                by->setVisible(is_revert(kChanges[index]));
                fitColumns();
                changed();
            }
        });
        auto change_box = new QWidget(table);
        auto change_row = new QHBoxLayout(change_box);
        change_row->setContentsMargins(0, 0, 0, 0);
        change_row->setSpacing(2);
        change_row->addWidget(change);
        change_row->addWidget(by);
        table->setCellWidget(i, kChange, change_box);

        auto value_box = new QWidget(table);
        auto value_row = new QHBoxLayout(value_box);
        value_row->setContentsMargins(4, 0, 4, 0);
        auto slider = new QSlider(Qt::Horizontal, value_box);
        slider->setObjectName(QString("value_slider_%1").arg(i));
        slider->setRange(0, 1000); // tenths
        slider->setSingleStep(1);
        slider->setPageStep(10);
        slider->setMinimumWidth(110);
        slider->setToolTip(tr("The value: 0 to 100, in tenths for the per-frame changes"));
        auto spin = new QDoubleSpinBox(value_box);
        spin->setObjectName(QString("value_%1").arg(i));
        spin->setRange(0.0, 100.0);
        spin->setDecimals(1);
        spin->setSingleStep(0.5);
        spin->setToolTip(tr("The value, typed: 0 to 100, one decimal. The rule's strength is always a whole percent"));
        slider->setValue(int(std::lround(e.value * 10)));
        spin->setValue(e.value);
        connect(slider, &QSlider::valueChanged, this, [this, i, spin](int tenths) {
            QSignalBlocker block(spin);
            spin->setValue(tenths / 10.0);
            entries[size_t(i)].value = tenths / 10.0;
            changed();
        });
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, i, slider](double v) {
            QSignalBlocker block(slider);
            slider->setValue(int(std::lround(v * 10)));
            entries[size_t(i)].value = v;
            changed();
        });
        value_row->addWidget(slider, 1);
        value_row->addWidget(spin);
        table->setCellWidget(i, kValue, value_box);

        auto bin = ui::rowBin(only_inputs ? tr("Removes this input: it doesn't reset anything any more")
                                          : tr("Removes this input from the map"),
                              table);
        bin->setObjectName(QString("remove_input_%1").arg(i));
        connect(
            bin, &QPushButton::clicked, this,
            [this, i] {
                if (i >= int(entries.size()))
                    return;
                stopHearing(); // whichever row it is for: the rows move
                entries.erase(entries.begin() + i);
                changed();
                rebuild();
            },
            Qt::QueuedConnection);
        table->setCellWidget(i, kRemove, bin);
    }
    table->resizeRowsToContents();
    fitColumns();
    table->setVisible(!entries.empty());
    empty->setVisible(entries.empty());
}

PadDialog::PadDialog(const MapInput &start, QWidget *parent)
    : QDialog(parent)
{
    setObjectName("pad_dialog");
    setWindowTitle(tr("Map to the Game Pad"));
    auto layout = new QVBoxLayout(this);
    auto form = ui::form();
    pad = new QComboBox(this);
    pad->setObjectName("pad");
    QStringList tips;
    pad->addItem(tr("Any pad"), kAnyPad);
    tips << tr("Whichever pad presses it");
    for (int p = 1; p <= std::max(5, start.is_pad() ? start.pad : 0); p++) // a recipe can say up to 8
    {
        pad->addItem(tr("P%1").arg(p), p);
        tips << tr("Only pad %1 (Settings > Controllers, Controller %1)").arg(p);
    }
    ui::itemTips(pad, tips);
    pad->setToolTip(tr("Which of the game's pads"));
    int at = pad->findData(start.is_pad() ? start.pad : kAnyPad);
    pad->setCurrentIndex(at < 0 ? 0 : at);
    form->addRow(tr("Pad:"), pad);
    layout->addLayout(form);

    // The pad's buttons, roughly where they are on it.
    auto grid = new QGridLayout;
    auto group = new QButtonGroup(this);
    group->setExclusive(true);
    struct Place
    {
        uint16_t button;
        int row, column;
    };
    // The d-pad on the left, A B X Y on the right, Select and Start between, L and R on top.
    const Place places[] = { { kPadL, 0, 0 },      { kPadR, 0, 6 },     { kPadUp, 1, 1 },    { kPadX, 1, 5 },
                             { kPadLeft, 2, 0 },   { kPadRight, 2, 2 }, { kPadY, 2, 4 },     { kPadA, 2, 6 },
                             { kPadDown, 3, 1 },   { kPadB, 3, 5 },     { kPadSelect, 2, 3 }, { kPadStart, 3, 3 } };
    QPushButton *ok = nullptr;
    auto box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok = box->button(QDialogButtonBox::Ok);
    ok->setToolTip(tr("Maps the entry to this pad's button"));
    box->button(QDialogButtonBox::Cancel)->setToolTip(tr("Leaves the entry as it was"));
    for (auto &p : places)
    {
        auto name = qs(pad_button_name(p.button));
        auto b = new QPushButton(name, this);
        b->setObjectName("pad_" + name);
        b->setCheckable(true);
        b->setAutoDefault(false);
        b->setToolTip(tr("The pad's %1 button").arg(name));
        b->setChecked(start.is_pad() && start.buttons == p.button);
        b->setMinimumWidth(fontMetrics().horizontalAdvance("Select") + 24);
        group->addButton(b);
        grid->addWidget(b, p.row, p.column);
        connect(b, &QPushButton::toggled, this, [this, ok, button = p.button](bool on) {
            if (on)
                this->button = button;
            ok->setEnabled(this->button != 0);
        });
    }
    if (start.is_pad())
        button = start.buttons;
    ok->setEnabled(button != 0);
    grid->setHorizontalSpacing(6);
    layout->addWidget(new QLabel(tr("Button:"), this));
    layout->addLayout(grid);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(box);
}

MapInput PadDialog::input() const
{
    MapInput in;
    in.pad = pad->currentData().toInt();
    in.buttons = button;
    return in;
}
