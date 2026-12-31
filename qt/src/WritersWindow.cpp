#include "WritersWindow.hpp"
#include "FunctionEditor.hpp"
#include "UiKit.hpp"
#include "corrupt/instruction_help.h"

#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace corrupt;

namespace
{
QString hex(uint32_t v, int digits) { return QString("%1").arg(v, digits, 16, QChar('0')).toUpper(); }
QString cpu(std::optional<uint32_t> a, uint32_t at)
{
    return a ? "$" + hex(*a >> 16, 2) + ":" + hex(*a & 0xFFFF, 4) : "0x" + hex(at, 6);
}

QTableWidget *list(QWidget *parent, const QStringList &headers, const QString &name, const QString &accessible)
{
    auto t = new QTableWidget(0, int(headers.size()), parent);
    t->setObjectName(name);
    t->setAccessibleName(accessible);
    t->setHorizontalHeaderLabels(headers);
    t->verticalHeader()->setVisible(false);
    t->verticalHeader()->setDefaultSectionSize(t->fontMetrics().height() + 8);
    t->horizontalHeader()->setHighlightSections(false);
    t->horizontalHeader()->setStretchLastSection(true);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    return t;
}

void put(QTableWidget *t, int row, int col, const QString &text, bool mono = false, const QString &tip = {})
{
    auto *it = t->item(row, col);
    if (!it)
    {
        t->setItem(row, col, it = new QTableWidgetItem);
        if (mono)
            it->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    if (it->text() != text)
        it->setText(text);
    if (it->toolTip() != tip)
        it->setToolTip(tip);
}
} // namespace

WritersWindow::WritersWindow(FunctionSource &source, uint32_t first, uint32_t last, QWidget *parent)
    : QDialog(parent), source(source), first(first), last(last)
{
    setObjectName("writers_window");
    QString place = "$" + hex(0x7E + (first >> 16), 2) + ":" + hex(first & 0xFFFF, 4);
    setWindowTitle(tr("Who sets %1?").arg(place));
    resize(720, 620);
    auto layout = new QVBoxLayout(this);
    layout->addWidget(ui::heading(tr("Who sets %1?").arg(place), this));
    auto intro = new QLabel(tr("Play on and make the value change: lose a life, jump, open the menu. Each line of the game's code that "
                               "writes it shows up here. Pick one to see what ran just before it, and open any of those lines in "
                               "<b>Change It</b>: the number it was given is often a line or two up."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    writers = list(this, { tr("Line"), tr("In"), tr("Last did"), tr("Times") }, "writers", tr("The lines that write the value"));
    writers->setToolTip(tr("The lines of the game's code that wrote this value since you opened the window, the first seen on top"));
    writers->horizontalHeaderItem(Line)->setToolTip(tr("The instruction that writes the value"));
    writers->horizontalHeaderItem(In)->setToolTip(tr("The function it's in, by its name if somebody named it"));
    writers->horizontalHeaderItem(Did)->setToolTip(tr("What it last made of the value"));
    writers->horizontalHeaderItem(Times)->setToolTip(tr("How often it wrote the value, and how often that made it another one"));
    writers->horizontalHeader()->setSectionResizeMode(Line, QHeaderView::ResizeToContents);
    writers->horizontalHeader()->setSectionResizeMode(In, QHeaderView::ResizeToContents);
    writers->horizontalHeader()->setSectionResizeMode(Did, QHeaderView::ResizeToContents);
    layout->addWidget(writers, 2);

    before_label = new QLabel(tr("What ran just before, down to the line itself:"), this);
    layout->addWidget(before_label);
    before = list(this, { tr("Address"), tr("Instruction"), tr("In"), tr("What it does") }, "before", tr("The lines that ran just before"));
    before->setToolTip(tr("The lines that ran just before the value last changed, in order; the last is the one that wrote it. "
                          "Double-click one to change it."));
    before->horizontalHeaderItem(Address)->setToolTip(tr("Where the line is in the game's code"));
    before->horizontalHeaderItem(Instruction)->setToolTip(tr("The line itself, as assembly"));
    before->horizontalHeaderItem(Function)->setToolTip(tr("The function it's in"));
    before->horizontalHeaderItem(Means)->setToolTip(tr("The same in words"));
    for (int c : { Address, Instruction, Function })
        before->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    before_label->setBuddy(before);
    layout->addWidget(before, 3);

    message = new ui::StatusLine(this);
    message->setObjectName("message");
    message->hide();
    layout->addWidget(message);

    auto row = new QHBoxLayout;
    change_button = new QPushButton(ui::icon("pencil"), tr("Change It…"), this);
    change_button->setObjectName("change");
    change_button->setToolTip(tr("Open the selected line's function with that line picked: leave the write out, or change the "
                                 "number before it"));
    again_button = new QPushButton(ui::icon("refresh"), tr("Start Over"), this);
    again_button->setObjectName("again");
    again_button->setToolTip(tr("Forget these lines and watch from now on: only what writes the value from here shows up"));
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setToolTip(tr("Stop watching and close the window"));
    row->addWidget(change_button);
    row->addWidget(again_button);
    row->addStretch(1);
    row->addWidget(close_button);
    layout->addLayout(row);
    change_button->setAutoDefault(false), again_button->setAutoDefault(false), close_button->setAutoDefault(false);

    timer = new QTimer(this);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, this, &WritersWindow::refresh);
    connect(writers, &QTableWidget::itemSelectionChanged, this, &WritersWindow::showBefore);
    connect(before, &QTableWidget::itemSelectionChanged, this, [this] {
        auto *l = selectedLine();
        change_button->setEnabled(l && l->can_change);
    });
    connect(before, &QTableWidget::cellDoubleClicked, this, &WritersWindow::change);
    connect(change_button, &QPushButton::clicked, this, &WritersWindow::change);
    connect(again_button, &QPushButton::clicked, this, &WritersWindow::start);
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    change_button->setEnabled(false);
}

void WritersWindow::start()
{
    writers->setRowCount(0);
    before->setRowCount(0);
    story.clear();
    state = {};
    auto err = source.watchWrites(first, last);
    message->setVisible(!err.empty());
    if (!err.empty())
        message->setMessage(tr("It can't be watched: %1.").arg(QString::fromStdString(err)), ui::Tone::Warning);
    refresh();
}

void WritersWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    start();
    timer->start();
}

void WritersWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    source.stopWatchingWrites();
    QDialog::hideEvent(event);
}

