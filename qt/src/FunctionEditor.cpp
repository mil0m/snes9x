#include "FunctionEditor.hpp"
#include "EffectView.hpp"
#include "UiKit.hpp"
#include "corrupt/instruction_help.h"

#include "corrupt/code_aim.h"
#include "corrupt/function_repeat.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

using namespace corrupt;

namespace
{

enum Col
{
    Address,
    InstructionCol,
    Becomes,
    RiskCol,
    Tried,
    Now,
    Cols
};

enum Page
{
    NumberPage,
    BranchPage,
    MathPage,
    CallPage,
    RepeatPage,
};

QString cpu(std::optional<uint32_t> address, uint32_t offset)
{
    if (!address)
        return QString::fromStdString(hex_address(offset, Target::ROM));
    return QString("$%1:%2").arg(*address >> 16, 2, 16, QChar('0')).arg(*address & 0xFFFF, 4, 16, QChar('0')).toUpper();
}

constexpr int kNoWrite = 0xEA; // the NOP it becomes, as the choice's data

QString mnemonic(uint8_t op)
{
    return QString::fromLatin1(op_info(op).mnemonic);
}

QString becomes(const ChangeOption &o)
{
    switch (o.kind)
    {
    case ChangeKind::Number:
        return o.other ? QObject::tr("another number, or %1").arg(mnemonic(o.other)) : QObject::tr("another number");
    case ChangeKind::Branch:
        return QObject::tr("the opposite (%1), always or never").arg(mnemonic(flipped_branch(o.opcode)));
    case ChangeKind::Math:
        return writes_memory(o) ? QObject::tr("%1, or not done").arg(mnemonic(o.other)) : mnemonic(o.other);
    case ChangeKind::Skip:
    case ChangeKind::Redirect:
        return QObject::tr("skipped, or a call to another function");
    case ChangeKind::Repeat:
        return QObject::tr("run 2, 3 or 4 times");
    case ChangeKind::StandIn: break; // has a window of its own
    case ChangeKind::Store:
        return store_partners(o.opcode).empty() ? QObject::tr("not written") : QObject::tr("not written, or something else written");
    }
    return {};
}

// The instruction as the given bytes make it.
QString text_of(const ChangeOption &o, const std::vector<uint8_t> &bytes)
{
    bool narrow = o.kind != ChangeKind::Number || o.width == 1;
    auto d = disassemble(bytes, narrow, narrow, o.address);
    if (bytes.size() >= 2 && bytes[0] == 0xEA && bytes[1] == 0xEA)
        return QObject::tr("NOPs");
    return QString::fromStdString(d.text);
}

// Sorts by a key of its own (the risk column: low first, then by place in the code).
class KeyedItem : public QTableWidgetItem
{
  public:
    KeyedItem(const QString &text, qint64 key) : QTableWidgetItem(text), key(key) {}
    bool operator<(const QTableWidgetItem &other) const override
    {
        auto *o = dynamic_cast<const KeyedItem *>(&other);
        return o ? key < o->key : QTableWidgetItem::operator<(other);
    }

  private:
    qint64 key;
};

QString risk_word(Risk r)
{
    switch (r)
    {
    case Risk::Low: return QObject::tr("Low");
    case Risk::Medium: return QObject::tr("Medium");
    case Risk::High: return QObject::tr("High");
    case Risk::Unclear: return QObject::tr("Unclear");
    }
    return {};
}

ui::Tone risk_tone(Risk r)
{
    return r == Risk::High ? ui::Tone::Error : r == Risk::Medium ? ui::Tone::Warning : ui::Tone::Normal;
}

// What the value feeds into, in a few words, for the risk column.
QString feed_words(Feed f)
{
    switch (f)
    {
    case Feed::Variable: return QObject::tr("a value in memory");
    case Feed::Scratch: return QObject::tr("a temporary byte");
    case Feed::Hardware: return QObject::tr("a hardware register");
    case Feed::Index: return QObject::tr("an index");
    case Feed::LoopCount: return QObject::tr("a loop's count");
    case Feed::LoopBound: return QObject::tr("a loop's end");
    case Feed::Condition: return QObject::tr("a decision");
    case Feed::Pointer: return QObject::tr("a pointer");
    case Feed::Argument: return QObject::tr("a call's input");
    case Feed::Overwritten: return QObject::tr("nothing: replaced at once");
    case Feed::LoopBranch: return QObject::tr("a loop");
    case Feed::ForwardBranch: return QObject::tr("a block it skips");
    case Feed::ResultUsed: return QObject::tr("its result is used");
    case Feed::ResultUnused: return QObject::tr("its result isn't used");
    case Feed::UnseenPath: return QObject::tr("a way that never ran");
    case Feed::WaitLoop: return QObject::tr("a wait");
    case Feed::WidthPath: return QObject::tr("the register width");
    case Feed::StackPath: return QObject::tr("the stack");
    case Feed::WholeFunction: return QObject::tr("it all runs again");
    case Feed::Write: return QObject::tr("a write to memory");
    case Feed::Unknown: return QObject::tr("can't tell");
    }
    return {};
}

// The whole story for the selected line: the risk, why, and what was measured.
QString risk_story(const FeedReading &r)
{
    auto risk = risk_of(r.feed);
    QString why = QString::fromStdString(r.why);
    if (!why.isEmpty())
        why[0] = why[0].toUpper();
    QString level = risk == Risk::Unclear ? QObject::tr("<b>Risk unclear.</b>") : QObject::tr("<b>%1 risk.</b>").arg(risk_word(risk));
    int failed = measured_failures(r.feed);
    QString measured = failed < 0 ? QObject::tr("Too few changes like this were measured to say how often they stop the game.")
                                  : QObject::tr("In tests on three games, about %1 in 100 changes like this stopped the "
                                                "game within 30 seconds.")
                                        .arg(failed);
    if (r.feed == Feed::UnseenPath)
        measured += QObject::tr(" Several such changes together add up, though: each sends the game down code it "
                                "has never run, so it counts as medium.");
    if (r.feed == Feed::WholeFunction)
        measured = QObject::tr("In tests on four games, about %1 in 100 functions run twice stopped the game within 20 seconds. "
                               "Three times and four weren't measured.")
                       .arg(failed);
    return level + " " + why.toHtmlEscaped() + ". " + measured;
}

QString function_label(const FunctionRow &r)
{
    QString where = cpu(r.address, r.f.entry);
    return r.label.empty() ? where : where + " · " + QString::fromStdString(r.label);
}

} // namespace

