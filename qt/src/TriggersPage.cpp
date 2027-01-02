#include "TriggersPage.hpp"

#include "RuleEditor.hpp"
#include "UiKit.hpp"
#include "corrupt/memory_trigger.h"
#include "corrupt/rule_text.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpressionValidator>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyle>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
constexpr int kLookEvery = 100; // ms: a short jump lasts half a second

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

QString number(uint32_t n)
{
    return QLocale().toString(qulonglong(n));
}

QPushButton *button(const char *icon, const QString &text, const QString &tip, const char *object, QWidget *parent)
{
    auto b = new QPushButton(ui::icon(icon), text, parent);
    b->setObjectName(object);
    b->setAutoDefault(false);
    b->setToolTip(tip);
    return b;
}

// "wram 0x00072 bit 3", or "Lives" for a named area.
QString place_text(const MemoryTrigger &t)
{
    QString at = t.region.empty() ? QString("%1 %2").arg(target_name(t.where.target), qs(hex_address(t.where.first, t.where.target)))
                                  : qs(t.region);
    return t.bit >= 0 ? QObject::tr("%1 bit %2").arg(at).arg(t.bit) : at;
}

QString place_tip(const MemoryTrigger &t)
{
    QString at = QObject::tr("%1, address %2").arg(targetLabel(t.where.target), qs(hex_address(t.where.first, t.where.target)));
    if (t.where.target == Target::WRAM)
        at += QObject::tr(" ($%1 as the game addresses it)").arg(QString::number(0x7E0000 + t.where.first, 16).toUpper());
    if (t.bit >= 0)
        at += QObject::tr(", the bit worth %1 in the byte").arg(1 << t.bit);
    else if (t.where.length() == 2)
        at += QObject::tr(", two bytes, low byte first");
    if (!t.region.empty())
        at = QObject::tr("The named area “%1”: %2").arg(qs(t.region), at);
    return at;
}

// Whether a flag's trigger is the one that is true while the bit is 1.
bool true_when_on(const MemoryTrigger &t)
{
    return t.test == TriggerTest::Is ? t.value == 1 : t.test == TriggerTest::Above;
}

QString while_text(const MemoryTrigger &t)
{
    if (t.bit >= 0)
        return true_when_on(t) ? QObject::tr("the bit is on") : QObject::tr("the bit is off");
    switch (t.test)
    {
    case TriggerTest::Is: return QObject::tr("it is %1").arg(number(t.value));
    case TriggerTest::Above: return QObject::tr("it is above %1").arg(number(t.value));
    case TriggerTest::Below: return QObject::tr("it is below %1").arg(number(t.value));
    case TriggerTest::AnyOf: return QObject::tr("it is one of %1").arg(qs(values_text(t.values)));
    }
    return {};
}

QString now_text(const TriggerLook &l)
{
    if (!l.reads)
        return QObject::tr("not in this game");
    return (l.on ? QObject::tr("true · %1") : QObject::tr("false · %1")).arg(number(*l.reads));
}

// The mark: filled in the ok colour while true, an empty ring while not. The words beside it
// say the same.
QPixmap ring(bool on, const QColor &colour, int size, double dpr)
{
    QPixmap pix(QSize(size, size) * dpr);
    pix.setDevicePixelRatio(dpr);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(colour, 1.5));
    p.setBrush(on ? QBrush(colour) : QBrush(Qt::NoBrush));
    double inset = size * 0.2;
    p.drawEllipse(QRectF(inset, inset, size - 2 * inset, size - 2 * inset));
    p.end();
    return pix;
}

QIcon mark(bool on, const QPalette &palette, int size, double dpr)
{
    QIcon icon(ring(on, ui::toneColor(on ? ui::Tone::Ok : ui::Tone::Secondary, palette), size, dpr));
    icon.addPixmap(ring(on, palette.color(QPalette::HighlightedText), size, dpr), QIcon::Selected); // on the highlight
    return icon;
}

bool same(const TriggerLook &a, const TriggerLook &b)
{
    return a.name == b.name && a.trigger.region == b.trigger.region && a.trigger.where.target == b.trigger.where.target &&
           a.trigger.where.first == b.trigger.where.first && a.trigger.where.last == b.trigger.where.last &&
           a.trigger.bit == b.trigger.bit && a.trigger.test == b.trigger.test && a.trigger.value == b.trigger.value;
}
} // namespace

