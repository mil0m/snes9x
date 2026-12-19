#include "FindPage.hpp"

#include "UiKit.hpp"
#include "corrupt/memory.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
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
    return QStringLiteral("0x%1").arg(v, width * 2, 16, QLatin1Char('0')).toUpper().replace("0X", "0x");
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
                          "answer throws out the places in work RAM that don't fit, until a few are left."),
                       this);
    intro->setObjectName("find_intro");
    layout->addWidget(intro);

    auto start_row = new QHBoxLayout;
    auto size_label = new QLabel(tr("The number is"), this);
    size_combo = new QComboBox(this);
    size_combo->setObjectName("find_size");
    size_combo->addItem(tr("Small: 0 to 255 (one byte)"), 1);
    size_combo->addItem(tr("Big: 0 to 65,535 (two bytes)"), 2);
    size_combo->setToolTip(tr("How big the number can get. Used at the next Start."));
    size_combo->setAccessibleName(tr("How big the number is"));
    ui::itemTips(size_combo, { tr("One byte: lives, energy, a count of keys. Try this first."),
                               tr("Two bytes, low byte first, at any address: money, a score, a position on a big "
                                  "map. Also finds a small number kept in two bytes.") });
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
    auto ask = new QLabel(tr("Since the last answer, the number:"), this);
    ask->setObjectName("find_question");
    layout->addWidget(ask);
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
    auto is_label = new QLabel(tr("Or the game shows it as"), this);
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
    undo_button = button("arrow-back-up", tr("Undo Last Answer"),
                         tr("Take the last answer back: the places it threw out are in the search again."),
                         "find_undo", this);
    is_row->addWidget(is_label);
    is_row->addWidget(number_spin);
    is_row->addWidget(is_button);
    is_row->addStretch(1);
    is_row->addWidget(undo_button);
    layout->addLayout(is_row);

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
    memory_button = button("grid-dots", tr("Show in Memory"),
                           tr("Open the Memory page with the selected place selected: put a rule on it there, or "
                              "paint it."),
                           "find_show", this);
    place_row->addWidget(set_label);
    place_row->addWidget(set_spin);
    place_row->addWidget(set_button);
    place_row->addStretch(1);
    place_row->addWidget(name_button);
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

    connect(start_button, &QPushButton::clicked, this, [this] {
        say(this->control.findStart(width()));
        refresh(this->control.status());
    });
    connect(same_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Same); });
    connect(changed_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Changed); });
    connect(up_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Up); });
    connect(down_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Down); });
    connect(is_button, &QPushButton::clicked, this, [this] { answer(ValueTest::Is); });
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
        if (hit && onShowInMemory)
            onShowInMemory(hit->offset, hit->offset + uint32_t(this->control.findState(0).width) - 1);
    };
    connect(memory_button, &QPushButton::clicked, this, show_in_memory);
    connect(table, &QTableWidget::cellDoubleClicked, this, show_in_memory);
    connect(set_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit)
            return;
        say(this->control.findSet(hit->offset, uint32_t(set_spin->value())),
            tr("Set %1 to %2. If the number on screen followed, this is the place.")
                .arg(qs(hex_address(hit->offset, Target::WRAM)))
                .arg(set_spin->value()));
        refresh(this->control.status());
    });
    connect(name_button, &QPushButton::clicked, this, [this] {
        auto hit = selected();
        if (!hit)
            return;
        auto name = askName(tr("Name This Place"),
                            tr("What the game keeps at %1 (like Lives):").arg(qs(hex_address(hit->offset, Target::WRAM))));
        if (!name || name->trimmed().isEmpty())
            return;
        say(this->control.findName(name->trimmed().toStdString(), hit->offset),
            tr("Kept as “%1” for this game. A rule's Area list has it now.").arg(name->trimmed()));
    });
    refresh(control.status());
}

int FindPage::width() const
{
    return size_combo->currentData().toInt() == 2 ? 2 : 1;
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
    say(control.findAnswer(test, test == ValueTest::Is ? uint32_t(number_spin->value()) : 0, width()));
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
        same = shown[i].offset == state.hits[i].offset;
    auto text = [&](uint32_t v) { return number(v); };
    filling = true;
    if (!same)
    {
        auto was = selected();
        table->setRowCount(int(state.hits.size()));
        for (size_t i = 0; i < state.hits.size(); i++)
        {
            auto &h = state.hits[i];
            auto address = new QTableWidgetItem(qs(hex_address(h.offset, Target::WRAM)));
            address->setToolTip(tr("$%1 as the game addresses it")
                                    .arg(QStringLiteral("%1:%2")
                                             .arg(0x7E + (h.offset >> 16), 2, 16, QLatin1Char('0'))
                                             .arg(h.offset & 0xFFFF, 4, 16, QLatin1Char('0'))
                                             .toUpper()));
            table->setItem(int(i), kAddress, address);
            table->setItem(int(i), kWas, new QTableWidgetItem);
            table->setItem(int(i), kNow, new QTableWidgetItem);
        }
        table->clearSelection();
        for (size_t i = 0; was && i < state.hits.size(); i++)
            if (state.hits[i].offset == was->offset)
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
    int max = state.started ? (state.width == 2 ? 65535 : 255) : (width() == 2 ? 65535 : 255);
    number_spin->setMaximum(max);
    set_spin->setMaximum(max);
    start_button->setText(state.started ? tr("Start Over") : tr("Start"));
    start_button->setEnabled(loaded);
    size_combo->setEnabled(loaded);
    bool can_answer = loaded && state.started && state.left > 0;
    for (auto b : { same_button, changed_button, up_button, down_button })
        b->setEnabled(can_answer);
    is_button->setEnabled(loaded && (!state.started || state.left > 0));
    number_spin->setEnabled(is_button->isEnabled());
    undo_button->setEnabled(loaded && state.answers > 0);
    bool picked = selected().has_value();
    for (QWidget *w : std::initializer_list<QWidget *>{ set_spin, set_button, name_button, memory_button })
        w->setEnabled(loaded && picked);
    table->setEnabled(loaded && state.started);

    QString answers = state.answers == 1 ? tr("1 answer") : tr("%1 answers").arg(number(state.answers));
    if (!loaded)
        count_line->setMessage(tr("Load a game first."));
    else if (!state.started)
        count_line->setMessage(tr("No search yet. Press Start (or, if you can read the number, type it and press Is "
                                  "This Number)."));
    else if (state.left == 0)
        count_line->setMessage(tr("Nothing fits every answer (the last: %1). One of them was probably a slip, or the "
                                  "number is kept another way: Undo Last Answer, or Start Over.")
                                   .arg(qs(state.last)),
                               ui::Tone::Warning);
    else if (state.answers == 0)
        count_line->setMessage(tr("Remembered all %1 places. Now play, then say what the number did.").arg(number(state.left)));
    else if (state.left == 1)
        count_line->setMessage(tr("1 place left after %1. Check it with Set Now, then name it.").arg(answers));
    else if (state.left > state.hits.size())
        count_line->setMessage(
            tr("%1 places left after %2 (the last: %3). The first %4 are listed.")
                .arg(number(state.left), answers, qs(state.last), number(state.hits.size())));
    else
        count_line->setMessage(tr("%1 places left after %2 (the last: %3).").arg(number(state.left), answers, qs(state.last)));
}
