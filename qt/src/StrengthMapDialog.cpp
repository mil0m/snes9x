#include "StrengthMapDialog.hpp"
#include "UiKit.hpp"

#include <QButtonGroup>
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
#include <QTableWidget>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{

enum
{
    kInput,
    kChange,
    kValue,
    kRemove,
    kColumns
};

constexpr MapChange kChanges[] = { MapChange::SetWhileHeld, MapChange::Set, MapChange::Add,
                                   MapChange::Subtract, MapChange::AddWhileHeld, MapChange::SubtractWhileHeld };

QString changeLabel(MapChange change)
{
    switch (change)
    {
    case MapChange::SetWhileHeld: return QObject::tr("Set while held");
    case MapChange::Set: return QObject::tr("Set");
    case MapChange::Add: return QObject::tr("Add");
    case MapChange::Subtract: return QObject::tr("Subtract");
    case MapChange::AddWhileHeld: return QObject::tr("Add while held");
    case MapChange::SubtractWhileHeld: return QObject::tr("Subtract while held");
    }
    return {};
}

QString qs(const std::string &s) { return QString::fromStdString(s); }

} // namespace

QString StrengthMapDialog::inputText(const MapInput &input)
{
    if (!input.assigned())
        return QObject::tr("Unassigned");
    return qs(describe_input(input));
}

QString StrengthMapDialog::changeTip(MapChange change)
{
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
    }
    return {};
}

StrengthMapDialog::StrengthMapDialog(const QString &rule_name, std::vector<StrengthMapEntry> map, QWidget *parent)
    : QDialog(parent), entries(std::move(map))
{
    setObjectName("strength_map");
    setWindowTitle(tr("Strength Map: %1").arg(rule_name));
    auto layout = new QVBoxLayout(this);

    auto intro = new QLabel(tr("Inputs that move <b>%1</b>'s strength while you corrupt. A game pad input "
                               "replays with a kept moment; a key doesn't.")
                                .arg(rule_name.toHtmlEscaped()),
                            this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto head = new QHBoxLayout;
    head->addWidget(ui::heading(tr("Inputs"), this));
    head->addStretch(1);
    auto add = new QPushButton(ui::icon("plus"), tr("Input"), this);
    add->setObjectName("add_input");
    add->setAutoDefault(false);
    add->setToolTip(tr("Adds an input to the map: pick what it is in its first column"));
    connect(add, &QPushButton::clicked, this, &StrengthMapDialog::addEntry);
    head->addWidget(add);
    layout->addLayout(head);

    table = new QTableWidget(0, kColumns, this);
    table->setObjectName("inputs");
    table->setHorizontalHeaderLabels({ tr("Input"), tr("Change"), tr("Strength"), QString() });
    table->horizontalHeaderItem(kInput)->setToolTip(tr("What moves the strength: a key or button, or the game pad's"));
    table->horizontalHeaderItem(kChange)->setToolTip(tr("What a press does to the rule's strength"));
    table->horizontalHeaderItem(kValue)->setToolTip(tr("The value it sets, adds or takes off: 0 to 100"));
    table->verticalHeader()->setVisible(false);
    auto header = table->horizontalHeader();
    header->setSectionResizeMode(kInput, QHeaderView::Stretch);
    header->setSectionResizeMode(kChange, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kValue, QHeaderView::ResizeToContents);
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

    auto box = new QDialogButtonBox(QDialogButtonBox::Close, this);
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

    resize(620, 320);
    rebuild();
}

void StrengthMapDialog::addEntry()
{
    if (entries.size() >= kMaxMapEntries)
        return;
    entries.push_back({});
    changed();
    rebuild();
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
        entries[size_t(row)].input = MapInput{ .key = key.toStdString() };
        changed();
    }
    showInput(row);
}

void StrengthMapDialog::showInput(int row)
{
    if (row < 0 || row >= int(entries.size()))
        return;
    auto &input = entries[size_t(row)].input;
    if (auto b = qobject_cast<QPushButton *>(table->cellWidget(row, kInput)))
    {
        b->setText(inputText(input));
        if (b->menu())
            for (auto a : b->menu()->actions())
                if (a->objectName() == "unassign")
                    a->setEnabled(input.assigned());
    }
}

void StrengthMapDialog::padFor(int row)
{
    if (row < 0 || row >= int(entries.size()) || !choosePad)
        return;
    MapInput input = entries[size_t(row)].input;
    if (!choosePad(input))
        return;
    entries[size_t(row)].input = input;
    changed();
    showInput(row);
}

void StrengthMapDialog::done(int result)
{
    if (listening >= 0 && stopListening)
        stopListening();
    listening = -1;
    QDialog::done(result);
}

void StrengthMapDialog::changed()
{
    if (onChanged)
        onChanged(entries);
}

void StrengthMapDialog::rebuild()
{
    table->setRowCount(0);
    table->setRowCount(int(entries.size()));
    for (int i = 0; i < int(entries.size()); i++)
    {
        auto &e = entries[size_t(i)];

        auto input = new QPushButton(inputText(e.input), table);
        input->setObjectName(QString("input_%1").arg(i));
        input->setAutoDefault(false);
        input->setToolTip(tr("What moves the strength: click to map a key or button, or the game pad's"));
        auto menu = new QMenu(input);
        menu->setToolTipsVisible(true);
        auto key = menu->addAction(tr("Map to a Key or Button…"), this, [this, i] { listenFor(i); });
        key->setObjectName("map_key");
        key->setToolTip(tr("Listens for the next key, or a joystick's button, as Settings > Shortcuts does"));
        key->setEnabled(bool(listen));
        auto pad = menu->addAction(tr("Map to the Game Pad…"), this, [this, i] { padFor(i); });
        pad->setObjectName("map_pad");
        pad->setToolTip(tr("A button of the game's own pad (P1 to P5, or any): what the game sees, whatever is mapped to it"));
        auto none = menu->addAction(tr("Unassign"), this, [this, i] {
            entries[size_t(i)].input = {};
            changed();
            showInput(i);
        });
        none->setObjectName("unassign");
        none->setToolTip(tr("No input: the entry does nothing until it has one"));
        none->setEnabled(e.input.assigned());
        input->setMenu(menu);
        table->setCellWidget(i, kInput, input);

        auto change = new QComboBox(table);
        change->setObjectName(QString("change_%1").arg(i));
        QStringList tips;
        for (auto c : kChanges)
        {
            change->addItem(changeLabel(c));
            tips << changeTip(c);
        }
        ui::itemTips(change, tips);
        change->setToolTip(tr("What a press does to the rule's strength"));
        change->setCurrentIndex(int(std::find(std::begin(kChanges), std::end(kChanges), e.change) - std::begin(kChanges)));
        connect(change, &QComboBox::currentIndexChanged, this, [this, i](int index) {
            if (index >= 0 && index < int(std::size(kChanges)))
            {
                entries[size_t(i)].change = kChanges[index];
                changed();
            }
        });
        table->setCellWidget(i, kChange, change);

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

        auto bin = ui::rowBin(tr("Removes this input from the map"), table);
        bin->setObjectName(QString("remove_input_%1").arg(i));
        connect(
            bin, &QPushButton::clicked, this,
            [this, i] {
                if (i >= int(entries.size()))
                    return;
                if (listening == i && stopListening)
                    stopListening();
                listening = -1;
                entries.erase(entries.begin() + i);
                changed();
                rebuild();
            },
            Qt::QueuedConnection);
        table->setCellWidget(i, kRemove, bin);
    }
    table->resizeRowsToContents();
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
    for (int p = 1; p <= 5; p++)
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