TriggersPage::TriggersPage(CorruptionControl &control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("triggers_page");
    mark_size = style()->pixelMetric(QStyle::PM_SmallIconSize, nullptr, this);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(ui::heading(tr("Triggers"), this));
    auto intro = new QLabel(tr("A trigger is a name for something the game's memory says: <i>Airborne</i> (this bit is on), "
                               "<i>Nearly dead</i> (this number is below 2). A rule can wait for one (<b>Only while</b>, "
                               "in its <b>Map</b>), and the same map can use one like a button. They belong to the "
                               "game: every recipe can use them."),
                            this);
    intro->setObjectName("triggers_intro");
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);

    auto top = new QHBoxLayout;
    add_button = button("plus", tr("Trigger"),
                        tr("Make a trigger from an address you know, such as one from a RAM map ($7E0072). For a "
                           "place you don't know yet, search on the Find page and use Make a Trigger… there."),
                        "add_trigger", this);
    top->addWidget(add_button);
    top->addStretch(1);
    layout->addLayout(top);

    table = new QTableWidget(0, kColumns, this);
    table->setObjectName("triggers");
    table->setHorizontalHeaderLabels({ tr("Name"), tr("Reads"), tr("True while"), tr("Now"), QString() });
    table->horizontalHeaderItem(kName)->setToolTip(tr("What the trigger is called where it is picked"));
    table->horizontalHeaderItem(kReads)->setToolTip(tr("The place in the game's memory it reads"));
    table->horizontalHeaderItem(kWhile)->setToolTip(tr("What that place must hold for the trigger to be true"));
    table->horizontalHeaderItem(kNow)->setToolTip(tr("Whether it is true right now, and what the place holds. Play and "
                                                     "watch it: that is how you see it's the right place."));
    table->horizontalHeaderItem(kRemove)->setToolTip(tr("Delete a trigger"));
    table->verticalHeader()->setVisible(false);
    auto header = table->horizontalHeader();
    header->setHighlightSections(false);
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setSectionResizeMode(kName, QHeaderView::Stretch);
    header->setSectionResizeMode(kNow, QHeaderView::Fixed);
    header->setSectionResizeMode(kRemove, QHeaderView::Fixed);
    header->setMinimumSectionSize(ui::rowBinWidth(table));
    table->setColumnWidth(kRemove, ui::rowBinWidth(table));
    // Wide enough for the widest it says, so the column doesn't jump as values change.
    table->setColumnWidth(kNow, std::max(table->fontMetrics().horizontalAdvance(tr("false · %1").arg(number(65535))),
                                         table->fontMetrics().horizontalAdvance(tr("not in this game"))) +
                                    mark_size + 28);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(tr("The game's triggers"));
    table->setToolTip(tr("The game's triggers. Double-click one to change it."));
    table->setMinimumHeight(8 * table->fontMetrics().height() * 3 / 2);
    layout->addWidget(table, 1);

    empty_label = new QLabel(this);
    empty_label->setObjectName("triggers_empty");
    empty_label->setWordWrap(true);
    ui::setTone(empty_label, ui::Tone::Secondary);
    layout->addWidget(empty_label);

    actions_row = new QWidget(this);
    auto row = new QHBoxLayout(actions_row);
    row->setContentsMargins(0, 0, 0, 0);
    edit_button = button("pencil", tr("Edit…"),
                         tr("Change the selected trigger: its name, the place it reads, or when it is true. The "
                            "recipes that use it follow a new name."),
                         "edit_trigger", actions_row);
    memory_button = button("grid-dots", tr("Show in Memory"), tr("Open the Memory page with the place it reads selected"),
                           "show_trigger", actions_row);
    row->addWidget(edit_button);
    row->addWidget(memory_button);
    row->addStretch(1);
    layout->addWidget(actions_row);

    message = new ui::StatusLine(this);
    message->setObjectName("triggers_message");
    message->hide();
    layout->addWidget(message);
    layout->addStretch(0);

    ask = [this](const std::string &was, const MemoryTrigger &start) -> std::optional<Asked> {
        TriggerDialog dialog(this->control, was, start, this);
        return dialog.exec() == QDialog::Accepted ? std::optional<Asked>(dialog.asked()) : std::nullopt;
    };
    confirm = [this](const QString &title, const QString &question) {
        return QMessageBox::question(this, title, question) == QMessageBox::Yes;
    };
    connect(add_button, &QPushButton::clicked, this, [this] { edit({}); });
    auto change = [this] {
        if (auto t = selected())
            edit(t->name);
    };
    connect(edit_button, &QPushButton::clicked, this, change);
    connect(table, &QTableWidget::cellDoubleClicked, this, change);
    connect(memory_button, &QPushButton::clicked, this, [this] {
        if (auto t = selected(); t && onShowInMemory)
            onShowInMemory(t->trigger.where.target, t->trigger.where.first, t->trigger.where.last);
    });
    connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { enable(); });

    timer = new QTimer(this);
    timer->setInterval(kLookEvery);
    connect(timer, &QTimer::timeout, this, &TriggersPage::look);
    refresh(control.status());
}

void TriggersPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    ticks = 0; // Find may have made one since
    timer->start();
}

void TriggersPage::hideEvent(QHideEvent *event)
{
    timer->stop();
    QWidget::hideEvent(event);
}

void TriggersPage::refresh(const PanelStatus &status)
{
    last = status;
    std::string game = status.game_loaded ? status.game.sha256 : std::string();
    // Another game, or every five seconds: someone sharing the library may have made one.
    if (game != shown_game || ticks++ % 10 == 0)
    {
        shown_game = game;
        control.triggers();
    }
    look();
}

void TriggersPage::look()
{
    fill(last.game_loaded ? control.lookAtTriggers() : std::vector<TriggerLook>{});
}

const TriggerLook *TriggersPage::selected() const
{
    auto rows = table->selectionModel()->selectedRows();
    if (rows.isEmpty() || size_t(rows.front().row()) >= shown.size())
        return nullptr;
    return &shown[size_t(rows.front().row())];
}

void TriggersPage::select(const std::string &name)
{
    for (size_t i = 0; i < shown.size(); i++)
        if (shown[i].name == name)
            table->selectRow(int(i));
}

void TriggersPage::fill(std::vector<TriggerLook> looks)
{
    bool same_list = shown.size() == looks.size() && table->rowCount() == int(looks.size());
    for (size_t i = 0; same_list && i < looks.size(); i++)
        same_list = same(shown[i], looks[i]);
    std::string current = selected() ? selected()->name : std::string();
    auto was = std::move(shown);
    shown = std::move(looks);
    if (!same_list)
    {
        table->setRowCount(int(shown.size()));
        for (int i = 0; i < int(shown.size()); i++)
        {
            auto &l = shown[size_t(i)];
            auto cell = [&](int column, const QString &text, const QString &tip) {
                auto item = new QTableWidgetItem(text);
                item->setToolTip(tip);
                table->setItem(i, column, item);
            };
            cell(kName, qs(l.name), tr("“%1”, as Only while and Map to a Trigger list it").arg(qs(l.name)));
            cell(kReads, place_text(l.trigger), place_tip(l.trigger));
            cell(kWhile, while_text(l.trigger), tr("True in every frame where %1").arg(while_text(l.trigger)));
            cell(kNow, {}, {});
            auto bin = ui::rowBin(tr("Delete “%1” from the game's triggers (asks first)").arg(qs(l.name)), table);
            bin->setObjectName(QString("delete_trigger_%1").arg(i));
            connect(bin, &QPushButton::clicked, this, [this, name = l.name] { remove(name); }, Qt::QueuedConnection);
            table->setCellWidget(i, kRemove, bin);
        }
        for (int column : { kReads, kWhile })
        {
            table->resizeColumnToContents(column);
            table->setColumnWidth(column, table->columnWidth(column) + 16); // some air
        }
        table->clearSelection();
        select(current);
        if (!selected() && !shown.empty())
            table->selectRow(0);
    }
    bool same_look = palette().color(QPalette::Window).rgb() == marks_on; // light or dark
    marks_on = palette().color(QPalette::Window).rgb();
    for (int i = 0; i < int(shown.size()); i++)
    {
        auto &l = shown[size_t(i)];
        if (same_list && same_look && was[size_t(i)].reads == l.reads && was[size_t(i)].on == l.on)
            continue;
        auto item = table->item(i, kNow);
        item->setText(now_text(l));
        item->setIcon(l.reads ? mark(l.on, palette(), mark_size, devicePixelRatioF())
                              : QIcon());
        item->setToolTip(!l.reads ? tr("This game's memory has no such place, so the trigger is never true")
                         : l.on   ? tr("True right now: the place holds %1").arg(number(*l.reads))
                                  : tr("Not true right now: the place holds %1").arg(number(*l.reads)));
    }
    enable();
}