FunctionEditor::FunctionEditor(FunctionSource &source, const FunctionRow &row, QWidget *parent)
    : QDialog(parent), source(source), function(row)
{
    setObjectName("function_editor");
    setWindowTitle(tr("Change %1").arg(cpu(row.address, row.f.entry)));
    resize(740, 760);
    auto layout = new QVBoxLayout(this);
    layout->addWidget(ui::heading(tr("Change %1").arg(function_label(row)), this));
    auto intro = new QLabel(tr("Its code, line by line, and what each line can become without breaking the shape of "
                               "the code: another number, the opposite decision, the other half of a sum, a call "
                               "skipped or sent to another function, or a write to memory left out. The first line is the whole function: it can run "
                               "more than once each time it's called. <b>Apply</b> changes it at the next frame; "
                               "<b>Put Back</b> undoes it. If a change breaks the game, the crash guard goes back to "
                               "before the game first ran it and puts it back. Nothing else corrupts this function while you change it. <b>Risk</b> says how often a change "
                               "like it stopped the game in tests, from where the changed value goes next; <b>Try 5 s "
                               "Ahead</b> plays this change ahead, unseen, and says what it did here and now."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);

    // How fragile the whole function is (#77): the busiest ones break more easily.
    function_note = new QLabel(this);
    function_note->setObjectName("function_note");
    function_note->setWordWrap(true);
    layout->addWidget(function_note);

    not_running = new ui::StatusLine(this);
    not_running->setObjectName("not_running");
    not_running->setMessage(tr("Changes work while corruption is on: press Corrupt (F7) in the panel first."),
                            ui::Tone::Warning);
    layout->addWidget(not_running);

    repeat_note = new QLabel(this);
    repeat_note->setObjectName("repeat_note");
    repeat_note->setWordWrap(true);
    ui::setTone(repeat_note, ui::Tone::Secondary);
    layout->addWidget(repeat_note);

    empty_label = new QLabel(tr("Nothing in its code can change safely yet: no numbers, decisions, sums or calls "
                                "the code map has seen run. Play on and look again."),
                             this);
    empty_label->setObjectName("empty");
    empty_label->setWordWrap(true);
    layout->addWidget(empty_label);

    auto lines_row = new QHBoxLayout;
    lines_button = new QPushButton(ui::icon("eye"), tr("What Does Each Line Do?"), this);
    lines_button->setObjectName("try_lines");
    lines_button->setAutoDefault(false);
    lines_button->setToolTip(tr("Plays the next seconds of the game unseen, once for each line with that line changed (a number smaller "
                                "and larger, a decision the other way, a sum the other way, a call skipped), and shows what was "
                                "different. Your game goes on as it is meanwhile."));
    lines_row->addWidget(lines_button);
    lines_row->addStretch(1);
    layout->addLayout(lines_row);

    table = new QTableWidget(0, Cols, this);
    table->setObjectName("lines");
    table->setAccessibleName(tr("Lines of its code"));
    table->setToolTip(tr("The lines of its code that can change safely. Select one to change it below."));
    table->setHorizontalHeaderLabels({ tr("Address"), tr("Instruction"), tr("Can Become"), tr("Risk"), tr("Tried"), tr("Now") });
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(Now, QHeaderView::Stretch);
    table->horizontalHeader()->setSortIndicator(Address, Qt::AscendingOrder); // code order until a header is clicked
    table->horizontalHeaderItem(InstructionCol)->setToolTip(tr("Hover an instruction to see what it does, in plain words"));
    table->horizontalHeaderItem(Becomes)->setToolTip(tr("Hover to see what that kind of change does to the game"));
    table->horizontalHeaderItem(RiskCol)->setToolTip(tr("How likely a change here is to stop the game, from what the "
                                                         "changed value goes into next. Click a header to sort."));
    table->horizontalHeaderItem(Tried)->setToolTip(tr("What was different 2.5 s ahead with the line changed: the choice that did the most "
                                                      "and let the game go on. Click to sort by it; hover a line for every choice tried."));
    table->setColumnHidden(Tried, true); // until something was
    layout->addWidget(table, 1);

    // What the selected line becomes.
    editor = new QWidget(this);
    auto editor_layout = new QVBoxLayout(editor);
    editor_layout->setContentsMargins(0, 0, 0, 0);
    pages = new QStackedWidget(editor);

    auto number_page = new QWidget(pages);
    auto number_form = ui::form(number_page);
    number_form->setContentsMargins(0, 0, 0, 0);
    number = new QSpinBox(number_page);
    number->setObjectName("number");
    number->setDisplayIntegerBase(16);
    number->setPrefix("$");
    number->setToolTip(tr("The value the instruction uses instead (hexadecimal)"));
    number->setAccessibleName(tr("New value"));
    swap_math = new QCheckBox(number_page);
    swap_math->setObjectName("swap_math");
    swap_math->setToolTip(tr("Also turn the sum the other way: add becomes subtract, and so on"));
    auto number_row = new QHBoxLayout;
    number_row->addWidget(number);
    number_row->addWidget(swap_math);
    number_row->addStretch(1);
    auto value_label = new QLabel(tr("&Value"), number_page);
    value_label->setBuddy(number);
    number_form->addRow(value_label, number_row);
    pages->addWidget(number_page);

    auto branch_page = new QWidget(pages);
    auto branch_form = ui::form(branch_page);
    branch_form->setContentsMargins(0, 0, 0, 0);
    branch = new QComboBox(branch_page);
    branch->setObjectName("branch");
    branch->setAccessibleName(tr("What the decision becomes"));
    branch->setToolTip(tr("What this decision (an \"if\" in the code) does instead"));
    auto branch_label = new QLabel(tr("&Becomes"), branch_page);
    branch_label->setBuddy(branch);
    branch_form->addRow(branch_label, ui::row(branch));
    pages->addWidget(branch_page);

    auto math_page = new QWidget(pages);
    auto math_layout = new QVBoxLayout(math_page);
    math_layout->setContentsMargins(0, 0, 0, 0);
    math_label = new QLabel(math_page);
    math_label->setObjectName("math");
    math_layout->addWidget(math_label);
    write_row = new QWidget(math_page);
    write = new QComboBox(write_row);
    write->setObjectName("write");
    write->setAccessibleName(tr("What it does to the memory instead"));
    write->setToolTip(tr("This line changes the game's memory. Leave the change out, or have something else written there"));
    auto write_label = new QLabel(tr("&Instead"), write_row);
    write_label->setBuddy(write);
    auto write_form = ui::form(write_row);
    write_form->setContentsMargins(0, 0, 0, 0);
    write_form->addRow(write_label, ui::row(write));
    math_layout->addWidget(write_row);
    pages->addWidget(math_page);

    auto call_page = new QWidget(pages);
    auto call_form = ui::form(call_page);
    call_form->setContentsMargins(0, 0, 0, 0);
    call = new QComboBox(call_page);
    call->setObjectName("call");
    call->setAccessibleName(tr("What the call does instead"));
    call->setToolTip(tr("Skip it, or call another function the game has: a near call can only go to near "
                        "functions in its own bank, a long call to any long function"));
    auto call_label = new QLabel(tr("&Instead"), call_page);
    call_label->setBuddy(call);
    call_form->addRow(call_label, ui::row(call));
    pages->addWidget(call_page);

    auto repeat_page = new QWidget(pages);
    auto repeat_form = ui::form(repeat_page);
    repeat_form->setContentsMargins(0, 0, 0, 0);
    repeat = new QComboBox(repeat_page);
    repeat->setObjectName("repeat");
    repeat->setAccessibleName(tr("How many times it runs"));
    repeat->setToolTip(tr("How many times the whole function runs each time the game calls it. Every run starts with "
                          "the same registers; what it did to memory adds up."));
    for (int times = 2; times <= kMaxRepeats; times++)
        repeat->addItem(times == 2 ? tr("Twice") : tr("%1 times").arg(times), times);
    ui::itemTips(repeat, { tr("It runs, then runs again: what it adds is added twice"),
                           tr("It runs three times at each call"), tr("It runs four times at each call; a slow function can slow the game down") });
    auto repeat_label = new QLabel(tr("&Runs"), repeat_page);
    repeat_label->setBuddy(repeat);
    repeat_form->addRow(repeat_label, ui::row(repeat));
    pages->addWidget(repeat_page);
    auto choice_row = new QHBoxLayout;
    auto choice = new QVBoxLayout;
    choice->addWidget(pages);
    // Why the selected line is as risky as it is (#77), always in view, not in a tooltip.
    risk_note = new QLabel(editor);
    risk_note->setObjectName("risk_note");
    risk_note->setWordWrap(true);
    risk_note->setTextFormat(Qt::RichText);
    choice->addWidget(risk_note);
    // What trying it ahead did (#78), right under the risk: the risk is the average, this is
    // this change at this moment.
    try_line = new ui::StatusLine(editor);
    try_line->setObjectName("try_line");
    try_line->hide();
    choice->addWidget(try_line);
    choice->addStretch(1);
    choice_row->addLayout(choice, 1);
    line_view = new EffectView("line", tr("Changed"), tr("The same moment and the same buttons, with this line changed"), editor);
    choice_row->addWidget(line_view);
    editor_layout->addLayout(choice_row);

    // A timer (#61): on for a while, again and again.
    auto timer_row = new QHBoxLayout;
    timer_check = new QCheckBox(tr("Kept with a timer: on for"), editor);
    timer_check->setObjectName("timer");
    timer_check->setToolTip(tr("When kept in the recipe, it turns on and off by itself, counted from the start of the "
                               "run. Short times make it flicker."));
    auto seconds = [&](const char *name, double value, const QString &what) {
        auto s = new QDoubleSpinBox(editor);
        s->setObjectName(name);
        s->setRange(0.1, 600);
        s->setDecimals(1);
        s->setSingleStep(0.5);
        s->setSuffix(tr(" s"));
        s->setValue(value);
        s->setAccessibleName(what);
        return s;
    };
    timer_for = seconds("timer_for", 2, tr("On for how long"));
    timer_every = seconds("timer_every", 10, tr("Every how long"));
    timer_for->setToolTip(tr("How long the change stays on each time, in seconds"));
    timer_every->setToolTip(tr("How often it comes on, in seconds from the start of the run"));
    timer_row->addWidget(timer_check);
    timer_row->addWidget(timer_for);
    timer_row->addWidget(new QLabel(tr("every"), editor));
    timer_row->addWidget(timer_every);
    timer_row->addStretch(1);
    // Following the game (#110): on while one of its triggers is true.
    gate = new QComboBox(editor);
    gate->setObjectName("gate");
    gate->setAccessibleName(tr("The trigger the change follows"));
    gate->setToolTip(tr("When kept in the recipe: the change is on while something in the game is so, and the game's own code "
                        "is back when it isn't. Make such triggers on the Triggers page, or in the Script."));
    gate->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    gate->setMinimumContentsLength(18);
    connect(gate, &QComboBox::currentIndexChanged, this, &FunctionEditor::gateChanged);
    timer_row->addWidget(gate);
    editor_layout->addLayout(timer_row);

    auto apply_row = new QHBoxLayout;
    try_button = new QPushButton(ui::icon("eye"), tr("Try 5 s Ahead"), editor);
    try_button->setObjectName("try");
    try_button->setAutoDefault(false);
    try_button->setToolTip(tr("Plays this change 5 seconds ahead, unseen, and once without it, then says whether the "
                              "game kept running, froze or crashed. Your game doesn't change, and pauses for a moment."));
    apply_button = new QPushButton(ui::icon("bolt"), tr("Apply"), editor);
    apply_button->setObjectName("apply");
    apply_button->setAutoDefault(false);
    apply_button->setToolTip(tr("Change it at the next frame"));
    put_back_button = new QPushButton(ui::icon("arrow-back-up"), tr("Put Back"), editor);
    put_back_button->setObjectName("put_back");
    put_back_button->setAutoDefault(false);
    put_back_button->setToolTip(tr("The game's own instruction again, at the next frame"));
    hotkey = new QComboBox(editor);
    hotkey->setObjectName("hotkey");
    hotkey->setAccessibleName(tr("Button for the change"));
    hotkey->addItem(tr("No button"));
    for (int k = 1; k <= 9; k++)
        hotkey->addItem(tr("Button %1").arg(k));
    hotkey->setToolTip(tr("A button in the corruption panel (and on the remote page) that turns the change on, and off again"));
    ui::itemTips(hotkey, { tr("No button: it stays as Starts on says"),
                           tr("Button 1 in the panel or on the remote page"), tr("Button 2 in the panel or on the remote page"),
                           tr("Button 3 in the panel or on the remote page"), tr("Button 4 in the panel or on the remote page"),
                           tr("Button 5 in the panel or on the remote page"), tr("Button 6 in the panel or on the remote page"),
                           tr("Button 7 in the panel or on the remote page"), tr("Button 8 in the panel or on the remote page"),
                           tr("Button 9 in the panel or on the remote page") });

    start_on = new QCheckBox(tr("Starts on"), editor);
    start_on->setObjectName("start_on");
    start_on->setChecked(true);
    start_on->setToolTip(tr("On from the start of every run"));
    keep_button = new QPushButton(ui::icon("pin"), tr("Keep in Recipe"), editor);
    keep_button->setObjectName("keep");
    keep_button->setAutoDefault(false);
    keep_button->setToolTip(tr("Keep the change in the recipe, with its button, Starts on and timer"));
    forget_button = new QPushButton(ui::icon("pinned-off"), tr("Remove"), editor);
    forget_button->setObjectName("forget");
    forget_button->setAutoDefault(false);
    forget_button->setToolTip(tr("Take the change out of the recipe. The code stays as it is now."));
    apply_row->addWidget(try_button);
    apply_row->addWidget(apply_button);
    apply_row->addWidget(put_back_button);
    apply_row->addStretch(1);
    apply_row->addWidget(hotkey);
    apply_row->addWidget(start_on);
    apply_row->addWidget(keep_button);
    apply_row->addWidget(forget_button);
    editor_layout->addLayout(apply_row);
    layout->addWidget(editor);

    message = new ui::StatusLine(this);
    message->setObjectName("message");
    layout->addWidget(message);
    layout->addStretch(0);

    auto bottom = new QHBoxLayout;
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setObjectName("close");
    close_button->setToolTip(tr("Close the editor. What's kept in the recipe stays."));
    close_button->setAutoDefault(false);
    bottom->addStretch(1);
    bottom->addWidget(close_button);
    layout->addLayout(bottom);

    timer = new QTimer(this);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, this, &FunctionEditor::update);
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    connect(table, &QTableWidget::itemSelectionChanged, this, &FunctionEditor::selectionChanged);
    connect(try_button, &QPushButton::clicked, this, &FunctionEditor::tryAhead);
    connect(apply_button, &QPushButton::clicked, this, &FunctionEditor::apply);
    connect(lines_button, &QPushButton::clicked, this, &FunctionEditor::tryLines);
    // Another choice: the try shown was for the old one.
    connect(number, &QSpinBox::valueChanged, this, &FunctionEditor::forgetTry);
    connect(swap_math, &QCheckBox::toggled, this, &FunctionEditor::forgetTry);
    connect(write, &QComboBox::currentIndexChanged, this, &FunctionEditor::forgetTry);
    connect(branch, &QComboBox::currentIndexChanged, this, &FunctionEditor::forgetTry);
    connect(call, &QComboBox::currentIndexChanged, this, &FunctionEditor::forgetTry);
    connect(repeat, &QComboBox::currentIndexChanged, this, &FunctionEditor::forgetTry);
    connect(put_back_button, &QPushButton::clicked, this, &FunctionEditor::putBack);
    connect(keep_button, &QPushButton::clicked, this, &FunctionEditor::keep);
    connect(forget_button, &QPushButton::clicked, this, &FunctionEditor::forget);
    message->hide();
    refresh();
}