int WritersWindow::selectedWriter() const
{
    auto rows = writers->selectionModel()->selectedRows();
    return rows.isEmpty() || size_t(rows.front().row()) >= state.writers.size() ? -1 : rows.front().row();
}

const WriterRow::Line *WritersWindow::selectedLine() const
{
    auto rows = before->selectionModel()->selectedRows();
    return rows.isEmpty() || size_t(rows.front().row()) >= story.size() ? nullptr : &story[size_t(rows.front().row())];
}

void WritersWindow::refresh()
{
    auto now = source.writes();
    if (!now.watching || now.first != first)
    {
        // Another game, or another window took the watch.
        if (state.watching)
            news->setMessage(tr("No longer watching. Start Over watches it again."), ui::Tone::Warning);
        else
            news->setMessage(tr("Not watching."));
        state.watching = false;
        return;
    }
    // Rows keep their place: a list that sorts itself under the mouse can't be read.
    std::vector<WriterRow> rows;
    for (auto &old : state.writers)
        for (auto &w : now.writers)
            if (w.w.at == old.w.at && w.w.in_rom == old.w.in_rom)
                rows.push_back(w);
    for (auto &w : now.writers)
        if (std::none_of(state.writers.begin(), state.writers.end(), [&](auto &o) { return o.w.at == w.w.at && o.w.in_rom == w.w.in_rom; }))
            rows.push_back(w);
    int was = selectedWriter();
    state = std::move(now);
    state.writers = std::move(rows);
    writers->setRowCount(int(state.writers.size()));
    for (size_t i = 0; i < state.writers.size(); i++)
    {
        auto &r = state.writers[i];
        put(writers, int(i), Line, cpu(r.line.address, r.w.at) + "  " + QString::fromStdString(r.line.text), true,
            QString::fromStdString(r.line.means));
        put(writers, int(i), In, QString::fromStdString(r.line.in), false, r.line.can_change ? QString() : tr("The app doesn't know the function around it"));
        put(writers, int(i), Did, r.w.was == r.w.now ? tr("wrote %1 again").arg(r.w.now) : tr("%1 became %2").arg(r.w.was).arg(r.w.now));
        put(writers, int(i), Times, r.w.changes == r.w.times ? tr("%1").arg(r.w.times) : tr("%1, a change in %2").arg(r.w.times).arg(r.w.changes));
    }
    int seconds = int(state.frames / 60);
    if (state.writers.empty())
        news->setMessage(seconds ? tr("It holds %1. Nothing has written it in %2 s: make it change.").arg(state.value).arg(seconds)
                                 : tr("It holds %1. Nothing has written it yet: make it change.").arg(state.value));
    else
        news->setMessage((state.writers.size() == 1 ? tr("It holds %1. One line wrote it in %2 s.") : tr("It holds %1. %3 lines wrote it in %2 s."))
                             .arg(state.value)
                             .arg(std::max(1, seconds))
                             .arg(state.writers.size() == 1 ? QString() : QString::number(state.writers.size())),
                         ui::Tone::Ok);
    if (was < 0 && !state.writers.empty())
        writers->selectRow(0);
}

// The story of one writer, as it was when the row was picked: it would run away while the game goes on.
void WritersWindow::showBefore()
{
    int row = selectedWriter();
    before->setRowCount(0);
    story.clear();
    if (row < 0)
        return;
    auto &w = state.writers[size_t(row)];
    story.assign(w.before.rbegin(), w.before.rend());
    story.push_back(w.line);
    before->setRowCount(int(story.size()));
    for (size_t i = 0; i < story.size(); i++)
    {
        auto &l = story[i];
        put(before, int(i), Address, cpu(l.address, l.at), true);
        put(before, int(i), Instruction, QString::fromStdString(l.text), true, QString::fromStdString(l.means));
        put(before, int(i), Function, QString::fromStdString(l.in));
        put(before, int(i), Means, QString::fromStdString(l.means).section('\n', 0, 0), false, QString::fromStdString(l.means));
    }
    before->selectRow(int(story.size()) - 1);
    before->scrollToBottom();
}

void WritersWindow::change()
{
    auto *l = selectedLine();
    if (!l || !l->can_change)
        return;
    auto f = source.functionAt(l->at);
    if (!f)
    {
        message->setMessage(tr("The app doesn't know the function around that line."), ui::Tone::Warning);
        message->show();
        return;
    }
    auto editor = new FunctionEditor(source, *f, this);
    editor->setAttribute(Qt::WA_DeleteOnClose);
    editor->show();
    if (!editor->pick(l->at))
    {
        message->setMessage(tr("That line can't become anything else. The ones around it might."), ui::Tone::Warning);
        message->show();
    }
}