void TriggersPage::enable()
{
    bool library = !control.libraryRoot().empty();
    bool usable = last.game_loaded && library;
    add_button->setEnabled(usable);
    table->setVisible(!shown.empty());
    actions_row->setVisible(!shown.empty());
    empty_label->setVisible(shown.empty());
    empty_label->setText(!last.game_loaded ? tr("Load a game first.")
                         : !library ? tr("Triggers are kept in the library: choose its folder on the Sharing page first.")
                                    : tr("This game has no triggers yet. Press + Trigger if you know the address, or find "
                                         "the place on the Find page and use Make a Trigger… there."));
    bool picked = selected() != nullptr;
    edit_button->setEnabled(picked);
    memory_button->setEnabled(picked && selected()->reads.has_value());
}

void TriggersPage::say(const std::string &error, const QString &done)
{
    if (error.empty() && done.isEmpty())
        return message->hide();
    message->setMessage(error.empty() ? done : qs(error), error.empty() ? ui::Tone::Normal : ui::Tone::Error);
    message->show();
}

void TriggersPage::edit(std::string was)
{
    MemoryTrigger start;
    start.where = { Target::WRAM, 0, 0 };
    start.bit = 0;
    for (auto &l : shown)
        if (l.name == was)
            start = l.trigger;
    auto asked = ask(was, start); // the list may be filled again meanwhile
    if (!asked)
        return;
    auto name = QString::fromStdString(asked->name);
    say(control.saveTrigger(was, asked->name, asked->trigger),
        was.empty() ? tr("Made the trigger “%1”. Map beside a rule in the panel has it: under Only while, or as an input.").arg(name)
        : asked->name == was ? tr("Changed “%1”.").arg(name)
                             : tr("“%1” is now “%2”, in the recipes that use it too.").arg(qs(was), name));
    look();
    select(asked->name);
}

void TriggersPage::remove(std::string name)
{
    auto users = control.triggerUsers(name);
    QString question = tr("Delete the trigger “%1”? It goes for everyone sharing the library.").arg(qs(name));
    if (!users.empty())
    {
        QStringList names;
        for (size_t i = 0; i < users.size() && i < 5; i++)
            names << QString("“%1”").arg(qs(users[i]));
        QString list = names.join(", ");
        if (users.size() > 5)
            list = tr("%1 and %2 more").arg(list).arg(users.size() - 5);
        question += "\n\n" + (users.size() == 1 ? tr("The recipe %1 uses it. What waits for it there does nothing until "
                                                     "this game has a trigger of that name again.")
                                                : tr("The recipes %1 use it. What waits for it there does nothing until "
                                                     "this game has a trigger of that name again."))
                                 .arg(list);
    }
    if (!confirm(tr("Delete Trigger"), question))
        return;
    say(control.deleteTrigger(name), tr("Deleted “%1”.").arg(qs(name)));
    look();
}

// ---------------------------------------------------------------- the window