void FunctionEditor::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    timer->start();
}

void FunctionEditor::hideEvent(QHideEvent *event)
{
    timer->stop();
    if (std::exchange(lines_on, false) && source.triedEach().ask == lines_ask)
        source.stopTrying();
    QDialog::hideEvent(event);
}

bool FunctionEditor::pick(uint32_t at)
{
    for (int row = 0; row < table->rowCount(); row++)
        if (int i = optionAt(row); i >= 0 && options[size_t(i)].at == at && options[size_t(i)].kind != ChangeKind::Repeat)
        {
            table->selectRow(row);
            table->scrollToItem(table->item(row, Address), QAbstractItemView::PositionAtCenter);
            return true;
        }
    return false;
}

void FunctionEditor::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}

// The whole function's line and its first instruction's start at the same byte.
const Change *FunctionEditor::kept(const ChangeOption &o) const
{
    for (auto &c : function.changes)
        if (c.at == o.at && whole_function(c.kind) == whole_function(o.kind) && (o.kind != ChangeKind::Repeat || c.kind == o.kind))
            return &c;
    return nullptr;
}

void FunctionEditor::refresh()
{
    options = source.changeOptions(function.f.entry);
    feeds = source.changeFeeds(function.f.entry);
    {
        size_t rank = 0;
        auto all = source.functions(); // busiest first
        while (rank < all.size() && all[rank].f.entry != function.f.entry)
            rank++;
        bool busy = rank < all.size() && rank < kBusiestFragile;
        function_note->setVisible(busy);
        if (busy)
            function_note->setText(tr("This is the game's busiest function number %1. In tests, changes in its 16 "
                                      "busiest functions stopped the game about %2 in 100 times, against %3 in 100 "
                                      "further down the list: they run every frame, often the main loop itself. "
                                      "The Risk column is about each line; this is about the whole function.")
                                       .arg(rank + 1)
                                       .arg(kBusiestFailures)
                                       .arg(kOthersFailures));
        ui::setTone(function_note, ui::Tone::Warning);
    }
    if (feeds.size() != options.size())
        feeds.assign(options.size(), FeedReading{});
    // The whole function first (#97), or why it can't run twice.
    std::string why_not;
    int runs = source.runsNow(function.f.entry); // the place it has now, when it has one: another may not fit beside it
    for (auto &c : function.changes)
        if (runs < 2 && c.kind == ChangeKind::Repeat)
            runs = repeat_times(c);
    if (auto c = source.repeatChange(function.f.entry, std::clamp(runs, 2, kMaxRepeats), why_not))
    {
        ChangeOption all;
        all.at = c->at;
        all.address = function.address;
        all.length = uint8_t(c->value.size());
        all.opcode = c->was.empty() ? 0 : c->was[0];
        all.kind = ChangeKind::Repeat;
        all.text = tr("the whole function").toStdString();
        options.insert(options.begin(), all);
        feeds.insert(feeds.begin(), { Feed::WholeFunction, "everything it does to memory happens again" });
    }
    repeat_why = why_not.empty() ? QString() : tr("The whole function can't run twice: %1.").arg(QString::fromStdString(why_not));
    table->setSortingEnabled(false);
    for (auto &r : source.functions())
        if (r.f.entry == function.f.entry)
            function = r;
    table->setRowCount(int(options.size()));
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (size_t i = 0; i < options.size(); i++)
    {
        auto &o = options[i];
        auto set = [&](int col, const QString &text, bool mono) {
            auto *it = new KeyedItem(text, qint64(o.at) * 2 + (o.kind != ChangeKind::Repeat)); // the whole function first
            if (mono)
                it->setFont(fixed);
            table->setItem(int(i), col, it);
        };
        set(Address, cpu(o.address, o.at), true);
        set(InstructionCol, QString::fromStdString(o.text), true);
        set(Becomes, becomes(o), false);
        // What it means, for players who don't read assembly (#71).
        table->item(int(i), InstructionCol)->setToolTip(o.kind == ChangeKind::Repeat ? tr("All of its code, from its first instruction to its return")
                                                                                     : QString::fromStdString(explain_instruction(o.opcode, o.text)));
        table->item(int(i), Becomes)->setToolTip(QString::fromStdString(explain_change(o.kind)));
        set(Now, QString(), false);
        set(Tried, QString(), false);
        table->item(int(i), Address)->setData(Qt::UserRole, int(i)); // the option, however the rows are sorted
        auto risk = risk_of(feeds[i].feed);
        auto *r = new KeyedItem(risk_word(risk) + " · " + feed_words(feeds[i].feed), (qint64(risk) << 32) | o.at);
        r->setForeground(ui::toneColor(risk_tone(risk), table->palette()));
        r->setToolTip(risk_story(feeds[i]));
        table->setItem(int(i), RiskCol, r);
    }
    table->setSortingEnabled(true);
    bool any = !options.empty();
    table->setVisible(any);
    empty_label->setVisible(!any);
    update();
    selectionChanged();
}

