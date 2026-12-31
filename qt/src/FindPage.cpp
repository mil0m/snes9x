#include "FindPage.hpp"

#include "UiKit.hpp"
#include "corrupt/chips.h"
#include "corrupt/memory.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

QString number(qulonglong n)
{
    return QLocale().toString(n);
}

QPushButton *button(const char *icon, const QString &text, const QString &tip, const char *object, QWidget *parent)
{
    auto b = new QPushButton(text, parent);
    if (icon)
        b->setIcon(ui::icon(icon));
    b->setObjectName(object);
    b->setAutoDefault(false);
    b->setToolTip(tip);
    return b;
}

QLabel *quiet(const QString &text, QWidget *parent)
{
    auto label = new QLabel(text, parent);
    label->setWordWrap(true);
    ui::setTone(label, ui::Tone::Secondary);
    return label;
}

// A value as the list shows it, and in hex on hover.
QString hex_value(uint32_t v, int width)
{
    if (width == ValueSearch::kBit)
        return v ? QObject::tr("The bit is 1") : QObject::tr("The bit is 0");
    return QStringLiteral("0x%1").arg(v, width * 2, 16, QLatin1Char('0')).toUpper().replace("0X", "0x");
}

// "0x00072" or "0x00072 bit 3": a place as the list and the messages name it.
QString place_text(const ValueHit &h)
{
    QString at = qs(hex_address(h.offset, Target::WRAM));
    return h.bit >= 0 ? QObject::tr("%1 bit %2").arg(at).arg(h.bit) : at;
}

// Make a Trigger…: the name and the condition, starting from what the place holds now.
std::optional<FindPage::TriggerAsked> trigger_dialog(QWidget *parent, const ValueHit &place, int width)
{
    QDialog dialog(parent);
    dialog.setObjectName("find_trigger_dialog");
    dialog.setWindowTitle(QObject::tr("Make a Trigger"));
    auto layout = new QVBoxLayout(&dialog);
    bool bit = width == ValueSearch::kBit;
    auto intro = quiet(bit ? QObject::tr("A trigger is a name for something the game's memory says: this flag is on. A "
                                         "rule's When can then wait for it (Only while), so the rule only fires while "
                                         "it is true.")
                           : QObject::tr("A trigger is a name for something the game's memory says: this number is 0, "
                                         "is above 5. A rule's When can then wait for it (Only while), so the rule "
                                         "only fires while it is true."),
                       &dialog);
    layout->addWidget(intro);
    auto form = ui::form();
    auto name = new QLineEdit(&dialog);
    name->setObjectName("trigger_name");
    name->setPlaceholderText(bit ? QObject::tr("Airborne") : QObject::tr("Nearly dead"));
    name->setToolTip(QObject::tr("What the trigger is called where it is picked: letters, digits, spaces, _ and -, "
                                 "starting with a letter"));
    form->addRow(QObject::tr("Name"), name);
    auto place_label = new QLabel(place_text(place), &dialog);
    place_label->setToolTip(QObject::tr("The place in work RAM the trigger reads"));
    form->addRow(QObject::tr("It reads"), place_label);
    auto test = new QComboBox(&dialog);
    test->setObjectName("trigger_test");
    auto value = new QSpinBox(&dialog);
    value->setObjectName("trigger_value");
    if (bit)
    {
        test->addItem(QObject::tr("the bit is on (1)"), 1);
        test->addItem(QObject::tr("the bit is off (0)"), 0);
        ui::itemTips(test, { QObject::tr("True in every frame the bit is 1"), QObject::tr("True in every frame the bit is 0") });
        test->setCurrentIndex(place.now ? 0 : 1);
        test->setToolTip(QObject::tr("Which way round the flag counts as true. It starts as the bit is now."));
        value->hide();
        form->addRow(QObject::tr("True while"), test);
    }
    else
    {
        test->addItem(QObject::tr("the number is"), int(TriggerTest::Is));
        test->addItem(QObject::tr("the number is above"), int(TriggerTest::Above));
        test->addItem(QObject::tr("the number is below"), int(TriggerTest::Below));
        ui::itemTips(test, { QObject::tr("True in every frame it holds exactly this"),
                             QObject::tr("True in every frame it holds more than this"),
                             QObject::tr("True in every frame it holds less than this") });
        test->setToolTip(QObject::tr("How the number is compared with the value beside it"));
        value->setRange(0, width == 2 ? 65535 : 255);
        value->setValue(int(place.now));
        value->setToolTip(QObject::tr("The value it is compared with. It starts as what the place holds now."));
        value->setAccessibleName(QObject::tr("The value it is compared with"));
        auto row = new QHBoxLayout;
        row->addWidget(test, 1);
        row->addWidget(value);
        form->addRow(QObject::tr("True while"), row);
    }
    layout->addLayout(form);
    auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QObject::tr("Make Trigger"));
    buttons->button(QDialogButtonBox::Ok)->setToolTip(QObject::tr("Keep it for this game, for every recipe and everyone in the library"));
    buttons->button(QDialogButtonBox::Cancel)->setToolTip(QObject::tr("Close without making a trigger"));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    QObject::connect(name, &QLineEdit::textChanged, &dialog,
                     [=](const QString &t) { buttons->button(QDialogButtonBox::Ok)->setEnabled(!t.trimmed().isEmpty()); });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return std::nullopt;
    FindPage::TriggerAsked asked;
    asked.name = name->text().trimmed();
    if (bit)
        asked.value = uint32_t(test->currentData().toInt());
    else
    {
        asked.test = TriggerTest(test->currentData().toInt());
        asked.value = uint32_t(value->value());
    }
    return asked;
}
} // namespace