TriggerDialog::TriggerDialog(CorruptionControl &control, const std::string &was, const MemoryTrigger &start, QWidget *parent)
    : QDialog(parent), control(control), was(was), taken(control.triggers()), regions(control.regions())
{
    setObjectName("trigger_dialog");
    setMinimumWidth(60 * fontMetrics().averageCharWidth());
    setWindowTitle(was.empty() ? tr("New Trigger") : tr("Edit Trigger"));
    auto layout = new QVBoxLayout(this);
    form = ui::form();

    name = new QLineEdit(qs(was), this);
    name->setObjectName("trigger_name");
    name->setPlaceholderText(tr("Airborne"));
    name->setToolTip(tr("What the trigger is called where it is picked: letters, digits, spaces, _ and -, starting with "
                        "a letter. The recipes that use it follow a new name."));
    form->addRow(tr("Name"), name);

    memory = new QComboBox(this);
    memory->setObjectName("trigger_memory");
    memory->setToolTip(tr("Which of the game's memories it reads. Lives, energy and flags like in the air are in work RAM."));
    auto sizes = control.status().sizes;
    for (auto t : kAllTargets)
    {
        bool ours = t == Target::PICTURE || t == Target::SOUND; // our settings, not something the game says
        if (t != start.where.target && (ours || !sizes[size_t(t)]))
            continue;
        memory->addItem(targetLabel(t), int(t));
        memory->setItemData(memory->count() - 1, tr("Read a place in %1").arg(targetLabel(t)), Qt::ToolTipRole);
    }
    memory->setCurrentIndex(std::max(0, memory->findData(int(start.where.target))));
    form->addRow(tr("Memory"), memory);

    place = new QComboBox(this);
    place->setObjectName("trigger_place");
    place->setToolTip(tr("An address you type, or one of the game's named areas of one or two bytes. A trigger on a named "
                         "area follows it if the area is moved."));
    form->addRow(tr("Place"), place);

    address = new QLineEdit(this);
    address->setObjectName("trigger_address");
    address->setPlaceholderText("$7E0072");
    address->setValidator(new QRegularExpressionValidator(QRegularExpression(R"(\s*\$?[0-9A-Fa-fxX:]{0,10}\s*)"), address));
    address->setToolTip(tr("Where in that memory: 0x00072 counted from its start, or for work RAM the way RAM maps write "
                           "it, $7E0072 or 7E:0072. A number without $ or 0x is decimal."));
    address->setText(qs(hex_address(start.where.first, start.where.target)));
    if (was.empty())
        address->clear();
    form->addRow(tr("Address"), address);

    kind_combo = new QComboBox(this);
    kind_combo->setObjectName("trigger_kind");
    kind_combo->addItem(tr("A flag: one bit, on or off"));
    kind_combo->addItem(tr("A small number: 0 to 255 (one byte)"));
    kind_combo->addItem(tr("A big number: 0 to 65,535 (two bytes)"));
    ui::itemTips(kind_combo, { tr("One of the byte's eight bits: a yes or no the game keeps, like in the air"),
                               tr("The whole byte: lives, energy, which room"),
                               tr("The byte and the one after it, low byte first: money, a score, a position") });
    kind_combo->setToolTip(tr("What the game keeps at that place"));
    kind_combo->setCurrentIndex(start.bit >= 0 ? kFlag : start.where.length() == 2 ? kBig : kSmall);
    form->addRow(tr("It holds"), kind_combo);

    bit = new QComboBox(this);
    bit->setObjectName("trigger_bit");
    QStringList bit_tips;
    for (int b = 0; b < 8; b++)
    {
        bit->addItem(b == 0   ? tr("bit 0 (the last one, worth 1)")
                     : b == 7 ? tr("bit 7 (the first one, worth 128)")
                              : tr("bit %1 (worth %2)").arg(b).arg(1 << b));
        bit_tips << tr("The bit worth %1, 0x%2 in hex: number %3 from the right when the byte is written in ones and zeros")
                        .arg(1 << b)
                        .arg(1 << b, 2, 16, QLatin1Char('0'))
                        .arg(b + 1);
    }
    ui::itemTips(bit, bit_tips);
    bit->setToolTip(tr("Which of the byte's eight bits. RAM maps count them from the right, starting at 0."));
    bit->setCurrentIndex(std::max(0, start.bit));
    form->addRow(tr("Bit"), bit);

    flag = new QComboBox(this);
    flag->setObjectName("trigger_flag");
    flag->addItem(tr("the bit is on (1)"));
    flag->addItem(tr("the bit is off (0)"));
    ui::itemTips(flag, { tr("True in every frame the bit is 1"), tr("True in every frame the bit is 0") });
    flag->setToolTip(tr("Which way round the flag counts as true"));
    flag->setCurrentIndex(start.bit >= 0 && !true_when_on(start) ? 1 : 0);
    form->addRow(tr("True while"), flag);

    number_row = new QWidget(this);
    auto row = new QHBoxLayout(number_row);
    row->setContentsMargins(0, 0, 0, 0);
    test = new QComboBox(number_row);
    test->setObjectName("trigger_test");
    test->addItem(tr("the number is"), int(TriggerTest::Is));
    test->addItem(tr("the number is above"), int(TriggerTest::Above));
    test->addItem(tr("the number is below"), int(TriggerTest::Below));
    test->addItem(tr("the number is one of"), int(TriggerTest::AnyOf));
    ui::itemTips(test, { tr("True in every frame it holds exactly this"), tr("True in every frame it holds more than this"),
                         tr("True in every frame it holds less than this"),
                         tr("True in every frame it holds any of several values: a state that has more than one number") });
    test->setToolTip(tr("How the number is compared with the value beside it"));
    test->setAccessibleName(tr("How the number is compared"));
    test->setCurrentIndex(start.bit >= 0 ? 0 : test->findData(int(start.test)));
    value = new QSpinBox(number_row);
    value->setObjectName("trigger_value");
    value->setRange(0, 65535);
    value->setValue(int(start.value));
    value->setToolTip(tr("The value it is compared with"));
    value->setAccessibleName(tr("The value it is compared with"));
    values = new QLineEdit(qs(values_text(start.values)), number_row);
    values->setObjectName("trigger_values");
    values->setPlaceholderText("$0B, $0F-$13");
    values->setValidator(new QRegularExpressionValidator(QRegularExpression(R"([0-9A-Fa-fxX#$,\s-]*)"), values));
    values->setToolTip(tr("The values that count, with commas between them; a dash is a range, both ends included: "
                          "$0B, $0F-$13. $ or 0x is hex, as RAM maps write it; a plain number is decimal."));
    values->setAccessibleName(tr("The values that count"));
    row->addWidget(test, 1);
    row->addWidget(value);
    row->addWidget(values, 1);
    form->addRow(tr("True while"), number_row);
    layout->addLayout(form);

    now = new ui::StatusLine(this);
    now->setObjectName("trigger_now");
    layout->addWidget(now);

    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok = buttons->button(QDialogButtonBox::Ok);
    ok->setObjectName("trigger_ok");
    ok->setText(was.empty() ? tr("Make Trigger") : tr("Save"));
    ok->setToolTip(tr("Keep it for this game, for every recipe and everyone in the library"));
    buttons->button(QDialogButtonBox::Cancel)->setToolTip(tr("Close without changing anything"));
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
        if (wrong().isEmpty()) // Return in a field gets here too
            accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    fillAreas(start.region);
    connect(memory, &QComboBox::currentIndexChanged, this, [this] {
        fillAreas({});
        areaPicked();
    });
    connect(place, &QComboBox::currentIndexChanged, this, [this] { areaPicked(); });
    connect(kind_combo, &QComboBox::currentIndexChanged, this, [this] { showKind(); });
    // $7E0072 becomes the 0x00072 the rest of the app shows, so it's clear how it was read.
    connect(address, &QLineEdit::editingFinished, this, [this] {
        if (auto at = typed_address(address->text().toStdString(), target()))
            address->setText(qs(hex_address(*at, target())));
    });
    connect(values, &QLineEdit::editingFinished, this, [this] {
        if (auto list = typed_values(values->text().toStdString()))
            values->setText(qs(values_text(*list)));
    });
    for (auto field : { name, address, values })
        connect(field, &QLineEdit::textChanged, this, [this] { look(); });
    for (auto combo : { bit, flag })
        connect(combo, &QComboBox::currentIndexChanged, this, [this] { look(); });
    connect(test, &QComboBox::currentIndexChanged, this, [this] { showKind(); });
    connect(value, &QSpinBox::valueChanged, this, [this] { look(); });
    areaPicked();
    auto timer = new QTimer(this);
    timer->setInterval(kLookEvery);
    connect(timer, &QTimer::timeout, this, &TriggerDialog::look);
    timer->start();
    name->setFocus();
}