void FunctionEditor::update()
{
    bool here = false;
    for (auto &r : source.functions())
        if (r.f.entry == function.f.entry)
        {
            function.changes = r.changes;
            function.stand_in = r.stand_in;
            here = true;
        }
    if (!here) // code nobody calls isn't in the list (#112)
        if (auto f = source.functionAt(function.f.entry); f && f->f.entry == function.f.entry)
        {
            function.changes = f->changes;
            here = true;
        }
    // Another game was opened: these lines are the last one's code.
    if (!here || std::any_of(options.begin(), options.end(),
                             [&](auto &o) { return source.romClean(o.at, 1) != std::vector<uint8_t>{ o.opcode }; }))
    {
        options.clear();
        close();
        return;
    }
    if (function.stand_in)
        repeat_note->setText(tr("Another function runs in its place now, so changes in here do nothing until you put it back (Stand In\u2026 on the Functions page)."));
    repeat_note->setVisible(function.stand_in || !repeat_why.isEmpty());
    if (!function.stand_in)
        repeat_note->setText(repeat_why);
    int runs = source.runsNow(function.f.entry);
    uint32_t jump_end = 0; // while it runs again, its first bytes are a jump
    for (auto &o : options)
        if (o.kind == ChangeKind::Repeat && runs > 1)
            jump_end = o.at + o.length;
    for (int row = 0; row < table->rowCount(); row++)
    {
        int i = optionAt(row);
        if (i < 0)
            continue;
        auto &o = options[size_t(i)];
        auto now = source.romNow(o.at, o.length);
        auto clean = source.romClean(o.at, o.length);
        QStringList parts;
        if (o.kind == ChangeKind::Repeat)
        {
            if (runs > 1)
                parts << tr("runs %1 times").arg(runs);
        }
        else if (function.stand_in && now != clean)
            parts << tr("doesn't run now");
        else if (o.at < jump_end)
            parts << tr("moved, still runs");
        else if (now != clean)
            parts << tr("now %1").arg(text_of(o, now));
        if (auto *k = kept(o))
            parts << (k->hotkey ? tr("kept, button %1").arg(k->hotkey) : tr("kept")) +
                         (!k->gate.empty() ? tr(", on while %1").arg(ui::gateText(k->gate)) : k->after ? tr(", goes in after %1 s").arg(k->after / 60.0, 0, 'f', 1) : k->start_on ? tr(", starts on") : QString()) +
                         (k->every ? tr(", on %1 s every %2 s").arg(k->for_frames / 60.0).arg(k->every / 60.0) : QString());
        if (auto *it = table->item(row, Now); it && it->text() != parts.join(" · "))
            it->setText(parts.join(" · "));
    }
    updateLines();
    not_running->setVisible(!source.running());
    try_button->setEnabled(!try_after && source.running());
    if (try_after)
        if (auto t = source.lastTry(); t && t->id > *try_after)
        {
            try_after.reset();
            try_button->setEnabled(source.running());
            showTry(*t);
        }
}