FindPage::FindPage(CorruptionControl &control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("find_page");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(ui::heading(tr("Find a value"), this));
    auto intro = quiet(tr("Find where the game keeps a number: lives, energy, money, a position. Press <b>Start</b>, "
                          "play until the number has changed (or make sure it hasn't), then say what it did. Every "
                          "answer throws out the places in work RAM that don't fit, until a few are left. A yes or "
                          "no the game keeps (in the air, has the key) is found the same way, as a flag."),
                       this);
    intro->setObjectName("find_intro");
    layout->addWidget(intro);

    auto start_row = new QHBoxLayout;
    auto size_label = new QLabel(tr("Look for"), this);
    size_combo = new QComboBox(this);
    size_combo->setObjectName("find_size");
    size_combo->addItem(tr("A small number: 0 to 255 (one byte)"), 1);
    size_combo->addItem(tr("A big number: 0 to 65,535 (two bytes)"), 2);
    size_combo->addItem(tr("A flag: on or off (one bit)"), ValueSearch::kBit);
    size_combo->setToolTip(tr("How big the number can get, or a flag that is only on or off. Used at the next Start."));
    size_combo->setAccessibleName(tr("What to look for"));
    ui::itemTips(size_combo, { tr("One byte: lives, energy, a count of keys. Try this first."),
                               tr("Two bytes, low byte first, at any address: money, a score, a position on a big "
                                  "map. Also finds a small number kept in two bytes."),
                               tr("One of a byte's eight bits: a yes or no the game keeps, like in the air, has the "
                                  "key, facing left. Every bit of work RAM is a place (over a million), so answer "
                                  "Stayed the Same often.") });
    size_label->setBuddy(size_combo);
    start_button = button("player-play", tr("Start"),
                          tr("Remember every byte of work RAM as it is now. Every place is in the search again."),
                          "find_start", this);
    start_row->addWidget(size_label);
    start_row->addWidget(size_combo);
    start_row->addWidget(start_button);
    start_row->addStretch(1);
    layout->addLayout(start_row);

    layout->addSpacing(ui::sectionGap(this) / 2);
    ask_label = new QLabel(tr("Since the last answer, the number:"), this);
    ask_label->setObjectName("find_question");
    layout->addWidget(ask_label);
    auto answer_row = new QHBoxLayout;
    same_button = button(nullptr, tr("Stayed the Same"),
                         tr("Keep the places that hold what they held at the last answer. Worth pressing often: "
                            "most of memory changes all the time."),
                         "find_same", this);
    changed_button = button(nullptr, tr("Changed"),
                            tr("Keep the places that hold something else than at the last answer. For a number you "
                               "can't see going up or down."),
                            "find_changed", this);
    up_button = button(nullptr, tr("Went Up"), tr("Keep the places that hold more than at the last answer."),
                       "find_up", this);
    down_button = button(nullptr, tr("Went Down"), tr("Keep the places that hold less than at the last answer."),
                         "find_down", this);
    for (auto b : { same_button, changed_button, up_button, down_button })
        answer_row->addWidget(b);
    answer_row->addStretch(1);
    layout->addLayout(answer_row);

    auto is_row = new QHBoxLayout;
    is_label = new QLabel(tr("Or the game shows it as"), this);
    number_spin = new QSpinBox(this);
    number_spin->setObjectName("find_number");
    number_spin->setRange(0, 255);
    number_spin->setToolTip(tr("The number as the game shows it now"));
    number_spin->setAccessibleName(tr("The number now"));
    is_label->setBuddy(number_spin);
    is_button = button(nullptr, tr("Is This Number"),
                       tr("Keep the places that hold exactly this number now. Works as the first answer too, without "
                          "Start. A game may count from 0 where it shows 1, or keep 3 lives as 2: if nothing is "
                          "left, undo and use Went Up and Went Down."),
                       "find_is", this);
    is_off_button = button(nullptr, tr("Is Off"),
                           tr("Keep the bits that are 0 now: for when you know the flag is off (standing on the "
                              "ground). Works as the first answer too, without Start."),
                           "find_is_off", this);
    undo_button = button("arrow-back-up", tr("Undo Last Answer"),
                         tr("Take the last answer back: the places it threw out are in the search again."),
                         "find_undo", this);
    is_row->addWidget(is_label);
    is_row->addWidget(number_spin);
    is_row->addWidget(is_button);
    is_row->addWidget(is_off_button);
    is_row->addStretch(1);
    is_row->addWidget(undo_button);
    layout->addLayout(is_row);

    auto steer_row = new QHBoxLayout;
    steer_label = new QLabel(tr("Or it is where you are, and"), this);
    across_button = button(nullptr, tr("Moves Left and Right"),
                           tr("Keep the places that go one way while Right is held and the other way while Left is, the "
                              "likeliest first. The app tries the buttons itself, unseen, in a blink, and puts everything "
                              "back. Be somewhere you can move. Works as the first answer too."),
                           "find_across", this);
    down_way_button = button(nullptr, tr("Moves Up and Down"),
                             tr("The same with Up and Down. For both, start over in between: a place is one or the other."),
                             "find_updown", this);
    steer_row->addWidget(steer_label);
    steer_row->addWidget(across_button);
    steer_row->addWidget(down_way_button);
    steer_row->addStretch(1);
    layout->addLayout(steer_row);

    count_line = new ui::StatusLine(this);
    count_line->setObjectName("find_count");
    layout->addWidget(count_line);

    table = new QTableWidget(0, kColumns, this);
    table->setObjectName("find_places");
    table->setHorizontalHeaderLabels({ tr("Place in work RAM"), tr("At the last answer"), tr("Now") });
    table->horizontalHeaderItem(kAddress)->setToolTip(tr("Where the value is, counted from the start of work RAM"));
    table->horizontalHeaderItem(kWas)->setToolTip(tr("What the place held when you last answered"));
    table->horizontalHeaderItem(kNow)->setToolTip(tr("What it holds now, as the game runs"));
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(table->fontMetrics().height() + 8); // many rows: compact
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->horizontalHeader()->setHighlightSections(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(tr("The places left"));
    table->setToolTip(tr("The places still in the search, with what they hold now. Double-click one to show it on "
                         "the Memory page."));
    table->setMinimumHeight(8 * table->fontMetrics().height() * 3 / 2);
    layout->addWidget(table, 1);

    auto place_row = new QHBoxLayout;
    auto set_label = new QLabel(tr("Set it to"), this);
    set_spin = new QSpinBox(this);
    set_spin->setObjectName("find_set_value");
    set_spin->setRange(0, 255);
    set_spin->setValue(9);
    set_spin->setToolTip(tr("The value Set Now writes to the selected place"));
    set_spin->setAccessibleName(tr("Value to set"));
    set_label->setBuddy(set_spin);
    set_button = button(nullptr, tr("Set Now"),
                        tr("Write this value to the selected place, once, to check it is the right one: the lives "
                           "on screen should jump. Nothing is kept in the recipe."),
                        "find_set", this);
    name_button = button("tag", tr("Name It…"),
                         tr("Keep the selected place as a named area of this game, for every recipe and everyone "
                            "in the library: rules can then aim at it by name."),
                         "find_name", this);
    follow_button = button("device-gamepad", tr("Follow It…"),
                           tr("Make a rule that ties something to the selected place: the picture leans as you run, the "
                              "music sinks with your energy, another character steps when you step. Opens the rule "
                              "with the picture's lean; pick anything else under Where."),
                           "find_follow", this);
    who_button = button("search", tr("Who Sets It?"),
                        tr("Watch the selected place while you play and see which lines of the game's code write it. Each can be "
                           "changed: a life that isn't lost, a jump twice as high."),
                        "find_who", this);
    trigger_button = button("bolt", tr("Make a Trigger…"),
                            tr("Keep a condition on the selected place as a memory trigger of this game (Airborne: "
                               "this bit is on). A rule's When can then wait for it with Only while, so the rule "
                               "only fires while it is true."),
                            "find_trigger", this);
    memory_button = button("grid-dots", tr("Show in Memory"),
                           tr("Open the Memory page with the selected place selected: put a rule on it there, or "
                              "paint it."),
                           "find_show", this);
    place_row->addWidget(set_label);
    place_row->addWidget(set_spin);
    place_row->addWidget(set_button);
    place_row->addStretch(1);
    layout->addLayout(place_row);
    place_row = new QHBoxLayout; // two rows: the window has to fit a small screen (#68)
    place_row->addStretch(1);
    place_row->addWidget(name_button);
    place_row->addWidget(follow_button);
    place_row->addWidget(who_button);
    place_row->addWidget(trigger_button);
    place_row->addWidget(memory_button);
    layout->addLayout(place_row);

    message = new ui::StatusLine(this);
    message->setObjectName("find_message");
    message->hide();
    layout->addWidget(message);

    askName = [this](const QString &title, const QString &label) -> std::optional<QString> {
        bool ok = false;
        QString name = QInputDialog::getText(this, title, label, QLineEdit::Normal, QString(), &ok);
        return ok ? std::optional<QString>(name) : std::nullopt;
    };

    askTrigger = [this](const ValueHit &place, int width) { return trigger_dialog(this, place, width); };

    connect(start_button, &QPushButton::clicked, this, [this] {
        say(this->control.findStart(width()));
        refresh(this->control.status());
    });
    connect(same_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Same); });
    connect(changed_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Changed); });
    connect(up_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Up); });
    connect(down_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Down); });
    connect(is_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Is); });
    connect(is_off_button, &QPushButton::clicked, this, [this] {
        say(this->control.findAnswer(ValueTest::Is, 0, width()));
        refresh(this->control.status());
    });
    for (auto [b, axis] : { std::pair{ across_button, SteerAxis::LeftRight }, std::pair{ down_way_button, SteerAxis::UpDown } })
        connect(b, &QPushButton::clicked, this, [this, axis = axis] {
            say(this->control.findSteered(axis, width()));
            refresh(this->control.status());
        });
    connect(who_button, &QPushButton::clicked, this, [this] {
        if (auto hit = selected(); hit && onWhoSets)
            onWhoSets(hit->offset, hit->offset + (this->control.findState(0).width == 2 ? 1 : 0));
    });
    connect(follow_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit || !makeRule)
            return;
        int wide = this->control.findState(0).width == 2 ? 2 : 1;
        Rule r;
        r.name = "follow";
        r.region = "Lean";
        r.range = chip_regions(Target::PICTURE).at("Lean");
        r.op = { .type = OpType::Follow, .min = -40, .max = 40, .width = wide, .amount = 1,
                 .from = AddressRange{ Target::WRAM, hit->offset, hit->offset + uint32_t(wide) - 1 } };
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        r.pick = Pick::Sticky;
        r.count = 1;
        makeRule(r);
    });
    connect(undo_button, &QPushButton::clicked, this, [this] {
        this->control.findUndo();
        say({});
        refresh(this->control.status());
    });
    connect(size_combo, &QComboBox::currentIndexChanged, this, [this] { refresh(this->control.status()); });
    connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (!filling)
            refresh(this->control.status());
    });
    auto show_in_memory = [this] {
        auto hit = selected();
        if (hit && onShowInMemory) // a bit: its byte
            onShowInMemory(hit->offset, hit->offset + (this->control.findState(0).width == 2 ? 1 : 0));
    };
    connect(memory_button, &QPushButton::clicked, this, show_in_memory);
    connect(table, &QTableWidget::cellDoubleClicked, this, show_in_memory);
    connect(set_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit)
            return;
        say(this->control.findSet(hit->offset, hit->bit, uint32_t(set_spin->value())),
            (hit->bit >= 0 ? tr("Set %1 to %2. If the game did what the flag says, this is the place.")
                           : tr("Set %1 to %2. If the number on screen followed, this is the place."))
                .arg(place_text(*hit))
                .arg(set_spin->value()));
        refresh(this->control.status());
    });
    connect(name_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit)
            return;
        auto name = askName(tr("Name This Place"),
                            (hit->bit >= 0 ? tr("What the game keeps at %1 (like Airborne flag):")
                                           : tr("What the game keeps at %1 (like Lives):"))
                                .arg(place_text(*hit)));
        if (!name || name->trimmed().isEmpty())
            return;
        say(this->control.findName(name->trimmed().toStdString(), hit->offset, hit->bit),
            hit->bit >= 0 ? tr("Kept as “%1” for this game. A rule's Area list has it now; a rule there changes "
                               "only that bit.")
                                .arg(name->trimmed())
                          : tr("Kept as “%1” for this game. A rule's Area list has it now.").arg(name->trimmed()));
    });
    connect(trigger_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit)
            return;
        auto asked = askTrigger(*hit, this->control.findState(0).width);
        if (!asked || asked->name.isEmpty())
            return;
        say(this->control.findMakeTrigger(asked->name.toStdString(), hit->offset, hit->bit, asked->test, asked->value),
            tr("Made the trigger “%1” for this game. In a rule's When, pick it under Only while.").arg(asked->name));
    });
    refresh(control.status());
}