Target TriggerDialog::target() const
{
    return Target(memory->currentData().toInt());
}

const Region *TriggerDialog::area() const
{
    auto it = regions.find(place->currentData().toString().toStdString());
    return it == regions.end() ? nullptr : &it->second;
}

int TriggerDialog::kind() const
{
    return kind_combo->currentIndex();
}

void TriggerDialog::fillAreas(const std::string &chosen)
{
    QSignalBlocker quiet(place);
    place->clear();
    place->addItem(tr("The address below"), QString());
    place->setItemData(0, tr("Type the address yourself"), Qt::ToolTipRole);
    for (auto &[area_name, r] : regions)
    {
        if (r.target != target() || r.rect || r.shape || r.length() > 2)
            continue;
        place->addItem(qs(area_name), qs(area_name));
        place->setItemData(place->count() - 1, tr("The named area at %1").arg(qs(hex_address(r.first, r.target))), Qt::ToolTipRole);
    }
    place->setCurrentIndex(chosen.empty() ? 0 : std::max(0, place->findData(qs(chosen))));
    form->setRowVisible(place, place->count() > 1);
}

void TriggerDialog::areaPicked()
{
    auto r = area();
    address->setEnabled(!r);
    int only = r ? single_bit(r->bits) : -1; // a named flag is that bit
    if (r)
    {
        address->setText(qs(hex_address(r->first, r->target)));
        if (only >= 0)
        {
            kind_combo->setCurrentIndex(kFlag);
            bit->setCurrentIndex(only);
        }
        else if (kind() != kFlag)
            kind_combo->setCurrentIndex(r->length() == 2 ? kBig : kSmall);
    }
    bit->setEnabled(only < 0);
    // What an area of that length can hold.
    auto items = static_cast<QStandardItemModel *>(kind_combo->model());
    items->item(kFlag)->setEnabled(true);
    items->item(kSmall)->setEnabled(!r || (only < 0 && r->length() == 1));
    items->item(kBig)->setEnabled(!r || (only < 0 && r->length() == 2));
    showKind();
}