const FunctionEditor::LineResult *FunctionEditor::best(const ChangeOption &o) const
{
    auto it = o.kind == ChangeKind::Repeat ? line_results.end() : line_results.find(o.at);
    if (it == line_results.end() || it->second.empty())
        return nullptr;
    return &*std::max_element(it->second.begin(), it->second.end(),
                              [](const LineResult &a, const LineResult &b) { return tells_more(*b.effect, *a.effect); });
}

void FunctionEditor::tryLines()
{
    lines_asked.clear();
    lines_at.clear();
    std::vector<FunctionToTry> patches;
    for (auto &t : line_tries(options))
    {
        auto &o = options[t.option];
        if (source.romNow(o.at, o.length) != source.romClean(o.at, o.length))
            continue; // changed now: the answer would be about that
        patches.push_back({ o.at, t.bytes });
        lines_at.push_back(o.at);
        lines_asked.push_back(std::move(t));
    }
    if (patches.empty())
        return say(tr("There's nothing to try: every line is changed now, or none can be."), int(ui::Tone::Warning));
    lines_seen = source.triedEach().looks;
    if (auto err = source.tryEach(std::move(patches)); !err.empty())
        return say(tr("They can't be tried: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    lines_on = true;
    lines_ask = source.triedEach().ask;
    lines_taken = 0;
    line_results.clear();
    for (int row = 0; row < table->rowCount(); row++)
        if (auto *it = table->item(row, Tried))
            it->setText({}), it->setToolTip({});
    table->setColumnHidden(Tried, false);
    say(tr("Trying each line. Keep playing."));
    timer->start();
    updateLines();
}

void FunctionEditor::updateLines()
{
    if (!lines_on)
        return;
    auto t = source.triedEach();
    if (t.ask != lines_ask) // another window is trying things now: what was found stays
    {
        lines_on = false;
        lines_button->setEnabled(true);
        lines_button->setText(tr("What Does Each Line Do?"));
        return;
    }
    lines_button->setEnabled(!t.looking);
    lines_button->setText(t.looking ? tr("Trying %1 of %2\u2026").arg(std::min(t.found.size() + 1, t.of)).arg(t.of) : tr("What Does Each Line Do?"));
    bool more = lines_taken < t.found.size();
    for (; lines_taken < std::min(t.found.size(), lines_asked.size()); lines_taken++)
        line_results[lines_at[lines_taken]].push_back({ lines_asked[lines_taken], t.found[lines_taken] });
    if (more)
    {
        table->setSortingEnabled(false); // the rows stay where they are while they fill
        for (int row = 0; row < table->rowCount(); row++)
        {
            int i = optionAt(row);
            auto *b = i >= 0 ? best(options[size_t(i)]) : nullptr;
            if (!b)
                continue;
            auto &o = options[size_t(i)];
            QStringList all;
            for (auto &r : line_results[o.at])
                all << tr("%1: %2").arg(text_of(o, r.what.bytes), effect_short(*r.effect));
            // The most first at the first click; what tells nothing last.
            qint64 rank = b->effect->kind == FunctionEffect::Shows   ? -qint64(b->effect->apart * 1e6) - 4
                          : b->effect->kind == FunctionEffect::Sound ? -3
                          : b->effect->kind == FunctionEffect::Freezes ? -2
                          : b->effect->kind == FunctionEffect::Crashes ? -1
                                                                       : 0;
            auto *item = new KeyedItem(effect_short(*b->effect), rank);
            item->setToolTip(all.join("\n"));
            if (!shows_and_goes_on(*b->effect))
                item->setForeground(ui::toneColor(ui::Tone::Secondary, table->palette()));
            table->setItem(row, Tried, item);
        }
        auto header = table->horizontalHeader();
        if (header->sortIndicatorSection() == Tried)
            header->setSortIndicator(Address, Qt::AscendingOrder);
        table->setSortingEnabled(true);
    }
    if (t.looking)
        return;
    lines_on = false;
    if (t.looks == lines_seen)
        return message->hide(); // stopped
    if (!t.news.empty())
        return say(QString::fromStdString(t.news), int(ui::Tone::Warning));
    size_t showing = 0;
    for (auto &[at, results] : line_results)
        showing += std::any_of(results.begin(), results.end(), [](const LineResult &r) { return shows_and_goes_on(*r.effect); });
    say(tr("Tried %1 lines, %2 ways in all. %3 of them do something you can see or hear, and the game goes on: click Tried to sort by it.")
            .arg(line_results.size())
            .arg(lines_taken)
            .arg(showing),
        int(ui::Tone::Ok));
    if (choices() == choices_filled)
        selectionChanged(); // the pictures and the choice of the line picked now
    else if (int row = selectedRow(); row >= 0)
        showLine(options[size_t(row)]); // you're changing something there: only the pictures
}

void FunctionEditor::tryAhead()
{
    QString why;
    auto c = wanted(why);
    if (!c)
        return say(tr("Nothing to try: %1.").arg(why), int(ui::Tone::Warning));
    auto before = source.lastTry();
    auto err = source.tryChange(*c);
    if (!err.empty())
        return say(tr("Couldn't try it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    try_after = before ? before->id : 0;
    try_shown = *c;
    try_button->setEnabled(false);
    try_line->setMessage(tr("Trying it 5 s ahead… (it runs while the game runs)"), ui::Tone::Secondary);
    try_line->show();
    timer->start(); // the answer comes at the next frame
    QTimer::singleShot(100, this, &FunctionEditor::update);
}

void FunctionEditor::showTry(const TriedChange &t)
{
    QString why;
    auto c = wanted(why);
    if (!c || c->at != t.change.at || c->value != t.change.value || c->stub != t.change.stub)
    {
        try_line->hide(); // another line or choice since: not this one's answer
        try_shown.reset();
        return;
    }
    using K = TryResult::Kind;
    auto tone = t.result.kind == K::Froze || t.result.kind == K::Crashed ? ui::Tone::Error
                : t.result.kind == K::Running                            ? ui::Tone::Ok
                : t.result.kind == K::Failed                             ? ui::Tone::Warning
                                                                         : ui::Tone::Normal;
    QString text = tr("Tried 5 s ahead: %1").arg(QString::fromStdString(t.result.text));
    if (t.result.kind == K::Running)
        text += tr(" That's for this moment of the game; later, or somewhere else, it may do more.");
    try_line->setMessage(text, tone);
    try_line->show();
    try_shown = t.change;
}

void FunctionEditor::forgetTry()
{
    if (try_after)
        return; // the answer decides when it comes
    QString why;
    auto c = wanted(why);
    if (try_shown && c && c->at == try_shown->at && c->value == try_shown->value && c->stub == try_shown->stub)
        return; // still the choice it answers for
    try_line->hide();
    try_shown.reset();
}

int FunctionEditor::optionAt(int row) const
{
    auto *it = table->item(row, Address);
    if (!it)
        return -1;
    int i = it->data(Qt::UserRole).toInt();
    return i >= 0 && size_t(i) < options.size() ? i : -1;
}

int FunctionEditor::selectedRow() const
{
    auto rows = table->selectionModel() ? table->selectionModel()->selectedRows() : QModelIndexList{};
    if (rows.isEmpty())
        return -1;
    return optionAt(rows.front().row());
}

void FunctionEditor::selectionChanged()
{
    int row = selectedRow();
    editor->setVisible(row >= 0);
    if (row < 0)
        return;
    auto &o = options[size_t(row)];
    auto *k = kept(o);
    risk_note->setText(risk_story(feeds[size_t(row)]));
    forgetTry();
    switch (o.kind)
    {
    case ChangeKind::Number: {
        pages->setCurrentIndex(NumberPage);
        number->setRange(0, o.width == 2 ? 0xFFFF : 0xFF);
        uint32_t value = o.value;
        if (k && k->value.size() >= size_t(1 + o.width))
            value = k->value[1] | (o.width == 2 ? k->value[2] << 8 : 0);
        number->setValue(int(value));
        swap_math->setVisible(o.other != 0);
        swap_math->setText(tr("and make it %1").arg(mnemonic(o.other)));
        swap_math->setChecked(k && !k->value.empty() && k->value[0] == o.other);
        break;
    }
    case ChangeKind::Branch:
        pages->setCurrentIndex(BranchPage);
        branch->clear();
        branch->addItem(tr("The opposite: %1").arg(mnemonic(flipped_branch(o.opcode))), int(BranchTo::Opposite));
        branch->addItem(tr("Always (BRA)"), int(BranchTo::Always));
        branch->addItem(tr("Never (two NOPs)"), int(BranchTo::Never));
        ui::itemTips(branch, { tr("It goes the other way each time: what happened doesn't, what didn't does"),
                               tr("It always goes the jumping way, whatever the game checked"),
                               tr("It never jumps: the code just carries on below") });
        if (k && !k->value.empty())
            branch->setCurrentIndex(k->value[0] == 0x80 ? 1 : k->value[0] == 0xEA ? 2 : 0);
        break;
    case ChangeKind::Math:
    case ChangeKind::Store:
        pages->setCurrentIndex(MathPage);
        math_label->setText(o.kind == ChangeKind::Store ? tr("%1 writes to memory.").arg(QString::fromStdString(o.text))
                                                        : tr("%1 becomes %2: the sum goes the other way.")
                                                              .arg(QString::fromStdString(o.text), mnemonic(o.other)));
        write->clear();
        write_row->setVisible(writes_memory(o));
        if (o.kind == ChangeKind::Math)
        {
            write->addItem(tr("The other way: %1").arg(mnemonic(o.other)), int(o.other));
            write->setItemData(0, tr("What grew shrinks, what shrank grows"), Qt::ToolTipRole);
        }
        if (writes_memory(o))
        {
            write->addItem(tr("Not at all"), kNoWrite);
            write->setItemData(write->count() - 1, tr("The memory keeps what it held: whatever this line moves, counts or remembers stands still"), Qt::ToolTipRole);
            for (auto op : store_partners(o.opcode))
            {
                bool zero = mnemonic(op) == "STZ";
                write->addItem(zero ? tr("Write zero (STZ)") : tr("Write register %1 instead (%2)").arg(mnemonic(op).last(1), mnemonic(op)), int(op));
                write->setItemData(write->count() - 1, zero ? tr("Zero is written there, whatever it was going to be")
                                                            : tr("What the processor has in %1 just then is written there: often a place in a list, or left over from before")
                                                                  .arg(mnemonic(op).last(1)), Qt::ToolTipRole);
            }
            if (k && !k->value.empty())
                write->setCurrentIndex(std::max(0, write->findData(int(k->value[0]))));
        }
        break;
    case ChangeKind::StandIn: break;
    case ChangeKind::Repeat:
        pages->setCurrentIndex(RepeatPage);
        repeat->setCurrentIndex(std::clamp((k ? repeat_times(*k) : source.runsNow(function.f.entry)) - 2, 0, kMaxRepeats - 2));
        break;
    case ChangeKind::Skip:
    case ChangeKind::Redirect: {
        pages->setCurrentIndex(CallPage);
        call->clear();
        callable.clear();
        call->addItem(tr("Skip the call"));
        for (auto &r : source.functions())
        {
            if (r.f.entry == function.f.entry || (o.target && r.f.entry == *o.target) || r.f.type != o.call)
                continue;
            if (o.call == CallType::Near && (!r.address || !o.address || (*r.address >> 16) != (*o.address >> 16)))
                continue; // a JSR stays in its bank
            callable.push_back(r);
            call->addItem(tr("Call %1 instead").arg(function_label(r)));
            if (callable.size() >= 200)
                break;
        }
        kept_call.clear();
        if (k && k->kind == ChangeKind::Redirect && k->value.size() >= 3)
        {
            for (size_t i = 0; i < callable.size(); i++)
                if (auto bytes = source.redirectBytes(o, callable[i].f.entry); bytes && *bytes == k->value)
                    call->setCurrentIndex(int(i) + 1);
            if (call->currentIndex() <= 0) // a function not in the list here (someone else's recipe): it stays
            {
                kept_call = k->value;
                call->addItem(tr("As the recipe has it: %1").arg(text_of(o, k->value)));
                call->setCurrentIndex(call->count() - 1);
            }
        }
        {
            QStringList tips{ tr("Nothing is called from here") };
            for (int i = 1; i < call->count(); i++)
                tips << (size_t(i) <= callable.size() ? tr("This function runs from here instead of the game's")
                                                      : tr("The function the recipe already calls here instead; it isn't in your list yet"));
            ui::itemTips(call, tips);
        }
        break;
    }
    }
    // What it was tried with, ready to apply (#108); a kept change keeps its own.
    auto *b = best(o);
    if (b && !k && b->effect->kind != FunctionEffect::Nothing && o.kind == ChangeKind::Number && b->what.bytes.size() >= size_t(1 + o.width))
    {
        number->setValue(b->what.bytes[1] | (o.width == 2 ? b->what.bytes[2] << 8 : 0));
        swap_math->setChecked(b->what.kind == ChangeKind::Math);
    }
    if (b && !k && b->effect->kind != FunctionEffect::Nothing && writes_memory(o) && !b->what.bytes.empty())
        write->setCurrentIndex(std::max(0, write->findData(int(b->what.bytes[0]))));
    showLine(o);
    hotkey->setCurrentIndex(k ? k->hotkey : 0);
    start_on->setChecked(!k || k->start_on);
    {
        QSignalBlocker quiet(gate);
        gate->clear();
        gate->addItem(tr("Follows no trigger"), QString());
        gate->setItemData(0, tr("Only you, its button, Starts on and the timer turn it on"), Qt::ToolTipRole);
        ui::addTriggers(gate, source.triggers(), k ? ui::gateKey(k->gate) : QString(),
                        { tr("On while %1"), tr("On while not %1"), tr("On in frames where %1"),
                          tr("On in frames where it is not so that %1"),
                          tr("The change follows a trigger this game doesn't have: it never comes on. Make it on the Triggers "
                             "page or in the script, or pick another.") });
    }
    timer_check->setChecked(k && k->every);
    if (k && k->every)
    {
        timer_for->setValue(k->for_frames / 60.0);
        timer_every->setValue(k->every / 60.0);
    }
    forget_button->setEnabled(k != nullptr);
    gateChanged();
    choices_filled = choices();
}

// A change that follows a trigger has no start and no timer of its own.
void FunctionEditor::gateChanged()
{
    bool own = ui::gateOf(gate).empty();
    for (QWidget *w : std::initializer_list<QWidget *>{ start_on, timer_check, timer_for, timer_every })
        w->setEnabled(own);
}

void FunctionEditor::showLine(const ChangeOption &o)
{
    auto *b = best(o);
    line_view->setEffect(b ? b->effect : nullptr,
                         b ? tr("Tried with <b>%1</b>. ").arg(text_of(o, b->what.bytes).toHtmlEscaped()) : QString());
}

std::vector<double> FunctionEditor::choices() const
{
    return { double(selectedRow() < 0 ? -1 : options[size_t(selectedRow())].at), double(number->value()), double(swap_math->isChecked()),
             double(branch->currentIndex()), double(write->currentIndex()), double(call->currentIndex()), double(repeat->currentIndex()), double(hotkey->currentIndex()),
             double(start_on->isChecked()), double(timer_check->isChecked()), timer_for->value(), timer_every->value(),
             double(gate->currentIndex()) };
}

std::optional<Change> FunctionEditor::wanted(QString &why) const
{
    int row = selectedRow();
    if (row < 0)
        return std::nullopt;
    auto &o = options[size_t(row)];
    ChangeKind kind = o.kind;
    std::vector<uint8_t> value;
    Change c;
    switch (o.kind)
    {
    case ChangeKind::StandIn: break;
    case ChangeKind::Repeat: {
        std::string why_not;
        auto again = source.repeatChange(function.f.entry, repeat->currentData().toInt(), why_not);
        if (!again)
        {
            why = QString::fromStdString(why_not);
            return std::nullopt;
        }
        c = *again;
        value = c.value;
        break;
    }
    case ChangeKind::Number:
        value = number_bytes(o, uint32_t(number->value()));
        if (swap_math->isVisible() && swap_math->isChecked())
            value[0] = o.other;
        break;
    case ChangeKind::Branch:
        value = branch_bytes(o, BranchTo(branch->currentData().toInt()));
        break;
    case ChangeKind::Math:
    case ChangeKind::Store:
        if (!writes_memory(o))
            value = math_bytes(o);
        else if (int op = write->currentData().toInt(); op == kNoWrite)
        {
            kind = ChangeKind::Store;
            value = no_write_bytes(o);
        }
        else
            value = o.kind == ChangeKind::Math ? math_bytes(o) : store_bytes(o, uint8_t(op));
        break;
    case ChangeKind::Skip:
    case ChangeKind::Redirect:
        if (call->currentIndex() <= 0)
        {
            kind = ChangeKind::Skip;
            value = skip_bytes(o);
        }
        else if (size_t(call->currentIndex()) > callable.size())
        {
            kind = ChangeKind::Redirect;
            value = kept_call;
        }
        else
        {
            auto bytes = source.redirectBytes(o, callable[size_t(call->currentIndex() - 1)].f.entry);
            if (!bytes)
            {
                why = tr("a call can't go there");
                return std::nullopt;
            }
            kind = ChangeKind::Redirect;
            value = *bytes;
        }
        break;
    }
    c.function = function.f.entry;
    c.at = o.at;
    c.kind = kind;
    c.was = source.romClean(o.at, value.size());
    c.value = value;
    if (c.was.size() != c.value.size())
    {
        why = tr("it runs past the end of the ROM");
        return std::nullopt;
    }
    if (c.value == c.was)
    {
        why = tr("that's what the game has there already");
        return std::nullopt;
    }
    c.hotkey = hotkey->currentIndex();
    c.gate = ui::gateOf(gate);
    c.start_on = !c.gate.empty() || start_on->isChecked();
    if (c.gate.empty() && timer_check->isChecked())
    {
        c.every = uint32_t(std::lround(timer_every->value() * 60));
        c.for_frames = uint32_t(std::lround(timer_for->value() * 60));
        if (c.for_frames >= c.every)
        {
            why = tr("the timer's on time has to be shorter than its cycle");
            return std::nullopt;
        }
    }
    // One that goes in later still does, whatever else is changed about it (#124).
    if (auto *k = kept(o); k && c.start_on && c.gate.empty() && !c.every)
        c.after = k->after;
    c.note = function.label;
    return c;
}

void FunctionEditor::apply()
{
    QString why;
    auto c = wanted(why);
    if (!c)
        return say(tr("Nothing to apply: %1.").arg(why), int(ui::Tone::Warning));
    auto err = source.applyChange(*c, true);
    if (!err.empty())
        return say(tr("Couldn't change it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    say(tr("Changed at the next frame. Watch the game; Put Back undoes it, Keep in Recipe keeps it."), int(ui::Tone::Ok));
    update();
}

void FunctionEditor::putBack()
{
    int row = selectedRow();
    if (row < 0)
        return;
    auto &o = options[size_t(row)];
    Change c;
    c.function = function.f.entry;
    c.at = o.at;
    c.was = source.romClean(o.at, o.length);
    c.value = source.romNow(o.at, o.length);
    c.kind = o.kind;
    if (c.value == c.was)
        return say(tr("It's the game's own instruction already."));
    auto err = source.applyChange(c, false);
    if (!err.empty())
        return say(tr("Couldn't put it back: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    say(tr("Put back at the next frame."));
    update();
}

void FunctionEditor::keep()
{
    QString why;
    auto c = wanted(why);
    if (!c)
        return say(tr("Nothing to keep: %1.").arg(why), int(ui::Tone::Warning));
    auto err = source.keepChange(*c);
    if (!err.empty())
        return say(tr("Couldn't keep it: %1").arg(QString::fromStdString(err)), int(ui::Tone::Error));
    say(c->hotkey ? tr("Kept in the recipe on button %1. Save the recipe to keep it.").arg(c->hotkey)
                  : tr("Kept in the recipe. Save the recipe to keep it."),
        int(ui::Tone::Ok));
    update();
    selectionChanged();
}

void FunctionEditor::forget()
{
    int row = selectedRow();
    if (row < 0)
        return;
    source.forgetChange(options[size_t(row)].at);
    say(tr("Removed from the recipe. The code stays as it is now."));
    update();
    selectionChanged();
}