int FindPage::width() const
{
    int w = size_combo->currentData().toInt();
    return w == 2 || w == ValueSearch::kBit ? w : 1;
}

// A flag turns on and off where a number goes up and down, and is on or off where a number
// is typed.
void FindPage::word(bool bits)
{
    if (worded == int(bits))
        return;
    worded = int(bits);
    ask_label->setText(bits ? tr("Since the last answer, the flag:") : tr("Since the last answer, the number:"));
    up_button->setText(bits ? tr("Turned On") : tr("Went Up"));
    up_button->setToolTip(bits ? tr("Keep the bits that were 0 at the last answer and are 1 now")
                               : tr("Keep the places that hold more than at the last answer."));
    down_button->setText(bits ? tr("Turned Off") : tr("Went Down"));
    down_button->setToolTip(bits ? tr("Keep the bits that were 1 at the last answer and are 0 now")
                                 : tr("Keep the places that hold less than at the last answer."));
    same_button->setToolTip(bits ? tr("Keep the bits that are what they were at the last answer. Worth pressing "
                                      "often: with over a million bits, most answers leave thousands that only "
                                      "happened to fit.")
                                 : tr("Keep the places that hold what they held at the last answer. Worth pressing "
                                      "often: most of memory changes all the time."));
    changed_button->setToolTip(bits ? tr("Keep the bits that are the other way round than at the last answer")
                                    : tr("Keep the places that hold something else than at the last answer. For a "
                                         "number you can't see going up or down."));
    is_label->setText(bits ? tr("Or right now the flag") : tr("Or the game shows it as"));
    number_spin->setVisible(!bits);
    is_off_button->setVisible(bits);
    is_button->setText(bits ? tr("Is On") : tr("Is This Number"));
    is_button->setToolTip(bits ? tr("Keep the bits that are 1 now: for when you know the flag is on (in the air). "
                                    "Works as the first answer too, without Start.")
                               : tr("Keep the places that hold exactly this number now. Works as the first answer "
                                    "too, without Start. A game may count from 0 where it shows 1, or keep 3 lives "
                                    "as 2: if nothing is left, undo and use Went Up and Went Down."));
    table->horizontalHeaderItem(kWas)->setToolTip(bits ? tr("What the bit was when you last answered: 1 is on")
                                                       : tr("What the place held when you last answered"));
    table->horizontalHeaderItem(kNow)->setToolTip(bits ? tr("What the bit is now, as the game runs: 1 is on")
                                                       : tr("What it holds now, as the game runs"));
    set_button->setToolTip(bits ? tr("Write 1 or 0 to the selected bit, once, to check it is the right one: the game "
                                     "should act as if the flag flipped. The byte's other bits stay. Nothing is "
                                     "kept in the recipe.")
                                : tr("Write this value to the selected place, once, to check it is the right one: "
                                     "the lives on screen should jump. Nothing is kept in the recipe."));
}