void TriggerDialog::showKind()
{
    bool is_flag = kind() == kFlag;
    form->setRowVisible(bit, is_flag);
    form->setRowVisible(flag, is_flag);
    form->setRowVisible(number_row, !is_flag);
    bool list = TriggerTest(test->currentData().toInt()) == TriggerTest::AnyOf;
    value->setVisible(!list);
    values->setVisible(list);
    if (!is_flag)
        value->setMaximum(kind() == kBig ? 65535 : 255);
    look();
}

QString TriggerDialog::wrong() const
{
    // The name last: the place is worth checking before there is one.
    auto t = asked();
    if (!area())
    {
        if (address->text().trimmed().isEmpty())
            return tr("Type the address, such as $7E0072.");
        if (!typed_address(address->text().toStdString(), target()))
            return tr("That isn't an address in %1.").arg(targetLabel(target()));
    }
    if (t.trigger.test == TriggerTest::AnyOf && t.trigger.values.empty())
        return tr("List the values that count, such as $0B, $0F-$13.");
    SizedMemory sizes;
    sizes.sizes = control.status().sizes;
    if (auto err = validate_memory_trigger(t.trigger, sizes))
        return qs(*err);
    if (t.name.empty())
        return tr("Give it a name.");
    if (validate_region_name(t.name))
        return tr("A name is up to 40 letters, digits, spaces, _ and -, and starts with a letter.");
    if (t.name != was && taken.count(t.name))
        return tr("There is already a trigger named “%1”.").arg(qs(t.name));
    return {};
}

TriggersPage::Asked TriggerDialog::asked() const
{
    TriggersPage::Asked out;
    out.name = name->text().trimmed().toStdString();
    auto &t = out.trigger;
    if (auto r = area())
    {
        t.where = { r->target, r->first, r->last };
        t.region = place->currentData().toString().toStdString();
    }
    else
    {
        auto at = typed_address(address->text().toStdString(), target()).value_or(0);
        t.where = { target(), at, at + (kind() == kBig ? 1 : 0) };
    }
    if (kind() == kFlag)
    {
        t.bit = bit->currentIndex();
        t.test = TriggerTest::Is;
        t.value = flag->currentIndex() == 0 ? 1 : 0;
    }
    else
    {
        t.bit = -1;
        t.test = TriggerTest(test->currentData().toInt());
        if (t.test == TriggerTest::AnyOf)
            t.values = typed_values(values->text().toStdString()).value_or(ValueList{});
        else
            t.value = uint32_t(value->value());
    }
    return out;
}

void TriggerDialog::look()
{
    auto problem = wrong();
    ok->setEnabled(problem.isEmpty());
    bool placed = area() || typed_address(address->text().toStdString(), target());
    auto t = asked().trigger;
    auto reads = placed ? control.triggerReads(t) : std::nullopt;
    QString text;
    if (reads)
    {
        bool on = test_holds(t, *reads);
        text = (t.bit >= 0 ? (*reads ? tr("Right now the bit is on") : tr("Right now the bit is off"))
                           : t.test == TriggerTest::AnyOf ? tr("Right now it holds %1").arg(qs(values_text({ { *reads, *reads } })))
                                                              : tr("Right now it holds %1").arg(number(*reads))) +
               (on ? tr(", so the trigger is true.") : tr(", so the trigger is not true."));
    }
    if (!problem.isEmpty())
        text += (text.isEmpty() ? "" : " ") + problem;
    if (now->text() != text)
        now->setMessage(text);
}