void FindPage::say(const std::string &error, const QString &done)
{
    if (error.empty() && done.isEmpty())
        return message->hide();
    message->setMessage(error.empty() ? done : qs(error), error.empty() ? ui::Tone::Normal : ui::Tone::Error);
    message->show();
}

void FindPage::answer(ValueTest test)
{
    bool bits = (control.findState(0).started ? control.findState(0).width : width()) == ValueSearch::kBit;
    uint32_t number = test != ValueTest::Is ? 0 : bits ? 1 : uint32_t(number_spin->value()); // Is On
    say(control.findAnswer(test, number, width()));
    refresh(control.status());
}

std::optional<ValueHit> FindPage::selected() const
{
    auto rows = table->selectionModel()->selectedRows();
    if (rows.isEmpty() || size_t(rows.front().row()) >= shown.size())
        return std::nullopt;
    return shown[size_t(rows.front().row())];
}

void FindPage::refresh(const PanelStatus &status)
{
    game_loaded = status.game_loaded;
    show(control.findState(kListed), status.game_loaded);
}

void FindPage::fill(const FindState &state)
{
    // The same places as before: only what they hold now changes, and the selection stays.
    bool same = shown.size() == state.hits.size();
    for (size_t i = 0; same && i < shown.size(); i++)
        same = shown[i].offset == state.hits[i].offset && shown[i].bit == state.hits[i].bit;
    auto text = [&](uint32_t v) { return number(v); };
    filling = true;
    if (!same)
    {
        auto was = selected();
        table->setRowCount(int(state.hits.size()));
        for (size_t i = 0; i < state.hits.size(); i++)
        {
            auto &h = state.hits[i];
            auto address = new QTableWidgetItem(place_text(h));
            QString snes = QStringLiteral("%1:%2")
                               .arg(0x7E + (h.offset >> 16), 2, 16, QLatin1Char('0'))
                               .arg(h.offset & 0xFFFF, 4, 16, QLatin1Char('0'))
                               .toUpper();
            address->setToolTip(h.bit >= 0 ? tr("$%1 as the game addresses it, bit %2: the one worth %3 in the byte")
                                                 .arg(snes)
                                                 .arg(h.bit)
                                                 .arg(1 << h.bit)
                                           : tr("$%1 as the game addresses it").arg(snes));
            table->setItem(int(i), kAddress, address);
            table->setItem(int(i), kWas, new QTableWidgetItem);
            table->setItem(int(i), kNow, new QTableWidgetItem);
        }
        table->clearSelection();
        for (size_t i = 0; was && i < state.hits.size(); i++)
            if (state.hits[i].offset == was->offset && state.hits[i].bit == was->bit)
                table->selectRow(int(i));
        if (state.hits.size() == 1) // found: the one left is the one the buttons act on
            table->selectRow(0);
    }
    for (size_t i = 0; i < state.hits.size(); i++)
    {
        auto &h = state.hits[i];
        if (same && shown[i].was == h.was && shown[i].now == h.now)
            continue;
        table->item(int(i), kWas)->setText(text(h.was));
        table->item(int(i), kWas)->setToolTip(hex_value(h.was, state.width));
        table->item(int(i), kNow)->setText(text(h.now));
        table->item(int(i), kNow)->setToolTip(hex_value(h.now, state.width));
    }
    shown = state.hits;
    filling = false;
}

void FindPage::show(const FindState &state, bool loaded)
{
    fill(state);
    int wide = state.started ? state.width : width();
    word(wide == ValueSearch::kBit);
    int max = wide == 2 ? 65535 : wide == ValueSearch::kBit ? 1 : 255;
    if (wide == ValueSearch::kBit && set_spin->maximum() != 1)
        set_spin->setValue(1); // from a number's 9
    number_spin->setMaximum(max);
    set_spin->setMaximum(max);
    start_button->setText(state.started ? tr("Start Over") : tr("Start"));
    start_button->setEnabled(loaded);
    size_combo->setEnabled(loaded);
    bool can_answer = loaded && state.started && state.left > 0;
    for (auto b : { same_button, changed_button, up_button, down_button })
        b->setEnabled(can_answer);
    is_button->setEnabled(loaded && (!state.started || state.left > 0));
    is_off_button->setEnabled(is_button->isEnabled());
    number_spin->setEnabled(is_button->isEnabled());
    undo_button->setEnabled(loaded && state.answers > 0);
    bool picked = selected().has_value();
    for (QWidget *w : std::initializer_list<QWidget *>{ set_spin, set_button, name_button, who_button, trigger_button, memory_button })
        w->setEnabled(loaded && picked);
    bool flags = wide == ValueSearch::kBit;
    follow_button->setEnabled(loaded && picked && !flags);
    steer_label->setVisible(!flags);
    for (auto b : { across_button, down_way_button })
    {
        b->setVisible(!flags);
        b->setEnabled(loaded && !state.steering && (!state.started || state.left > 0));
    }
    // What the d-pad found comes after the button's click: it stands where the answers' words do.
    if (state.steering)
        say({}, tr("Trying the buttons, unseen…"));
    else if (!state.steer_news.empty() && state.steer_news != steer_said)
    {
        message->setMessage(qs(state.steer_news), state.steer_failed ? ui::Tone::Warning : ui::Tone::Normal);
        message->show();
    }
    steer_said = state.steering ? std::string() : state.steer_news;
    table->setEnabled(loaded && state.started);

    QString answers = state.answers == 1 ? tr("1 answer") : tr("%1 answers").arg(number(state.answers));
    if (!loaded)
        count_line->setMessage(tr("Load a game first."));
    else if (!state.started && wide == ValueSearch::kBit)
        count_line->setMessage(tr("No search yet. Press Start (or, if you know the flag is on or off right now, "
                                  "press Is On or Is Off)."));
    else if (!state.started)
        count_line->setMessage(tr("No search yet. Press Start (or, if you can read the number, type it and press Is "
                                  "This Number)."));
    else if (state.left == 0)
        count_line->setMessage(tr("Nothing fits every answer (the last: %1). One of them was probably a slip, or the "
                                  "number is kept another way: Undo Last Answer, or Start Over.")
                                   .arg(qs(state.last)),
                               ui::Tone::Warning);
    else if (state.answers == 0)
        count_line->setMessage((wide == ValueSearch::kBit ? tr("Remembered all %1 bits. Now play, then say what the flag did.")
                                                          : tr("Remembered all %1 places. Now play, then say what the number did."))
                                   .arg(number(state.left)));
    else if (state.left == 1)
        count_line->setMessage(tr("1 place left after %1. Check it with Set Now, then name it or make a trigger.").arg(answers));
    else if (state.left > state.hits.size())
        count_line->setMessage(
            tr("%1 places left after %2 (the last: %3). The first %4 are listed.")
                .arg(number(state.left), answers, qs(state.last), number(state.hits.size())));
    else
        count_line->setMessage(tr("%1 places left after %2 (the last: %3).").arg(number(state.left), answers, qs(state.last)));
}
