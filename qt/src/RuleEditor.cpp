#include "RuleEditor.hpp"
#include "TriggerChoices.hpp"
#include "RuleTryer.hpp"
#include "corrupt/rule_trial.h"
#include "UiKit.hpp"
#include "corrupt/chips.h"
#include "corrupt/rule_text.h"
#include "corrupt/typed_place.h"

#include <QCheckBox>
#include <QComboBox>
#include <QStandardItemModel>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>

#include <cmath>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QLocale>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <climits>
#include <utility>

using namespace corrupt;

// One page at a time, and as tall as that one. A QStackedWidget is as tall as its tallest page
// (any with text that wraps), which left a gap under every short one.
class PageStack : public QWidget
{
  public:
    explicit PageStack(QWidget *parent) : QWidget(parent)
    {
        auto column = new QVBoxLayout(this);
        column->setContentsMargins(0, 0, 0, 0);
    }
    void addWidget(QWidget *page)
    {
        page->setVisible(pages.empty());
        layout()->addWidget(page);
        pages.push_back(page);
    }
    void setCurrentIndex(int index)
    {
        if (index < 0 || index >= int(pages.size()) || index == current)
            return;
        pages[size_t(current)]->hide();
        current = index;
        pages[size_t(current)]->show();
    }
    int currentIndex() const { return current; }

  private:
    std::vector<QWidget *> pages;
    int current = 0;
};

namespace
{

constexpr OpType kOps[] = { OpType::Random, OpType::Add,   OpType::Bitflip, OpType::Swap,   OpType::Copy,
                            OpType::Follow, OpType::Freeze, OpType::Shuffle, OpType::Shift,  OpType::Flip,   OpType::Levels,
                            OpType::Filter, OpType::Stamp,   OpType::Fill,    OpType::Echo,    OpType::OpcodeSwap,
                            OpType::BranchFlip, OpType::NopOut, OpType::PointerSwap, OpType::Kill,
                            OpType::ScriptSwap, OpType::ScriptNudge, OpType::WordSwap, OpType::StateJump };
constexpr TriggerType kTriggers[] = { TriggerType::EveryFrames, TriggerType::ChancePerFrame,
                                      TriggerType::OnceAtFrame, TriggerType::Hotkey, TriggerType::Note, TriggerType::AtLoad,
                                      TriggerType::TurnsTrue }; // TurnsFalse is picked on its page

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

// Addresses as everywhere else: as many digits as the memory can need.
QString hexa(uint32_t v, Target t)
{
    return QString::fromStdString(hex_address(v, t));
}

QString hex2(uint8_t v)
{
    return QString("0x%1").arg(v, 2, 16, QChar('0')).toUpper().replace("0X", "0x");
}

QString op_label(OpType t)
{
    switch (t)
    {
    case OpType::Random: return QObject::tr("Random value");
    case OpType::Add: return QObject::tr("Add / subtract");
    case OpType::Bitflip: return QObject::tr("Flip bits");
    case OpType::Swap: return QObject::tr("Swap bytes");
    case OpType::Copy: return QObject::tr("Copy a block");
    case OpType::Freeze: return QObject::tr("Freeze");
    case OpType::Follow: return QObject::tr("Follow a value of the game");
    case OpType::Shuffle: return QObject::tr("Shuffle a window");
    case OpType::Shift: return QObject::tr("Shift the whole area");
    case OpType::Flip: return QObject::tr("Flip the whole area");
    case OpType::Levels: return QObject::tr("Levels: remap values");
    case OpType::Filter: return QObject::tr("Filter (blur, sharpen…)");
    case OpType::Stamp: return QObject::tr("Stamp another area onto it");
    case OpType::Fill: return QObject::tr("Fill with a value");
    case OpType::Echo: return QObject::tr("Time echo: back to a moment ago");
    case OpType::OpcodeSwap: return QObject::tr("Swap opcodes (same length)");
    case OpType::BranchFlip: return QObject::tr("Flip branches");
    case OpType::NopOut: return QObject::tr("NOP out instructions");
    case OpType::PointerSwap: return QObject::tr("Swap pointers in jump tables");
    case OpType::Kill: return QObject::tr("Turn functions off");
    case OpType::ScriptSwap: return QObject::tr("Swap script commands");
    case OpType::ScriptNudge: return QObject::tr("Nudge script arguments");
    case OpType::WordSwap: return QObject::tr("Change words of the game's text");
    case OpType::StateJump: return QObject::tr("Jump to another state");
    }
    return {};
}

// What each op does, for its entry's tooltip in What (UX-1): what happens to the game, then
// which memory it works on. Short lines: a plain tooltip doesn't wrap.
QString op_tip(OpType t)
{
    const QString any = QObject::tr("Works on any memory.");
    const QString area = QObject::tr("Works on any memory; best on graphics (vram, cgram, the ROM's pictures).");
    const QString code = QObject::tr("The ROM only: it picks code the app has seen run.");
    auto tip = [](const QString &what, const QString &where) { return what + "\n" + where; };
    switch (t)
    {
    case OpType::Random:
        return tip(QObject::tr("Puts a random value in each picked byte. The classic corruption: anything can happen."), any);
    case OpType::Add:
        return tip(QObject::tr("Adds a small random amount to each picked byte, so values drift instead of jumping.\n"
                               "-2..2 is a gentle nudge."),
                   any);
    case OpType::Bitflip:
        return tip(QObject::tr("Flips bits in each picked byte, or XORs it with a mask: flags switch on and off,\n"
                               "numbers jump."),
                   any);
    case OpType::Swap:
        return tip(QObject::tr("Each picked byte trades places with another one, random or the two you name."), any);
    case OpType::Copy:
        return tip(QObject::tr("Copies a block of bytes from somewhere else, in this memory or another, over the picked spot."),
                   any);
    case OpType::Freeze:
        return tip(QObject::tr("Holds each picked byte at one value so the game can't change it:\n"
                               "stuck timers, infinite health."),
                   any);
    case OpType::Follow:
        return tip(QObject::tr("Ties what you picked to a number in the game's memory: the picture leans as you run,\n"
                               "the music sinks with your health, an enemy steps when you step."),
                   QObject::tr("Works on any memory but the ROM. Find the number first on the Workshop's Find page."));
    case OpType::Shuffle:
        return tip(QObject::tr("Shuffles the bytes just after each picked address into a new order."), any);
    case OpType::Shift:
        return tip(QObject::tr("Slides the whole area across and down, like moving a picture. What falls off one edge\n"
                               "comes back on the other, or is filled."),
                   area);
    case OpType::Flip:
        return tip(QObject::tr("Mirrors the whole area: left to right, top to bottom, or both."), area);
    case OpType::Levels:
        return tip(QObject::tr("Remaps every value in the area, like an image editor's levels:\n"
                               "invert, posterize, threshold, gamma or contrast."),
                   area);
    case OpType::Filter:
        return tip(QObject::tr("Runs a 3x3 filter over the area's rows: blur, sharpen, median, emboss, edges."), area);
    case OpType::Stamp:
        return tip(QObject::tr("Copies another area of the same size on top of this one."), area);
    case OpType::Fill:
        return tip(QObject::tr("Sets every byte of the area to one value."), area);
    case OpType::Echo:
        return tip(QObject::tr("Sets the whole area back to what it held a moment ago: sprites lag behind,\n"
                               "colours of the last room come back, a position rubber-bands."),
                   QObject::tr("Works on memory the game itself changes: not rom, picture or sound."));
    case OpType::OpcodeSwap:
        return tip(QObject::tr("An instruction becomes another of the same size,\n"
                               "like add into subtract or store into clear."),
                   code);
    case OpType::BranchFlip:
        return tip(QObject::tr("An \"if\" in the code goes the other way: doors that never open, enemies that never die.\n"
                               "The gentlest of the code changes."),
                   code);
    case OpType::NopOut:
        return tip(QObject::tr("An instruction does nothing at all: a sound, a check or a calculation\n"
                               "that just doesn't happen."),
                   code);
    case OpType::PointerSwap:
        return tip(QObject::tr("An entry of a jump table gets another routine the same code jumped to:\n"
                               "an enemy runs another enemy's behaviour, a menu opens the wrong screen."),
                   code);
    case OpType::Kill:
        return tip(QObject::tr("Turns random busy functions of the game off when it fires.\n"
                               "Back on after puts each one back after a while."),
                   code);
    case OpType::ScriptSwap:
        return tip(QObject::tr("A script command becomes another of the same engine and length:\n"
                               "another dialogue, another move, the story takes a wrong turn."),
                   code);
    case OpType::ScriptNudge:
        return tip(QObject::tr("A script command stays, one of its numbers changes a little:\n"
                               "another dialogue, map, character or position."),
                   code);
    case OpType::WordSwap:
        return tip(QObject::tr("What people say, names of items, menus: a word becomes another of the game's words,\n"
                               "gets its letters mixed up, or becomes one you type."),
                   QObject::tr("The ROM only, in games whose text the app can read (English)."));
    case OpType::StateJump:
        return tip(QObject::tr("The game does another of its own things at the wrong time:\n"
                               "a byte that picks its routine gets another value it has held."),
                   QObject::tr("Works on work RAM only, in the places the game was seen picking by."));
    }
    return {};
}

// Ops that work on the game's code, which only the ROM has (#69).
constexpr bool rom_only(OpType t)
{
    return is_code_op(t) || is_jump_op(t) || is_function_op(t) || is_script_op(t) || is_word_op(t);
}

// The one memory an op works on, if only one.
constexpr std::optional<Target> only_memory(OpType t)
{
    return rom_only(t) ? std::optional(Target::ROM) : is_state_op(t) ? std::optional(Target::WRAM) : std::nullopt;
}

constexpr bool works_anywhere(OpType t)
{
    return !only_memory(t) && t != OpType::Echo && t != OpType::Follow;
}

bool works_on(OpType t, Target target)
{
    if (t == OpType::Echo)
        return echo_suits(target);
    if (t == OpType::Follow)
        return !is_code_memory(target);
    auto only = only_memory(t);
    return !only || *only == target;
}

// Each op's page in op_pages: kOps order (the combo has headings between them).
int page_index(OpType t)
{
    for (int i = 0; i < int(std::size(kOps)); i++)
        if (kOps[i] == t)
            return i;
    return 0;
}

QString jumpNotFound(uint32_t site)
{
    return QObject::tr("The jump at ROM 0x%1 (not found in this game yet)").arg(site, 6, 16, QChar('0'));
}

QString trigger_label(TriggerType t)
{
    switch (t)
    {
    case TriggerType::EveryFrames: return QObject::tr("Every N frames");
    case TriggerType::ChancePerFrame: return QObject::tr("Chance per frame");
    case TriggerType::OnceAtFrame: return QObject::tr("Once, at a frame");
    case TriggerType::Hotkey: return QObject::tr("When I press a button");
    case TriggerType::Note: return QObject::tr("On a note");
    case TriggerType::AtLoad: return QObject::tr("Once, when the run starts (classic ROM)");
    case TriggerType::TurnsTrue:
    case TriggerType::TurnsFalse: return QObject::tr("Once, each time a trigger turns true or false");
    }
    return {};
}

QComboBox *combo(QWidget *parent, const char *name)
{
    auto c = new QComboBox(parent);
    c->setObjectName(name);
    ui::ownPopup(c); // several hide what doesn't fit the memory
    return c;
}

QSpinBox *spin(QWidget *parent, const char *name, int lo, int hi)
{
    auto s = new QSpinBox(parent);
    s->setObjectName(name);
    s->setRange(lo, hi);
    return s;
}

QLineEdit *line(QWidget *parent, const char *name, const QString &placeholder = {})
{
    auto e = new QLineEdit(parent);
    e->setObjectName(name);
    e->setPlaceholderText(placeholder);
    return e;
}

} // namespace

QString targetTip(Target t)
{
    switch (t)
    {
    case Target::WRAM: return QObject::tr("The game's working memory: positions, health, timers, what's on screen now.\nThe usual place to start.");
    case Target::SRAM: return QObject::tr("The cartridge's battery save. Changes here can ruin a save file: the app keeps backups.");
    case Target::VRAM: return QObject::tr("The graphics chip's memory: tiles and the maps of the backgrounds.\nChanges show at once.");
    case Target::OAM: return QObject::tr("The sprite table: where each sprite is, its tile and colours.");
    case Target::CGRAM: return QObject::tr("The palette: every colour on screen.");
    case Target::ARAM:
        return QObject::tr("The sound processor's memory: its program, songs and samples.\nA change here can stop the "
                           "music for good. To bend what you hear safely, use sound.");
    case Target::ROM: return QObject::tr("The game itself: code, data and graphics.\nThe app keeps the original and can put it back.");
    case Target::PICTURE:
        return QObject::tr("What the game tells the picture chip: where the picture is, which mode, which layers show.\n"
                           "51 settings, each one byte; 0 leaves a setting as the game set it, and what a rule writes "
                           "stays until something writes again.\nUsed only while a frame is drawn: the game never "
                           "reads it back, so nothing here can crash it.");
    case Target::SOUND:
        return QObject::tr("What you hear: pitch, echo, each of the eight voices, muffled, backwards and more.\n"
                           "41 settings, each one byte; 0 leaves a setting as the game set it, and what a rule writes "
                           "stays until something writes again.\nA second sound chip plays them beside the game's own, "
                           "so the game never notices and nothing here can crash it.");
    case Target::CPU:
        return QObject::tr("What the processor gets wrong: in some places the game's sums, comparisons, counting or products come out a bit off, always in the same ones.\n"
                           "9 settings, each one byte; not a byte of the game is changed.\nThis is the game running, so it can crash: the guard takes it back and other places go wrong instead.");
    }
    return {};
}

QString targetLabel(Target t)
{
    switch (t)
    {
    case Target::WRAM: return QObject::tr("wram (work RAM)");
    case Target::SRAM: return QObject::tr("sram (save RAM)");
    case Target::VRAM: return QObject::tr("vram (graphics)");
    case Target::OAM: return QObject::tr("oam (sprites)");
    case Target::CGRAM: return QObject::tr("cgram (palette)");
    case Target::ARAM: return QObject::tr("aram (sound RAM: songs, samples)");
    case Target::ROM: return QObject::tr("rom (the game)");
    case Target::PICTURE: return QObject::tr("picture (what you see)");
    case Target::SOUND: return QObject::tr("sound (what you hear)");
    case Target::CPU: return QObject::tr("cpu (how it counts)");
    }
    return {};
}

std::vector<OpGroup> opGroups()
{
    std::vector<OpGroup> groups;
    for (auto t : kOps)
    {
        if (t == OpType::Random)
            groups.push_back({ QObject::tr("Bytes"),
                               QObject::tr("Change single bytes, picked where the rule says. Works on any memory."), {} });
        else if (t == OpType::Shift)
            groups.push_back({ QObject::tr("Areas, like a picture"),
                               QObject::tr("Change the whole area at once, as if it were a picture.\n"
                                           "Best on graphics; draw the area in the Memory page's Pixels view."),
                               {} });
        else if (t == OpType::OpcodeSwap)
            groups.push_back({ QObject::tr("Code: the ROM only"),
                               QObject::tr("Change the game's code so it does the wrong thing with its own parts.\n"
                                           "Only the ROM has code: choose rom under Where."),
                               {} });
        else if (t == OpType::WordSwap)
            groups.push_back({ QObject::tr("Text: the ROM only"),
                               QObject::tr("Change what the game says, without touching how it says it.\n"
                                           "Only the ROM has its text: choose rom under Where."),
                               {} });
        else if (t == OpType::StateJump)
            groups.push_back({ QObject::tr("States: work RAM only"),
                               QObject::tr("Change what the game is doing: its mode, an enemy's behaviour, a menu's screen.\n"
                                           "Only work RAM has these: choose wram under Where."),
                               {} });
        groups.back().ops.push_back(t);
    }
    return groups;
}

QString opLabel(OpType op)
{
    return op_label(op);
}

QString opTip(OpType op)
{
    return op_tip(op);
}

std::optional<Target> opMemory(OpType op)
{
    return only_memory(op);
}

bool opWorksOn(OpType op, Target target)
{
    return works_on(op, target);
}

static QString wholePlaceText(const Region &where)
{
    if (where.shape)
        return QObject::tr("%1 bytes in a shape, from %2 to %3")
            .arg(where.shape->bytes())
            .arg(hexa(where.first, where.target), hexa(where.last, where.target));
    if (where.rect)
        return QObject::tr("%1 × %2 at %3, in rows of %4")
            .arg(where.rect->width)
            .arg(where.rect->height)
            .arg(hexa(where.first, where.target))
            .arg(where.rect->row);
    return QObject::tr("%1 to %2 (%3)")
        .arg(hexa(where.first, where.target), hexa(where.last, where.target))
        .arg(where.length() == 1 ? QObject::tr("1 byte")
                                 : QObject::tr("%1 bytes").arg(QLocale().toString(qulonglong(where.length()))));
}

QString placeText(const Region &where)
{
    QString place = wholePlaceText(where);
    if (where.bits == 0xFF)
        return place;
    if (int b = single_bit(where.bits); b >= 0)
        return QObject::tr("%1, only bit %2").arg(place).arg(b);
    return QObject::tr("%1, only bits %2").arg(place, hex2(where.bits));
}

namespace
{

// On an Area entry: it is one of a chip's settings (#88, #93), not an area of the game. Which
// chip's: its Target, + 1. And on the headings between them.
constexpr int kChipRole = Qt::UserRole + 7;
constexpr int kHeadingRole = Qt::UserRole + 8;
// On an area of the game's or the recipe's: which memory it's in, its Target + 1 (UX-29).
constexpr int kMemoryRole = Qt::UserRole + 9;

// A line in a combo box that only says what the ones under it are.
void add_heading(QComboBox *c, const QString &text, const QString &tip)
{
    c->addItem(text);
    int row = c->count() - 1;
    c->setItemData(row, tip, Qt::ToolTipRole);
    c->setItemData(row, true, kHeadingRole);
    if (auto model = qobject_cast<QStandardItemModel *>(c->model()))
    {
        auto item = model->item(row);
        item->setFlags(Qt::ItemIsEnabled); // not selectable: a heading, in the normal colour (greyed reads as unavailable)
        QFont bold = item->font();
        bold.setBold(true);
        item->setFont(bold);
    }
}

void fill_targets(QComboBox *c)
{
    for (auto t : kAllTargets)
    {
        c->addItem(targetLabel(t), QString(target_name(t)));
        c->setItemData(c->count() - 1, targetTip(t), Qt::ToolTipRole);
    }
}

// UX-4: a memory this game doesn't have (save RAM on a cartridge without a battery) is left
// out of the list. The one a loaded rule is on stays, greyed, and says why.
void hide_missing_targets(QComboBox *c, const MemoryAccess &sizes)
{
    auto model = qobject_cast<QStandardItemModel *>(c->model());
    auto view = qobject_cast<QListView *>(c->view());
    bool any = false;
    for (auto t : kAllTargets)
        any = any || sizes.size(t) > 0;
    if (!model || !view || !any) // no game yet: nothing to go by
        return;
    for (auto t : kAllTargets)
    {
        if (sizes.size(t) > 0)
            continue;
        int row = c->findData(QString(target_name(t)));
        auto item = model->item(row);
        item->setEnabled(false);
        item->setToolTip(targetTip(t) + "\n\n" +
                         QObject::tr("Greyed: this game has no %1. Choose another memory.").arg(targetLabel(t)));
        view->setRowHidden(row, row != c->currentIndex());
    }
}

// Shows "5 %" rather than "5.0000 %", but keeps four decimals for values like 0.0625.
class CompactSpinBox : public QDoubleSpinBox
{
  public:
    using QDoubleSpinBox::QDoubleSpinBox;
    QString textFromValue(double value) const override
    {
        return locale().toString(value, 'g', 8);
    }
};

// Helper text: quieter than the controls, but not greyed out like something disabled.
QLabel *hint_label(const QString &text, QWidget *parent)
{
    auto label = new QLabel(text, parent);
    label->setWordWrap(true);
    ui::setTone(label, ui::Tone::Secondary);
    return label;
}

void select(QComboBox *c, const QString &data)
{
    int i = c->findData(data);
    if (i >= 0)
        c->setCurrentIndex(i);
}

Target target_of(const QComboBox *c)
{
    return parse_target(c->currentData().toString().toStdString()).value_or(Target::WRAM);
}

// Parses a field; on failure records "<what>: ..." in `error` (first error wins).
std::optional<int64_t> number(const QLineEdit *e, const char *what, int64_t lo, int64_t hi, QString &error)
{
    auto n = parse_number(e->text().toStdString());
    if (!n)
    {
        if (error.isEmpty())
            error = QObject::tr("%1: \"%2\" is not a number").arg(what, e->text().trimmed());
        return std::nullopt;
    }
    if (*n < lo || *n > hi)
    {
        if (error.isEmpty())
            error = QObject::tr("%1: must be within %2..%3").arg(what).arg(lo).arg(hi);
        return std::nullopt;
    }
    return n;
}

std::optional<TypedPlace> place_in(const QLineEdit *e, Target t, const MemoryAccess &sizes)
{
    return typed_place(e->text().toStdString(), t, sizes.size(t));
}

// An address field's offset in `t` (UX-35): a plain number, or as a RAM map writes it. Of a
// range, `last` says which end.
std::optional<int64_t> address(QLineEdit *e, const char *what, Target t, const MemoryAccess &sizes, QString &error, bool last = false)
{
    auto place = place_in(e, t, sizes);
    if (!place)
        return number(e, what, 0, UINT32_MAX, error);
    if (place->target == t)
        return last ? place->last : place->first;
    if (error.isEmpty())
        error = QObject::tr("%1: %2 is in %3, not in %4").arg(what, e->text().trimmed(), target_name(place->target), target_name(t));
    return std::nullopt;
}

// UX-3: on leaving an address field, a number past the memory's end becomes its last
// byte and one below its start its first, so the mistake is fixed where it was made. An
// address from a RAM map becomes the offset the rest of the app shows (UX-35), and a range
// fills `first` and `last` when the field is one of the two.
// Text that isn't a number is left for the error line; so is a memory the game lacks.
void settle_address(QLineEdit *e, Target t, const MemoryAccess &sizes, QLineEdit *first = nullptr, QLineEdit *last = nullptr)
{
    size_t size = sizes.size(t);
    auto plain = parse_number(e->text().toStdString());
    auto place = place_in(e, t, sizes);
    if (size == 0 || (!plain && !place) || (place && place->target != t))
        return;
    auto put = [&](QLineEdit *field, int64_t n) {
        int64_t clamped = std::clamp<int64_t>(n, 0, int64_t(size) - 1);
        if (field != e || !plain || clamped != *plain)
            field->setText(hexa(uint32_t(clamped), t));
    };
    if (place && place->range && first && last)
    {
        put(first, place->first);
        if (last->isEnabled()) // not a rectangle's, which follows from its size
            put(last, place->last);
    }
    else
        put(e, place ? int64_t(place->first) : *plain);
}

} // namespace

RuleEditor::RuleEditor(const Rule &rule, const Regions &regions, const MemoryAccess &sizes, QWidget *parent)
    : QDialog(parent), original(rule), regions(regions), sizes(sizes)
{
    setWindowTitle(tr("Edit Rule"));
    buildForm();
    load(rule);
    // A new rule's range leaves out low work RAM, where a random byte crashes games; it is also
    // where most state variables are (#33).
    connect(op_combo, &QComboBox::currentIndexChanged, this, [this] {
        auto usual = default_rule().range;
        // Leaving an op whose range this window filled in: a few KB again, unless somebody typed another.
        if (filled && first_edit->text() == (*filled)[0] && last_edit->text() == (*filled)[1])
        {
            first_edit->setText((*filled)[2]);
            last_edit->setText((*filled)[3]);
        }
        filled.reset();
        QString was_first = first_edit->text(), was_last = last_edit->text();
        if (op_combo->currentData() == QString(op_name(OpType::StateJump)) && region_combo->currentData().toString().isEmpty() &&
            first_edit->text() == hexa(usual.first, usual.target) && last_edit->text() == hexa(usual.last, usual.target))
            first_edit->setText(hexa(0, usual.target));
        // What the app finds by itself, functions, scripts, words, is all over the ROM: the same
        // few KB would leave nearly all of it out.
        auto op = parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random);
        size_t rom = this->sizes.size(Target::ROM);
        if ((is_jump_op(op) || is_function_op(op) || is_script_op(op) || is_word_op(op)) && rom &&
            target_of(target_combo) == Target::ROM && region_combo->currentData().toString().isEmpty() &&
            first_edit->text().toUInt(nullptr, 0) == usual.first && last_edit->text().toUInt(nullptr, 0) == usual.last)
        {
            first_edit->setText(hexa(0, Target::ROM));
            last_edit->setText(hexa(uint32_t(rom - 1), Target::ROM));
        }
        if (first_edit->text() != was_first || last_edit->text() != was_last)
            filled = { first_edit->text(), last_edit->text(), was_first, was_last };
        if (is_word_op(op) && count_spin->value() == int(default_rule().count))
            count_spin->setValue(int(kEveryWord)); // one word among thousands is never seen
        else if (!is_word_op(op) && count_spin->value() == int(kEveryWord))
            count_spin->setValue(int(default_rule().count)); // every word, but that many bytes is the end of any game
    });
    hide_missing_targets(target_combo, sizes);
    hide_missing_targets(copy_target, sizes);
    hide_missing_targets(follow_target, sizes);
    refresh();
    ui::alignForms(sections); // one label column through every section
    fitToContents();          // now, so it never first opens too short
}

void RuleEditor::buildForm()
{
    // The sections scroll when the screen is short, instead of squeezing; the summary and
    // the buttons stay put below them.
    auto outer = new QVBoxLayout(this);
    scroll = new QScrollArea(this);
    scroll->setObjectName("sections");
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sections = new QWidget(scroll);
    auto layout = new QVBoxLayout(sections);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(ui::sectionGap(this));
    // A section: a bold heading over its controls, set apart by space rather than a box.
    auto section = [this](const QString &title) {
        auto box = new QWidget(this);
        auto v = new QVBoxLayout(box);
        v->setContentsMargins(0, 0, 0, 0);
        v->addWidget(ui::heading(title, box));
        return box;
    };
    auto column = [](QWidget *box) { return static_cast<QVBoxLayout *>(box->layout()); };
    scroll->setWidget(sections);
    outer->addWidget(scroll, 1);

    auto top = ui::form();
    name_edit = line(this, "name");
    name_edit->setToolTip(tr("What the rule is called in the panel's list"));
    top->addRow(tr("Name"), name_edit);
    layout->addLayout(top);

    // Where
    where_box = section(tr("Where"));
    auto where = ui::form();
    column(where_box)->addLayout(where);
    target_combo = combo(where_box, "target");
    fill_targets(target_combo);
    target_combo->setToolTip(tr("Which of the console's memories to change: wram is the game's working memory "
                                "(positions, health, timers), vram graphics, cgram colours, oam sprites, aram "
                                "the sound processor's, sram the battery save, rom the game itself. picture and sound "
                                "are what you see and hear: they can't crash the game"));
    where->addRow(tr("Memory"), target_combo);
    where_form = where;
    region_combo = combo(where_box, "region");
    region_combo->addItem(tr("Custom range"), QString());
    region_combo->setItemData(0, tr("Type the first and last byte yourself"), Qt::ToolTipRole);
    for (auto &[name, range] : regions)
    {
        region_combo->addItem(tr("%1 (%2, this game's)").arg(qs(name), target_name(range.target)), qs(name));
        region_combo->setItemData(region_combo->count() - 1,
                                  tr("An area kept for this game, for every recipe: %1 in %2")
                                      .arg(placeText(range), targetLabel(range.target)),
                                  Qt::ToolTipRole);
        region_combo->setItemData(region_combo->count() - 1, int(range.target) + 1, kMemoryRole);
    }
    // The two chips' settings by name (#88, #93), the same for every game: under headings, in the
    // memory's order, then the groups. Listed only while Memory is that chip (see refresh).
    for (auto t : { Target::PICTURE, Target::SOUND, Target::CPU })
    {
        auto mark = [&] { region_combo->setItemData(region_combo->count() - 1, int(t) + 1, kChipRole); };
        auto add = [&](const std::string &name, const QString &tip) {
            if (this->regions.count(name)) // the game has an area of that name: it's listed above
                return;
            this->regions.emplace(name, chip_regions(t).at(name));
            region_combo->addItem(qs(name), qs(name));
            region_combo->setItemData(region_combo->count() - 1, tip, Qt::ToolTipRole);
            mark();
        };
        auto settings = chip_settings(t);
        for (auto &h : chip_headings(t))
        {
            add_heading(region_combo, tr(h.name), tr("The settings below"));
            mark();
            for (uint32_t i = h.first; i <= h.last; i++)
                add(settings[i].name, tr("%1.\n0: as the game set it.").arg(tr(settings[i].about)));
        }
        add_heading(region_combo, tr("Several at once"), tr("The rule picks among these settings each time it fires"));
        mark();
        for (auto &[name, where] : chip_regions(t))
            if (where.length() > 1)
                add(name, where.length() == settings.size()
                              ? tr("All %1 settings: the rule picks among them each time it fires").arg(where.length())
                              : tr("%1 settings side by side (%2 to %3): the rule picks among them each time it fires")
                                    .arg(where.length())
                                    .arg(tr(settings[where.first].name), tr(settings[where.last].name)));
    }
    region_combo->setToolTip(tr("Use an area drawn or named in the Memory page, or type a range. "
                                "Only the areas in the memory picked above are listed. "
                                "On picture and sound: one of the chip's settings, by name"));
    where->addRow(tr("Area"), region_combo);
    place_note = hint_label(QString(), where_box);
    place_note->setObjectName("place_note");
    where->addRow(QString(), place_note);
    where->setRowVisible(place_note, false);
    range_fields = new QWidget(where_box);
    auto range_row = new QHBoxLayout(range_fields);
    range_row->setContentsMargins(0, 0, 0, 0);
    first_edit = line(where_box, "first", "0x0000");
    last_edit = line(where_box, "last", "0xFFFF");
    range_row->addWidget(first_edit);
    range_row->addWidget(new QLabel(tr("to"), where_box));
    range_row->addWidget(last_edit);
    first_edit->setToolTip(tr("The first byte: counted from the memory's start (0x1A00, or a plain number), or as a RAM map "
                              "writes it ($7E1A00). A range fills To as well: paste $7E160E-$7E1619, or $7E160E+12 "
                              "for 12 bytes. "
                              "Choosing a memory fills in its first byte; past its end becomes its last byte."));
    last_edit->setToolTip(tr("The last byte (included). Choosing a memory fills in its last byte; "
                             "past its end becomes its last byte."));
    where->addRow(tr("From"), range_fields);
    shape_combo = combo(where_box, "shape");
    shape_combo->addItem(tr("A range of bytes"), QString("range"));
    shape_combo->addItem(tr("A rectangle (as drawn in the pixel view)"), QString("rect"));
    shape_combo->setToolTip(tr("A rectangle comes from dragging on the Memory page's pixel view"));
    ui::itemTips(shape_combo, { tr("Every byte from From to To"),
                                tr("A box of bytes, as the memory looks in the pixel view. Draw it there by dragging.") });
    where->addRow(tr("Shape"), shape_combo);
    rect_fields = new QWidget(where_box);
    auto rect_layout = new QHBoxLayout(rect_fields);
    rect_layout->setContentsMargins(0, 0, 0, 0);
    rect_width = spin(rect_fields, "rect_width", 1, 0xFFFFFF);
    rect_height = spin(rect_fields, "rect_height", 1, 0xFFFFFF);
    rect_row = spin(rect_fields, "rect_row", 1, 0xFFFFFF);
    rect_layout->addWidget(rect_width);
    rect_layout->addWidget(new QLabel(QString::fromUtf8("×"), rect_fields));
    rect_layout->addWidget(rect_height);
    rect_layout->addWidget(new QLabel(tr("in rows of"), rect_fields));
    rect_layout->addWidget(rect_row);
    rect_fields->setToolTip(tr("Width and height in bytes and rows, from the From byte as its top-left corner. "
                               "Rows of: the pixel view's row width it was drawn in."));
    rect_width->setToolTip(tr("How many bytes wide the rectangle is"));
    rect_height->setToolTip(tr("How many rows tall the rectangle is"));
    rect_row->setToolTip(tr("The row width it was drawn in: the pixel view's bytes per row"));
    where->addRow(tr("Rectangle"), rect_fields);
    bits_combo = combo(where_box, "bits");
    bits_combo->addItem(tr("All eight (whole bytes)"), 0xFF);
    QStringList bit_tips{ tr("The rule changes whole bytes, as rules always did") };
    for (int b = 0; b < 8; b++)
    {
        bits_combo->addItem(tr("Only bit %1 (worth %2)").arg(b).arg(1 << b), 1 << b);
        bit_tips << tr("Only bit %1 of each byte changes; the other seven stay as the game has them").arg(b);
    }
    ui::itemTips(bits_combo, bit_tips);
    bits_combo->setToolTip(tr("Which bits of each byte the rule may change, whatever it writes. Games pack eight "
                              "on/off flags into one byte: one bit is one flag (found with A flag on the Find "
                              "page), and the rule leaves the other seven alone."));
    where->addRow(tr("Bits"), bits_combo);
    layout->addWidget(where_box);
    where_line = hint_label({}, this);
    where_line->setObjectName("where_line");
    where_line->hide();
    layout->addWidget(where_line);

    // What
    auto what_box = section(tr("What"));
    auto what = column(what_box);
    op_combo = combo(what_box, "op");
    // Grouped (#69): what works on any bytes, on an area like a picture, and on code (the ROM).
    for (auto &group : opGroups())
    {
        add_heading(op_combo, group.heading, group.tip);
        if (auto only = group.ops.empty() ? std::nullopt : only_memory(group.ops.front()))
            op_headings.push_back({ op_combo->count() - 1, *only });
        for (auto t : group.ops)
        {
            op_combo->addItem(op_label(t), QString(op_name(t)));
            op_combo->setItemData(op_combo->count() - 1, op_tip(t), Qt::ToolTipRole);
        }
    }
    op_combo->setCurrentIndex(op_combo->findData(QString(op_name(OpType::Random))));
    op_combo->setToolTip(tr("What to do to each picked byte"));
    what->addLayout(ui::row(op_combo));
    op_note = hint_label({}, what_box);
    op_note->setObjectName("op_note");
    op_note->hide();
    what->addWidget(op_note);
    op_pages = new PageStack(what_box);
    op_pages->setObjectName("op_pages");
    what->addWidget(op_pages);
    auto page = [this](QFormLayout *&form) {
        auto w = new QWidget(op_pages);
        form = ui::form(w);
        form->setContentsMargins(0, 0, 0, 0);
        op_pages->addWidget(w);
        return w;
    };
    QFormLayout *f;

    auto random_page = page(f);
    random_min = spin(random_page, "random_min", 0, 255);
    random_max = spin(random_page, "random_max", 0, 255);
    random_min->setToolTip(tr("Each byte becomes a random value from Lowest to Highest (0-255)"));
    random_max->setToolTip(random_min->toolTip());
    f->addRow(tr("Lowest"), random_min);
    f->addRow(tr("Highest"), random_max);
    auto words = [&](QWidget *parent, const char *name) {
        auto l = hint_label({}, parent);
        l->setObjectName(name);
        f->addRow(QString(), l);
        f->setRowVisible(l, false);
        return l;
    };
    random_words = words(random_page, "random_words");

    auto add_page = page(f);
    add_min = spin(add_page, "add_min", -255, 255);
    add_max = spin(add_page, "add_max", -255, 255);
    add_clamp = new QCheckBox(tr("Clamp at 0 and 255 instead of wrapping"), add_page);
    add_clamp->setObjectName("add_clamp");
    add_clamp->setToolTip(tr("On: 250 + 10 stays 255. Off: it wraps around to 4, a much bigger jump."));
    add_min->setToolTip(tr("Each byte goes up or down by a random amount in this range: -2 to 2 is a nudge"));
    add_max->setToolTip(add_min->toolTip());
    f->addRow(tr("Smallest change"), add_min);
    f->addRow(tr("Largest change"), add_max);
    f->addRow(ui::row(add_clamp));

    auto bitflip_page = page(f);
    bitflip_mode = combo(bitflip_page, "bitflip_mode");
    bitflip_mode->addItem(tr("Random bits"), QString("bits"));
    bitflip_mode->addItem(tr("XOR with a mask"), QString("mask"));
    bitflip_bits = spin(bitflip_page, "bitflip_bits", 1, 8);
    bitflip_mask = line(bitflip_page, "bitflip_mask", "0x81");
    bitflip_bits->setToolTip(tr("How many of the byte's 8 bits to flip, picked at random"));
    bitflip_mask->setToolTip(tr("Flip exactly these bits (0x81 flips the top and bottom one)"));
    bitflip_mode->setToolTip(tr("Flip a few random bits of each byte, or always the same ones"));
    ui::itemTips(bitflip_mode, { tr("Flips this many of each byte's 8 bits, picked at random each time"),
                                 tr("Flips exactly the bits set in the mask (XOR)") });
    f->addRow(tr("Mode"), bitflip_mode);
    f->addRow(tr("Bits to flip"), bitflip_bits);
    f->addRow(tr("Mask"), bitflip_mask);

    auto swap_page = page(f);
    swap_mode = combo(swap_page, "swap_mode");
    swap_mode->addItem(tr("Each hit with a random address"), QString("random"));
    swap_mode->addItem(tr("A fixed pair"), QString("fixed"));
    swap_a = line(swap_page, "swap_a", "0x0F00");
    swap_b = line(swap_page, "swap_b", "0x0F02");
    swap_width = combo(swap_page, "swap_width");
    swap_width->addItem(tr("8-bit"), QString("1"));
    swap_width->addItem(tr("16-bit"), QString("2"));
    swap_mode->setToolTip(tr("Trade each picked byte with another one in the range, or always the same two"));
    ui::itemTips(swap_mode, { tr("Each picked byte trades places with a random byte in the range"),
                              tr("Always the same two addresses, A and B, trade places") });
    swap_a->setToolTip(tr("The first of the two addresses that trade places"));
    swap_b->setToolTip(tr("The second of the two addresses that trade places"));
    swap_width->setToolTip(tr("Swap single bytes, or pairs of bytes (16-bit values like a position or an address)"));
    ui::itemTips(swap_width, { tr("One byte at each address"), tr("Two bytes at each address: a 16-bit value") });
    f->addRow(tr("Mode"), swap_mode);
    f->addRow(tr("Address A"), swap_a);
    f->addRow(tr("Address B"), swap_b);
    f->addRow(tr("Width"), swap_width);

    auto copy_page = page(f);
    copy_target = combo(copy_page, "copy_target");
    fill_targets(copy_target);
    auto copy_row = new QHBoxLayout;
    copy_first = line(copy_page, "copy_first", "0x0000");
    copy_last = line(copy_page, "copy_last", "0xFFFF");
    copy_row->addWidget(copy_first);
    copy_row->addWidget(new QLabel(tr("to"), copy_page));
    copy_row->addWidget(copy_last);
    copy_length = spin(copy_page, "copy_length", 1, 65536);
    copy_target->setToolTip(tr("Copies a block from somewhere (another memory too) over each picked byte"));
    copy_first->setToolTip(tr("The first byte of where it copies from"));
    copy_last->setToolTip(tr("The last byte of where it copies from (included)"));
    copy_length->setToolTip(tr("How many bytes each copy writes, from the picked byte on"));
    f->addRow(tr("Copy from"), copy_target);
    f->addRow(tr("Source range"), copy_row);
    f->addRow(tr("Bytes per hit"), copy_length);

    auto follow_page = page(f);
    follow_form = f;
    follow_area = combo(follow_page, "follow_area");
    follow_area->addItem(tr("At an address"), QString());
    follow_area->setItemData(0, tr("Say below where the value is"), Qt::ToolTipRole);
    for (auto &[name, range] : regions)
        if (range.length() <= 2 && !is_code_memory(range.target) && !is_chip(range.target))
        {
            follow_area->addItem(qs(name), qs(name));
            follow_area->setItemData(follow_area->count() - 1,
                                     tr("%1 in %2").arg(placeText(range), targetLabel(range.target)), Qt::ToolTipRole);
        }
    follow_target = combo(follow_page, "follow_target");
    fill_targets(follow_target);
    follow_at = line(follow_page, "follow_at", "0x0010");
    follow_width = combo(follow_page, "follow_width");
    follow_width->addItem(tr("One byte: 0 to 255"), QString("1"));
    follow_width->addItem(tr("Two bytes: 0 to 65535"), QString("2"));
    follow_how = combo(follow_page, "follow_how");
    follow_how->addItem(tr("Scaled, between two values"), QString("scaled"));
    follow_how->addItem(tr("The same value"), QString("same"));
    follow_how->addItem(tr("Only its movement"), QString("moves"));
    follow_min = spin(follow_page, "follow_min", -128, 255);
    follow_max = spin(follow_page, "follow_max", -128, 255);
    follow_learn = new QCheckBox(tr("Learn how low and high it goes while you play"), follow_page);
    follow_learn->setObjectName("follow_learn");
    follow_low = spin(follow_page, "follow_low", 0, 65535);
    follow_high = spin(follow_page, "follow_high", 0, 65535);
    follow_times = new QDoubleSpinBox(follow_page);
    follow_times->setObjectName("follow_times");
    follow_times->setDecimals(4); // a sixteenth is 0.0625 (#104)
    follow_times->setRange(-16, 16);
    follow_times->setSingleStep(0.5);
    follow_area->setToolTip(tr("The number in the game to follow: a value you named for this game, or any address. "
                               "To find one, such as your health, use Find a value in the Workshop and name it"));
    follow_target->setToolTip(tr("Which memory the value is in: nearly everything the game counts is in wram"));
    follow_at->setToolTip(tr("Where the value is: its first byte"));
    follow_width->setToolTip(tr("How big the value is. Health and counters are often one byte, positions and scores two"));
    ui::itemTips(follow_width, { tr("A single byte"), tr("Two bytes side by side, the low one first") });
    follow_how->setToolTip(tr("What to make of the value each time the rule fires"));
    ui::itemTips(follow_how, { tr("The value's own range is stretched over the two values below: at its lowest you get the "
                                  "first, at its highest the second"),
                               tr("Every picked place gets the value itself"),
                               tr("Every picked place goes up and down by as much as the value does, from where it is: "
                                  "an enemy steps when you step") });
    follow_min->setToolTip(tr("What is written while the followed value is at its lowest. It may be larger than the other: "
                              "then one goes down as the other goes up"));
    follow_max->setToolTip(tr("What is written while the followed value is at its highest"));
    follow_learn->setToolTip(tr("On: the lowest and highest seen since the run started are used, and nothing is written until "
                                "the value has moved. Off: say them yourself"));
    follow_low->setToolTip(tr("The followed value's lowest: anything below counts as this"));
    follow_high->setToolTip(tr("The followed value's highest: anything above counts as this"));
    follow_times->setToolTip(tr("How far each picked place moves for each step of the value: 2 is twice as far, "
                                "-1 the other way"));
    f->addRow(tr("Follow"), follow_area);
    f->addRow(tr("Its memory"), follow_target);
    f->addRow(tr("Its address"), follow_at);
    f->addRow(tr("Its size"), follow_width);
    f->addRow(tr("Write"), follow_how);
    f->addRow(tr("At its lowest"), follow_min);
    f->addRow(tr("At its highest"), follow_max);
    follow_words = words(follow_page, "follow_words");
    follow_learn_row = ui::row(follow_learn);
    f->addRow(follow_learn_row);
    f->addRow(tr("Its lowest"), follow_low);
    f->addRow(tr("Its highest"), follow_high);
    f->addRow(tr("Times"), follow_times);

    auto freeze_page = page(f);
    freeze_mode = combo(freeze_page, "freeze_mode");
    freeze_mode->addItem(tr("Hold whatever it becomes when hit"), QString("hit"));
    freeze_mode->addItem(tr("Hold a value"), QString("value"));
    freeze_value = line(freeze_page, "freeze_value", "0x00");
    freeze_mode->setToolTip(tr("Keep the byte from changing: infinite health, a stuck timer"));
    ui::itemTips(freeze_mode, { tr("The byte keeps whatever value it had when the rule first hit it"),
                                tr("The byte is held at the value below") });
    freeze_value->setToolTip(tr("The value the byte is held at (0x00-0xFF, or a plain number)"));
    f->addRow(tr("Mode"), freeze_mode);
    f->addRow(tr("Value"), freeze_value);
    freeze_words = words(freeze_page, "freeze_words");

    auto shuffle_page = page(f);
    shuffle_window = spin(shuffle_page, "shuffle_window", 2, 256);
    shuffle_window->setToolTip(tr("Mixes up the order of this many bytes from each picked one on"));
    f->addRow(tr("Window (bytes)"), shuffle_window);

    auto shift_page = page(f);
    shift_dx = spin(shift_page, "shift_dx", -0xFFFF, 0xFFFF);
    shift_dy = spin(shift_page, "shift_dy", -0xFFFF, 0xFFFF);
    shift_wrap = new QCheckBox(tr("Wrap around (what leaves one side comes back on the other)"), shift_page);
    shift_wrap->setObjectName("shift_wrap");
    shift_fill = line(shift_page, "shift_fill", "0x00");
    shift_dx->setToolTip(tr("How many bytes to the right the whole area moves (negative: to the left)"));
    shift_dy->setToolTip(tr("How many rows down the whole area moves (negative: up)"));
    shift_wrap->setToolTip(tr("On: what slides off one edge comes back on the other. Off: the gap is filled."));
    shift_fill->setToolTip(tr("The value for the gap a shift leaves when it doesn't wrap around"));
    f->addRow(tr("Right by (bytes)"), shift_dx);
    f->addRow(tr("Down by (rows)"), shift_dy);
    f->addRow(ui::row(shift_wrap));
    f->addRow(tr("Fill with"), shift_fill);

    auto flip_page = page(f);
    flip_axis = combo(flip_page, "flip_axis");
    flip_axis->addItem(tr("Horizontally (each row reversed)"), QString(axis_name(Axis::Horizontal)));
    flip_axis->addItem(tr("Vertically (the rows upside down)"), QString(axis_name(Axis::Vertical)));
    flip_axis->addItem(tr("Both"), QString(axis_name(Axis::Both)));
    flip_axis->setToolTip(tr("Which way to mirror the whole area"));
    ui::itemTips(flip_axis, { tr("Left and right trade places: each row is read backwards"),
                              tr("Top and bottom trade places: the last row comes first"),
                              tr("Both at once: the area turned half a turn") });
    f->addRow(tr("Flip"), flip_axis);

    auto levels_page = page(f);
    levels_curve = combo(levels_page, "levels_curve");
    levels_curve->addItem(tr("Invert"), QString(curve_name(Curve::Invert)));
    levels_curve->addItem(tr("Posterize (levels)"), QString(curve_name(Curve::Posterize)));
    levels_curve->addItem(tr("Threshold (from)"), QString(curve_name(Curve::Threshold)));
    levels_curve->addItem(tr("Gamma (above 1 brightens)"), QString(curve_name(Curve::Gamma)));
    levels_curve->addItem(tr("Contrast (-1 to 1)"), QString(curve_name(Curve::Contrast)));
    levels_amount = new QDoubleSpinBox(levels_page);
    levels_amount->setObjectName("levels_amount");
    levels_amount->setRange(-1.0, 255.0);
    levels_amount->setDecimals(2);
    levels_curve->setToolTip(tr("How every value in the area is remapped, like an image editor's levels"));
    ui::itemTips(levels_curve, { tr("Each value becomes 255 minus itself: a negative"),
                                 tr("Values snap to a few steps (Amount is how many): flat bands of colour"),
                                 tr("Values below Amount become 0, the rest 255: black and white"),
                                 tr("Bends the values: Amount above 1 brightens, below 1 darkens"),
                                 tr("Pushes values away from the middle (Amount above 0) or toward it (below 0)") });
    levels_amount->setToolTip(tr("How strong the curve is; what it means depends on the curve (see its name)"));
    f->addRow(tr("Curve"), levels_curve);
    f->addRow(tr("Amount"), levels_amount);

    auto filter_page = page(f);
    filter_kernel = combo(filter_page, "filter_kernel");
    for (auto k : { Kernel::Blur, Kernel::Sharpen, Kernel::Median, Kernel::Emboss, Kernel::Edges, Kernel::Max, Kernel::Min })
        filter_kernel->addItem(QString(kernel_name(k)), QString(kernel_name(k)));
    filter_kernel->setToolTip(tr("Which 3x3 filter runs over the area, row by row like a picture"));
    ui::itemTips(filter_kernel, { tr("Each value becomes the average of its neighbours: softer"),
                                  tr("Each value is pushed away from its neighbours: harsher edges"),
                                  tr("Each value becomes the middle one of its neighbours: removes specks"),
                                  tr("Raised-relief look: differences toward one corner"),
                                  tr("Only the edges stay: flat areas become 0"),
                                  tr("Each value becomes the largest of its neighbours: bright parts grow"),
                                  tr("Each value becomes the smallest of its neighbours: dark parts grow") });
    f->addRow(tr("Filter"), filter_kernel);

    auto stamp_page = page(f);
    stamp_from = line(stamp_page, "stamp_from", "0x0000");
    stamp_from->setToolTip(tr("The top-left byte of the area to copy from; it has the same size as this one"));
    f->addRow(tr("Copy from (top-left)"), stamp_from);

    auto fill_page = page(f);
    fill_value = line(fill_page, "fill_value", "0x00");
    fill_value->setToolTip(tr("The value every byte of the area becomes (0x00-0xFF, or a plain number)"));
    f->addRow(tr("Value"), fill_value);
    fill_words = words(fill_page, "fill_words");

    auto echo_page = page(f);
    echo_ago = new CompactSpinBox(echo_page);
    echo_ago->setObjectName("echo_ago");
    echo_ago->setRange(0.02, kMaxEchoFrames / 60.0); // from one frame
    echo_ago->setDecimals(2);
    echo_ago->setSingleStep(0.25);
    echo_ago->setSuffix(tr(" s"));
    echo_ago->setAccessibleName(tr("How long ago"));
    echo_ago->setToolTip(tr("How far back the area goes each time the rule fires, up to 10 s. A run has to be that "
                            "old before the first one."));
    f->addRow(tr("How long ago"), echo_ago);
    f->addRow(hint_label(tr("Every frame shows the area always that late. Now and then, it jumps back and the game "
                            "goes on from there. In work RAM, a small area is safer: the game may not survive a "
                            "large one."),
                         echo_page));

    for (auto text : { tr("Each picked instruction becomes another of the same length and addressing mode: "
                          "ADC becomes SBC or AND, BNE becomes BEQ, INC becomes DEC."),
                       tr("Each picked conditional branch goes the other way: BEQ becomes BNE, BCC becomes BCS."),
                       tr("Each picked instruction becomes NOPs: a call, a store or a check that no longer "
                          "happens.") })
    {
        auto code_page = page(f);
        f->addRow(hint_label(text, code_page));
    }

    auto pointer_page = page(f);
    f->addRow(hint_label(tr("Each picked entry of one of the game's jump tables gets the address of another routine "
                            "the same code jumped to: an enemy runs another enemy's behaviour, a menu opens the "
                            "wrong screen. The game learns its tables as you play, so play a while first."),
                         pointer_page));
    swap_likely = new QCheckBox(tr("Also use entries nobody has jumped through yet"), pointer_page);
    swap_likely->setObjectName("swap_likely");
    swap_likely->setToolTip(tr("Entries next to the used ones that point at code the game has run. More variety, "
                               "a little less safe."));
    f->addRow(ui::row(swap_likely));
    swap_mutual = new QCheckBox(tr("Both ways: the other entry gets this one's routine"), pointer_page);
    swap_mutual->setObjectName("swap_mutual");
    swap_mutual->setToolTip(tr("Two entries trade routines, instead of one entry getting another's"));
    f->addRow(ui::row(swap_mutual));

    auto kill_page = page(f);
    f->addRow(hint_label(tr("Each picked function of the game gets a return at its start, so the game skips it: "
                            "gravity, collision, an enemy's brain. Picked from the functions it has seen the game "
                            "call, so play a while first; the Functions page lists them."),
                         kill_page));
    kill_from = new QComboBox(kill_page);
    kill_from->setObjectName("kill_from");
    kill_from->setToolTip(tr("Which of the game's functions this rule picks from"));
    kill_from->addItems({ tr("The 64 busiest"), tr("Any it has seen"), tr("The ones that show something") });
    ui::itemTips(kill_from, { tr("The ones that ran in the most frames. Many do nothing you'd notice."),
                              tr("Rarely run functions too: a menu, a boss, an ending. Less often visible."),
                              tr("Of the ones running now, those the game looked or sounded different without, and that it "
                                 "can miss without stopping. The app finds them out first, unseen, in ten seconds or so; "
                                 "press What Do They Do? on the Functions page to do it again in another place.") });
    f->addRow(tr("Pick from"), kill_from);
    kill_back = new CompactSpinBox(kill_page);
    kill_back->setObjectName("kill_back");
    kill_back->setRange(0, 600);
    kill_back->setDecimals(2); // down to a single frame, 0.02 s (#105)
    kill_back->setSingleStep(1);
    kill_back->setSuffix(tr(" s"));
    kill_back->setSpecialValueText(tr("Never: they stay off"));
    kill_back->setToolTip(tr("Each function comes back on after this long. With a trigger every 10 s and 5 s here, "
                             "a different function is missing half the time. 0.02 s is one frame: with a trigger "
                             "every frame, functions are skipped now and then."));
    f->addRow(tr("Back on after"), kill_back);

    // Script ops (#44).
    auto engine_combo = [](QWidget *parent, const char *name) {
        auto c = new QComboBox(parent);
        c->setObjectName(name);
        c->addItem(tr("Any of the game's script engines"), QVariant());
        c->setItemData(0, tr("Commands of every engine found can be picked"), Qt::ToolTipRole);
        c->setToolTip(tr("Games often have several: events, characters' movements, battle AI. Which is which shows "
                         "when you try."));
        return c;
    };
    auto none_label = [](QWidget *parent) {
        auto l = hint_label(tr("No script engine found in this game yet. Play a while where scripts run: events, "
                               "dialogue, battles. The ROM page says when one is found."),
                            parent);
        ui::setTone(l, ui::Tone::Warning);
        return l;
    };
    // The pages must come in kOps' order: State Jump's is made last.
    auto script_page = page(f);
    f->addRow(hint_label(tr("Each picked command in the game's scripts becomes another command of the same length: "
                            "an event shows another dialogue, a character does another move, the script's shape stays. "
                            "Only commands the game was seen running, whose length is sure, and never its jumps."),
                         script_page));
    script_none = none_label(script_page);
    f->addRow(script_none);
    script_engine = engine_combo(script_page, "script_engine");
    f->addRow(tr("Engine"), script_engine);

    auto nudge_page = page(f);
    f->addRow(hint_label(tr("Each picked command keeps its kind, but one of its numbers changes a little: another "
                            "dialogue, map, character or position."),
                         nudge_page));
    nudge_none = none_label(nudge_page);
    f->addRow(nudge_none);
    nudge_min = spin(nudge_page, "nudge_min", -255, 255);
    nudge_max = spin(nudge_page, "nudge_max", -255, 255);
    nudge_min->setToolTip(tr("Each change adds a number from Lowest to Highest (never 0) to one of the command's "
                             "numbers. −2..2 is a nudge; bigger reaches further."));
    nudge_max->setToolTip(nudge_min->toolTip());
    f->addRow(tr("Lowest"), nudge_min);
    f->addRow(tr("Highest"), nudge_max);
    nudge_engine = engine_combo(nudge_page, "nudge_engine");
    f->addRow(tr("Engine"), nudge_engine);
    setScriptEngines({});

    // Change words (#133).
    auto word_page = page(f);
    f->addRow(hint_label(tr("The game's own text: what people say, item names, menus. Words keep their length, so the game "
                            "reads on as before."),
                         word_page));
    words_known = hint_label({}, word_page);
    words_known->setObjectName("words_known");
    f->addRow(words_known);
    word_how = new QComboBox(word_page);
    word_how->setObjectName("word_how");
    word_how->setToolTip(tr("What each picked word of the game's text becomes"));
    word_how->addItem(tr("Another of the game's words"), QString("swap"));
    word_how->addItem(tr("Its own letters, mixed up"), QString("scramble"));
    word_how->addItem(tr("One of these words"), QString("say"));
    ui::itemTips(word_how, { tr("One of the same length, from anywhere in the game: \"My name is Alive\""),
                             tr("The first and last letter stay, so it can almost be read: \"Mliday, the ctalse\""),
                             tr("Words you type: every frog, every cheese. Each goes where it fits.") });
    f->addRow(tr("It becomes"), word_how);
    word_say = line(word_page, "word_say", "frog cheese moose banana");
    word_say->setToolTip(tr("Your words, with spaces between: letters a to z, up to 14 each. Type some of 3, 4, 5 and 6 letters "
                            "so every word finds one that fits; a shorter one is filled up with spaces."));
    f->addRow(tr("Words"), word_say);
    connect(word_how, &QComboBox::currentIndexChanged, this, [this, f] {
        f->setRowVisible(word_say, word_how->currentData() == "say");
        QTimer::singleShot(0, this, [this] { fitToContents(); });
    });
    f->setRowVisible(word_say, false);
    setWords({});

    // Jump to another state (#33).
    auto state_page = page(f);
    f->addRow(hint_label(tr("Games keep bytes that say what they are doing now: the screen or mode, what an enemy is up to, a "
                            "door's state. Each picked one gets another value it has held before, so the game runs another "
                            "of its own routines at the wrong time. Only bytes the game goes by at the moment."),
                         state_page));
    state_none = hint_label(tr("No state variable found in this game yet. Play a while without corrupting anything: it's "
                               "learned from the game's own play. The ROM page says when some are found."),
                            state_page);
    ui::setTone(state_none, ui::Tone::Warning);
    f->addRow(state_none);
    state_site = new QComboBox(state_page);
    state_site->setObjectName("state_site");
    state_site->addItem(tr("Any of the game's state variables"), QVariant());
    state_site->setItemData(0, tr("One is picked at random each time, among those the game goes by at the moment"), Qt::ToolTipRole);
    state_site->setToolTip(tr("Which jump of the game picks its routine by them. Which is which shows when you try: one with "
                              "many places is often enemies or objects, one with a single place the game's mode."));
    f->addRow(tr("Variable"), state_site);
    setStateJumps({});
    layout->addWidget(what_box);

    // Aim (ROM only): which bytes, by what the code map knows about them.
    auto aim_group = section(tr("Aim (ROM, from the code map)"));
    aim_box = aim_group;
    auto aim = ui::form();
    column(aim_group)->addLayout(aim);
    role_combo = combo(aim_group, "role");
    role_combo->addItem(tr("Any byte in the range"), QString(role_name(Role::Any)));
    role_combo->addItem(tr("Opcodes: which instruction"), QString(role_name(Role::Opcode)));
    role_combo->addItem(tr("Operands: the values and addresses they use"), QString(role_name(Role::Operand)));
    role_combo->addItem(tr("Code: opcodes and operands"), QString(role_name(Role::Code)));
    role_combo->addItem(tr("Data the game reads"), QString(role_name(Role::Data)));
    role_combo->addItem(tr("Graphics it copies by DMA"), QString(role_name(Role::Dma)));
    role_combo->addItem(tr("Anything the game used"), QString(role_name(Role::Used)));
    ui::itemTips(role_combo, { tr("No aim: any byte between From and To"),
                               tr("The first byte of instructions the game ran: which instruction it is"),
                               tr("The bytes after an instruction: the numbers and addresses it uses"),
                               tr("Any byte of the instructions the game ran"),
                               tr("Bytes the game read as data: tables, text, stats, levels"),
                               tr("Bytes the game copied to the graphics chip: tiles, maps, palettes"),
                               tr("Anything the game ran or read so far") });
    role_combo->setToolTip(tr("Which bytes of the range it may pick, by what the game used them for"));
    aim->addRow(tr("Bytes"), role_combo);
    class_mode = combo(aim_group, "class_mode");
    class_mode->addItem(tr("Any instruction"), QString("all"));
    class_mode->addItem(tr("Only these instructions"), QString("only"));
    class_mode->addItem(tr("All but these instructions"), QString("except"));
    class_mode->setToolTip(tr("Which kinds of instruction it may pick, ticked below"));
    ui::itemTips(class_mode, { tr("Every kind of instruction can be picked"),
                               tr("Only the kinds ticked below"),
                               tr("Every kind except the ones ticked below") });
    aim->addRow(tr("Instructions"), class_mode);
    auto grid = new QGridLayout;
    for (int i = 0; i < kOpClassCount; i++)
    {
        auto c = OpClass(i);
        auto check = new QCheckBox(class_name(c), aim_group);
        check->setObjectName(QString("class_") + class_name(c));
        static const char *about[] = { "ADC SBC INC DEC: arithmetic", "AND ORA EOR BIT: logic", "ASL LSR ROL ROR: shifts",
                                       "CMP CPX CPY: comparisons (the ifs' questions)", "LDA LDX LDY: loads",
                                       "STA STX STY STZ: stores", "TAX TXA…: moving values between registers",
                                       "BNE BEQ… BRA: branches (the ifs)", "JMP JSR JSL: jumps and calls",
                                       "RTS RTL RTI: returns", "PHA PLA…: the stack (crashes fast)",
                                       "CLC SEC…: flags", "REP SEP XCE: switch 8/16-bit width (crashes at once)",
                                       "MVN MVP: block moves", "NOP BRK WAI STP and others" };
        check->setToolTip(about[i]);
        grid->addWidget(check, i / 5, i % 5);
        class_checks.push_back({ c, check });
    }
    aim->addRow(grid);
    in_functions = new QCheckBox(tr("Only inside the busiest functions"), aim_group);
    in_functions->setObjectName("in_functions");
    in_functions->setToolTip(tr("Only the code of the 64 functions the game runs most (Functions… lists them): "
                                "changes land where the game is busy, inside its own functions"));
    aim->addRow(tr("Where"), ui::row(in_functions));
    low_risk = new QCheckBox(tr("Only where a change is low risk"), aim_group);
    low_risk->setObjectName("low_risk");
    aim->addRow(tr("Risk"), ui::row(low_risk));
    auto low_risk_note = hint_label(tr("Only numbers, branches, sums and calls in known functions whose changed value "
                                       "goes somewhere that rarely stopped the game in tests: a value in memory, a "
                                       "decision, a block it skips. Leaves out indexes, pointers, a call's inputs, "
                                       "waits and ways the code never took. Change It shows each line's risk."),
                                    aim_group);
    low_risk_note->setObjectName("low_risk_note");
    low_risk->setAccessibleDescription(low_risk_note->text());
    low_risk->setToolTip(tr("Only bytes where a change rarely stopped the game in tests (the line below says which)"));
    aim->addRow(low_risk_note);
    aim->addRow(hint_label(tr("Only bytes the code map knows: play first, and the map grows. Width (REP, SEP, "
                              "XCE) and stack instructions almost always crash at once."),
                           aim_group));
    layout->addWidget(aim_group);

    // Aim in work RAM (#96): which bytes, by what the game does with them.
    ram_box = section(tr("Aim (work RAM, by what the game does)"));
    auto kind_grid = new QGridLayout;
    auto kind = [&](RamKind k, const QString &about) {
        auto check = new QCheckBox(ram_box);
        check->setObjectName(QString("kind_") + ram_kind_name(k));
        check->setToolTip(about);
        int i = int(kind_checks.size());
        kind_grid->addWidget(check, i / 3, i % 3);
        kind_checks.push_back({ k, check });
    };
    kind(RamKind::Still, tr("Bytes the game hasn't changed in the last 5 to 10 seconds: settings, the level's layout, or nothing at all"));
    kind(RamKind::Flag, tr("Bytes the game switches between two values: on or off, left or right"));
    kind(RamKind::Counter, tr("Bytes that change by the same step nearly every time: timers, frame counters, steady scrolling"));
    kind(RamKind::Smooth, tr("Bytes that move in small steps, by 8 at most: positions, speeds, fading"));
    kind(RamKind::Jumpy, tr("Bytes that change in any other way: pointers, lists, scratch space the game computes in"));
    column(ram_box)->addLayout(kind_grid);
    showing_check = new QCheckBox(ram_box);
    showing_check->setObjectName("showing");
    showing_check->setToolTip(tr("Only bytes that did something you can see or hear when they were changed, unseen, and that the game went on with. "
                                 "The Memory page's Effect colours show them. When none are known, the search for them starts as the "
                                 "rule first runs: it takes a minute or more, and the rule waits for the first ones."));
    column(ram_box)->addWidget(showing_check);
    kinds_none = hint_label(tr("The game hasn't been watched long enough: let it play for 5 seconds. Until then the rule "
                               "waits."),
                            ram_box);
    kinds_none->setObjectName("kinds_none");
    ui::setTone(kinds_none, ui::Tone::Warning);
    column(ram_box)->addWidget(kinds_none);
    column(ram_box)->addWidget(hint_label(tr("None ticked: any byte. The number is how many there are in this place now; "
                                             "the rule looks again every 5 seconds. Bytes the game uses do more than any byte, "
                                             "and crash it more often."),
                                          ram_box));
    layout->addWidget(ram_box);
    // Leaving instructions out starts from the ones that almost always crash.
    connect(class_mode, &QComboBox::currentIndexChanged, this, [this] {
        if (class_mode->currentData() != "except")
            return;
        for (auto [c, check] : class_checks)
            if (check->isChecked())
                return;
        for (auto [c, check] : class_checks)
            check->setChecked(c == OpClass::Width || c == OpClass::Stack);
    });

    // When
    auto when_box = section(tr("When"));
    auto when = column(when_box);
    when_combo = combo(when_box, "when");
    for (auto t : kTriggers)
        when_combo->addItem(trigger_label(t), QString(trigger_name(t)));
    ui::itemTips(when_combo, { tr("Fires on a steady beat: every so many frames (60 frames are about a second)"),
                               tr("Each frame it fires with this chance: irregular, now and then"),
                               tr("Fires once, at one frame of the run"),
                               tr("Fires each time you press a button in the panel or on the remote page"),
                               tr("Fires as the game's music or a sound effect starts a note, so the rule moves in time "
                                  "with what you hear"),
                               tr("Fires once as the run starts. On the ROM that's classic corruption: the game boots changed."),
                               tr("Fires once each time one of the game's triggers turns true (or false): once a jump, once a hit") });
    when_combo->setToolTip(tr("When the rule fires. 60 frames are about a second"));
    when->addLayout(ui::row(when_combo));
    when_pages = new PageStack(when_box);
    when->addWidget(when_pages);
    auto when_page = [this](const QString &label, QWidget *field) {
        auto w = new QWidget(when_pages);
        auto form = ui::form(w);
        form->setContentsMargins(0, 0, 0, 0);
        field->setParent(w);
        form->addRow(label, field);
        when_pages->addWidget(w);
    };
    every_frames = spin(when_box, "every", 1, INT_MAX);
    every_frames->setSuffix(tr(" frames"));
    every_frames->setToolTip(tr("How many frames between firings: 60 is about a second"));
    when_page(tr("Every"), every_frames);
    chance = new CompactSpinBox(when_box);
    chance->setObjectName("chance");
    chance->setRange(0.0, 100.0);
    chance->setDecimals(4);
    chance->setSuffix(" %");
    chance->setToolTip(tr("The chance it fires on each frame: 1 % is about once every 1.7 seconds"));
    when_page(tr("Chance"), chance);
    once_frame = spin(when_box, "once_frame", 1, INT_MAX);
    once_frame->setToolTip(tr("The frame it fires at, counted from turning the recipe on (60 is about a second)"));
    when_page(tr("At frame"), once_frame);
    hotkey = spin(when_box, "hotkey", 1, 9);
    hotkey->setToolTip(tr("Fires each time you press this button: the Buttons in the corruption panel, or on the remote page"));
    when_page(tr("Button"), hotkey);
    auto notes = new QWidget(when_pages);
    auto notes_form = ui::form(notes);
    notes_form->setContentsMargins(0, 0, 0, 0);
    every_notes = spin(notes, "every_notes", 1, INT_MAX);
    every_notes->setPrefix(tr("Every "));
    every_notes->setSuffix(tr(" notes"));
    every_notes->setSpecialValueText(tr("Every note"));
    every_notes->setToolTip(tr("Fires on every so many of these notes: 4 is each fourth one. Notes that start in the "
                               "same frame fire it once"));
    note_voice = combo(notes, "note_voice");
    note_voice->addItem(tr("Any voice"), 0);
    QStringList voice_tips{ tr("Notes of all eight voices count") };
    for (int v = 1; v <= 8; v++)
    {
        note_voice->addItem(tr("Voice %1").arg(v), v);
        voice_tips << tr("Only notes voice %1 plays: often one part of the tune, like the bass").arg(v);
    }
    ui::itemTips(note_voice, voice_tips);
    note_voice->setToolTip(tr("Which of the sound chip's eight voices to listen to. The Workshop's Sound page shows "
                              "what each one plays"));
    note_instrument = spin(notes, "note_instrument", -1, 255);
    note_instrument->setSpecialValueText(tr("Any instrument"));
    note_instrument->setToolTip(tr("Only notes of this instrument, such as a drum. The Workshop's Sound page shows the "
                                   "number each voice plays now"));
    notes_form->addRow(tr("Notes"), every_notes);
    notes_form->addRow(tr("Voice"), note_voice);
    notes_form->addRow(tr("Instrument"), note_instrument);
    when_pages->addWidget(notes);
    auto at_load_note = hint_label(tr("Fires once as the run starts. On the ROM, the console then restarts, "
                                      "so the game boots from the corrupted ROM, unless the panel's Start by "
                                      "resetting the game is unticked."),
                                   when_box);
    when_page({}, at_load_note);
    turns_combo = combo(when_box, "turns");
    turns_combo->setToolTip(tr("Fires once in the frame this memory trigger turns true (or false): once a jump, not every "
                               "frame in the air. Triggers are made on the Workshop's Triggers page, or on Find for a "
                               "place you don't know yet."));
    when_page(tr("Trigger"), turns_combo);

    auto window_row = new QHBoxLayout;
    window_enabled = new QCheckBox(tr("Only from frame"), when_box);
    window_enabled->setObjectName("window_enabled");
    window_start = spin(when_box, "window_start", 0, INT_MAX);
    window_end = spin(when_box, "window_end", 0, INT_MAX);
    window_row->addWidget(window_enabled);
    window_row->addWidget(window_start, 1);
    window_row->addWidget(new QLabel(tr("to"), when_box));
    window_row->addWidget(window_end, 1);
    when->addLayout(window_row);
    auto while_row = new QHBoxLayout;
    auto while_label = new QLabel(tr("Only while"), when_box);
    while_combo = combo(when_box, "while");
    while_combo->setToolTip(tr("Makes the rule wait for the game: it only fires in frames where this memory trigger "
                               "is true (Airborne: every frame Mario is in the air). It keeps its own timing above, "
                               "so pick Every 1 frames for \"the whole time\". Triggers are made on the Workshop's "
                               "Triggers page, or on Find for a place you don't know yet."));
    while_combo->setAccessibleName(tr("Only while this trigger is true"));
    while_label->setBuddy(while_combo);
    while_row->addWidget(while_label);
    while_row->addWidget(while_combo, 1);
    when->addLayout(while_row);
    fillTriggers({}, {});
    auto frames_hint = hint_label(tr("Frames count from turning the recipe on; 60 is about a second."), when_box);
    window_enabled->setToolTip(tr("Only fire between these two frames of the run"));
    window_start->setToolTip(tr("The first frame it may fire at"));
    window_end->setToolTip(tr("The last frame it may fire at"));
    when->addWidget(frames_hint);
    layout->addWidget(when_box);

    // How much
    auto how_box = section(tr("How Much"));
    auto how = ui::form();
    how_form = how;
    column(how_box)->addLayout(how);
    count_spin = spin(how_box, "count", 1, int(kMaxCount));
    count_spin->setToolTip(tr("How many bytes it changes each time it fires"));
    how->addRow(tr("Bytes each time"), count_spin);
    pick_combo = combo(how_box, "pick");
    pick_combo->addItem(tr("Different ones each time"), QString("fresh"));
    pick_combo->addItem(tr("The same ones every time"), QString("sticky"));
    pick_combo->setToolTip(tr("Pick new bytes on every firing, or pick once and keep hitting those"));
    ui::itemTips(pick_combo, { tr("New bytes each firing: the damage spreads"),
                               tr("The bytes picked the first time, hit again and again: the damage digs in") });
    how->addRow(tr("Which bytes"), pick_combo);
    intensity_spin = new CompactSpinBox(how_box);
    intensity_spin->setObjectName("intensity");
    intensity_spin->setRange(0.0, 100.0);
    intensity_spin->setDecimals(2);
    intensity_spin->setSingleStep(5);
    intensity_spin->setSuffix(" %");
    intensity_spin->setToolTip(tr("How hard this rule hits, times Strength, all rules. Below one byte each "
                                  "time, it fires less often instead"));
    how->addRow(tr("Strength"), intensity_spin);
    strength_note = hint_label({}, how_box);
    strength_note->setObjectName("strength_note");
    how->addRow(QString(), strength_note);
    enabled_check = new QCheckBox(tr("Enabled"), how_box);
    enabled_check->setObjectName("enabled");
    enabled_check->setToolTip(tr("Off: the rule stays in the recipe but does nothing"));
    how->addRow(ui::row(enabled_check));
    avoid_check = new QCheckBox(tr("Avoid dangerous bytes"), how_box);
    avoid_check->setObjectName("avoid_hot");
    avoid_check->setToolTip(tr("Skip bytes the crash map has learned crash this game (the memory viewer's "
                               "Danger overlay). Fewer crashes, longer runs; the map grows as you play."));
    avoid_row = ui::row(avoid_check);
    how->addRow(avoid_row);
    test_first_combo = combo(how_box, "test_first");
    test_first_combo->addItem(tr("As the recipe says"), QString());
    test_first_combo->addItem(tr("Always"), QString("always"));
    test_first_combo->addItem(tr("Never"), QString("never"));
    ui::itemTips(test_first_combo,
                 { tr("Tested, unless the recipe turns testing off"),
                   tr("Tested even when the recipe turns testing off. For rules that often crash the game, "
                      "like swapped opcodes."),
                   tr("Lands the moment the rule fires, untested. For rules that should answer at once, like one on a "
                      "hotkey; Catch crashes still goes back if it breaks the game.") });
    how->addRow(tr("Test before it lands"), test_first_combo);
    layout->addWidget(how_box);

    layout->addStretch(1);
    summary_label = new QLabel(this);
    summary_label->setObjectName("summary");
    summary_label->setWordWrap(true);
    outer->addWidget(summary_label);
    // An error is an icon, the error colour and words, together.
    auto error_row = new QHBoxLayout;
    error_icon = new QLabel(this);
    error_icon->setObjectName("error_icon");
    error_icon->setAccessibleName(tr("Error"));
    error_label = new QLabel(this);
    error_label->setObjectName("error");
    error_label->setWordWrap(true);
    ui::setTone(error_label, ui::Tone::Error);
    error_row->addWidget(error_icon, 0, Qt::AlignTop);
    error_row->addWidget(error_label, 1);
    outer->addLayout(error_row);

    try_line = new ui::StatusLine(this);
    try_line->setObjectName("try_news");
    try_line->hide();
    outer->addWidget(try_line);
    try_timer = new QTimer(this);
    try_timer->setInterval(150);
    connect(try_timer, &QTimer::timeout, this, [this] { showTryNews(); });

    buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->setObjectName("buttons");
    try_button = buttons->addButton(tr("Try"), QDialogButtonBox::ActionRole);
    try_button->setObjectName("try");
    try_button->setAutoDefault(false);
    try_button->setIcon(ui::icon("player-play"));
    try_button->hide(); // until there is a game to try it in
    connect(try_button, &QPushButton::clicked, this, [this] {
        if (!tryer)
            return;
        tried = true;
        tryer->tryRule(rule());
        try_timer->start();
        showTryNews();
    });
    outer->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // Fields that share a form row with others get names of their own for screen readers.
    for (auto [w, name] : std::initializer_list<std::pair<QWidget *, QString>>{
             { first_edit, tr("First byte") }, { last_edit, tr("Last byte") },
             { rect_width, tr("Rectangle width in bytes") }, { rect_height, tr("Rectangle height in rows") },
             { rect_row, tr("Row width it was drawn in") }, { op_combo, tr("What to do") },
             { copy_first, tr("Copy from, first byte") }, { copy_last, tr("Copy from, last byte") },
             { when_combo, tr("When it fires") }, { window_start, tr("First frame") },
             { bits_combo, tr("Which bits of each byte") },
             { window_end, tr("Last frame") } })
        w->setAccessibleName(name);

    // Addresses and byte values in the same fixed-width font as the memory viewer.
    QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    for (auto e : { first_edit, last_edit, swap_a, swap_b, copy_first, copy_last, follow_at, stamp_from, fill_value,
                    freeze_value, shift_fill, bitflip_mask })
        e->setFont(fixed);
    // UX-6: these take only numbers; a byte's value past 255 becomes 255 on leaving (the
    // addresses clamp to their memory below, UX-3).
    for (auto e : { first_edit, last_edit, swap_a, swap_b, copy_first, copy_last, follow_at, stamp_from })
        ui::addressesOnly(e); // UX-35
    for (auto e : { fill_value, freeze_value, shift_fill, bitflip_mask })
        ui::numberField(e, 0, 255);

    // Every change re-validates.
    auto changed = [this] { refresh(); };
    for (auto e : findChildren<QLineEdit *>())
        connect(e, &QLineEdit::textChanged, this, changed);
    for (auto s : findChildren<QSpinBox *>())
        connect(s, &QSpinBox::valueChanged, this, changed);
    for (auto s : findChildren<QDoubleSpinBox *>())
        connect(s, &QDoubleSpinBox::valueChanged, this, changed);
    for (auto c : findChildren<QCheckBox *>())
        connect(c, &QCheckBox::toggled, this, changed);
    for (auto c : findChildren<QComboBox *>())
        if (c != region_combo)
            connect(c, &QComboBox::currentIndexChanged, this, changed);
    connect(region_combo, &QComboBox::currentIndexChanged, this, [this] { regionChosen(); refresh(); });
    // Following only looks like following when the same places do it on every frame (#102).
    connect(op_combo, &QComboBox::activated, this, [this] {
        if (op_combo->currentData() != QString(op_name(OpType::Follow)))
            return;
        if (when_combo->currentData() == QString(trigger_name(TriggerType::EveryFrames)))
            every_frames->setValue(1);
        select(pick_combo, "sticky");
    });
    // A chip's setting picked by hand (#88, #93): Random value starts on the values worth trying.
    connect(region_combo, &QComboBox::activated, this, [this] {
        auto where = chosenPlace();
        if (!where || !is_chip(where->target) || where->length() != 1)
            return;
        auto &setting = chip_settings(where->target)[where->first];
        setRandomRange(); // room for its values first
        random_min->setValue(setting.lowest);
        random_max->setValue(setting.highest);
        refresh();
    });

    // UX-3: address fields stay inside their memory, and picking another memory under Where
    // (by hand, not when a rule or a named region loads) starts with all of it.
    for (auto e : { swap_a, swap_b, stamp_from })
        connect(e, &QLineEdit::editingFinished, this, [this, e] { settle_address(e, target_of(target_combo), sizes); });
    connect(follow_at, &QLineEdit::editingFinished, this,
            [this] { settle_address(follow_at, target_of(follow_target), sizes); });
    // UX-35: a range typed in either field of a pair fills both. An address in work RAM ($7E160E)
    // moves the pair there, from all of it, and a pasted one is settled at once.
    auto pair = [this](QLineEdit *first, QLineEdit *last, QComboBox *memory) {
        for (auto e : { first, last })
        {
            auto settle = [=, this] { settle_address(e, target_of(memory), sizes, first, last); };
            connect(e, &QLineEdit::editingFinished, this, settle);
            connect(e, &QLineEdit::textEdited, this, [=, this, length = qsizetype(0)](const QString &text) mutable {
                bool pasted = text.size() > length + 1 && text.size() > 2;
                length = text.size();
                auto place = place_in(e, target_of(memory), sizes);
                size_t size = place ? sizes.size(place->target) : 0;
                if (size && place->target != target_of(memory))
                {
                    auto other = e == first ? last : first;
                    select(memory, target_name(place->target));
                    other->setText(hexa(e == first ? uint32_t(size - 1) : 0, place->target));
                }
                if (pasted)
                    settle();
            });
        }
    };
    pair(first_edit, last_edit, target_combo);
    pair(copy_first, copy_last, copy_target);
    connect(target_combo, &QComboBox::activated, this, [this] {
        auto t = target_of(target_combo);
        if (auto where = chosenPlace(); where && where->target != t) // away from the area or setting picked
        {
            QSignalBlocker quiet(region_combo);
            region_combo->setCurrentIndex(0);
            region_before = 0;
            select(shape_combo, "range"); // its shape and bits came with it
            selectBits(0xFF);
            first_edit->setEnabled(true);
            last_edit->setEnabled(true);
            bits_combo->setEnabled(true);
        }
        if (size_t size = sizes.size(t); size && !chosenPlace()) // the same memory again: the area stays
        {
            first_edit->setText(hexa(0, t));
            last_edit->setText(hexa(uint32_t(size - 1), t));
        }
        refresh(); // the Area list follows the memory (#88)
    });
}

void RuleEditor::load(const Rule &r)
{
    name_edit->setText(qs(r.name));
    select(target_combo, target_name(r.range.target));
    first_edit->setText(hexa(r.range.first, r.range.target));
    last_edit->setText(hexa(r.range.last, r.range.target));
    select(shape_combo, r.rect ? "rect" : "range");
    selectBits(r.bits);
    rect_row->setValue(r.rect ? int(r.rect->row) : 64);
    rect_width->setValue(r.rect ? int(r.rect->width) : 16);
    rect_height->setValue(r.rect ? int(r.rect->height) : 16);

    // Every op page gets a sensible start, so switching op shows usable values.
    setRandomRange();
    random_min->setValue(0);
    random_max->setValue(255);
    add_min->setValue(-2);
    add_max->setValue(2);
    bitflip_bits->setValue(1);
    bitflip_mask->setText("0xFF");
    swap_a->setText(hexa(r.range.first, r.range.target));
    swap_b->setText(hexa(r.range.first + 1, r.range.target));
    select(copy_target, target_name(r.range.target));
    copy_first->setText(hexa(r.range.first, r.range.target));
    copy_last->setText(hexa(r.range.last, r.range.target));
    copy_length->setValue(1);
    select(follow_target, target_name(Target::WRAM));
    follow_at->setText(hexa(0, Target::WRAM));
    follow_min->setValue(0);
    follow_max->setValue(255);
    follow_learn->setChecked(true);
    follow_low->setValue(0);
    follow_high->setValue(255);
    follow_times->setValue(1);
    freeze_value->setText("0x00");
    shuffle_window->setValue(8);
    shift_dx->setValue(1);
    shift_dy->setValue(0);
    shift_wrap->setChecked(true);
    shift_fill->setText("0x00");
    levels_amount->setValue(4);
    stamp_from->setText(hexa(r.range.first, r.range.target));
    fill_value->setText("0x00");
    echo_ago->setValue(1);

    const Op &op = r.op;
    select(op_combo, op_name(op.type));
    switch (op.type)
    {
    case OpType::Random:
    {
        // The other way round of a both-ways setting is written below 0, whichever way it came.
        bool below = random_min->minimum() < 0 && op.min > 128;
        random_min->setValue(below ? op.min - 256 : op.min);
        random_max->setValue(below ? op.max - 256 : op.max);
        break;
    }
    case OpType::Add:
        add_min->setValue(op.min);
        add_max->setValue(op.max);
        add_clamp->setChecked(op.clamp);
        break;
    case OpType::Bitflip:
        select(bitflip_mode, op.mask ? "mask" : "bits");
        bitflip_bits->setValue(op.bits);
        if (op.mask)
            bitflip_mask->setText(hex2(*op.mask));
        break;
    case OpType::Swap:
        select(swap_mode, op.a ? "fixed" : "random");
        if (op.a)
            swap_a->setText(hexa(*op.a, r.range.target));
        if (op.b)
            swap_b->setText(hexa(*op.b, r.range.target));
        select(swap_width, QString::number(op.width));
        break;
    case OpType::Copy:
        if (op.from)
        {
            select(copy_target, target_name(op.from->target));
            copy_first->setText(hexa(op.from->first, op.from->target));
            copy_last->setText(hexa(op.from->last, op.from->target));
        }
        copy_length->setValue(int(op.length));
        break;
    case OpType::Follow:
        select(follow_how, follow_name(op.follow));
        select(follow_width, QString::number(op.width));
        if (op.from)
        {
            select(follow_target, target_name(op.from->target));
            follow_at->setText(hexa(op.from->first, op.from->target));
            for (auto &[name, range] : regions) // its name, when it has one
                if (int i = follow_area->findData(qs(name)); i > 0 && range.target == op.from->target &&
                                                             range.first == op.from->first && int(range.length()) == op.width)
                    follow_area->setCurrentIndex(i);
        }
        follow_min->setValue(op.min);
        follow_max->setValue(op.max);
        follow_learn->setChecked(!op.low && !op.high);
        follow_low->setValue(op.low.value_or(0));
        follow_high->setValue(op.high.value_or(op.width == 2 ? 0xFFFF : 0xFF));
        follow_times->setValue(op.amount);
        follow_times_shown = follow_times->value();
        break;
    case OpType::Freeze:
        select(freeze_mode, op.value ? "value" : "hit");
        if (op.value)
            freeze_value->setText(hex2(*op.value));
        break;
    case OpType::Shuffle:
        shuffle_window->setValue(op.window);
        break;
    case OpType::Shift:
        shift_dx->setValue(op.dx);
        shift_dy->setValue(op.dy);
        shift_wrap->setChecked(op.wrap);
        shift_fill->setText(hex2(op.value.value_or(0)));
        break;
    case OpType::Flip:
        select(flip_axis, axis_name(op.axis));
        break;
    case OpType::Levels:
        select(levels_curve, curve_name(op.curve));
        levels_amount->setValue(op.amount);
        levels_shown = levels_amount->value();
        break;
    case OpType::Filter:
        select(filter_kernel, kernel_name(op.kernel));
        break;
    case OpType::Stamp:
        stamp_from->setText(hexa(op.source, r.range.target));
        break;
    case OpType::Fill:
        fill_value->setText(hex2(op.value.value_or(0)));
        break;
    case OpType::Echo:
        echo_ago->setValue(op.frames_ago / 60.0);
        echo_ago_shown = echo_ago->value();
        break;
    case OpType::OpcodeSwap:
    case OpType::BranchFlip:
    case OpType::NopOut:
        break;
    case OpType::PointerSwap:
        swap_likely->setChecked(op.likely);
        swap_mutual->setChecked(op.mutual);
        break;
    case OpType::Kill:
        kill_from->setCurrentIndex(op.any ? 1 : op.showing ? 2 : 0);
        if (op.put_back) // a frame isn't "never"
            kill_back->setValue(std::max(0.02, op.put_back / 60.0));
        else
            kill_back->setValue(0);
        kill_back_shown = kill_back->value();
        break;
    case OpType::ScriptNudge:
        nudge_min->setValue(op.min);
        nudge_max->setValue(op.max);
        [[fallthrough]];
    case OpType::ScriptSwap:
        for (auto *c : { script_engine, nudge_engine })
        {
            int at = op.engine ? c->findData(QVariant::fromValue(qulonglong(*op.engine))) : 0;
            if (at < 0) // an engine this game hasn't found (another person's recipe): keep it
            {
                c->addItem(tr("The engine at ROM 0x%1 (not found in this game yet)").arg(*op.engine, 6, 16, QChar('0')),
                           QVariant::fromValue(qulonglong(*op.engine)));
                at = c->count() - 1;
            }
            c->setCurrentIndex(at);
        }
        break;
    case OpType::WordSwap:
        word_how->setCurrentIndex(!op.say.empty() ? 2 : op.scramble ? 1 : 0);
        word_say->setText(QString::fromStdString(op.say));
        break;
    case OpType::StateJump:
        if (op.engine && state_site->findData(QVariant::fromValue(qulonglong(*op.engine))) < 0)
            state_site->addItem(jumpNotFound(*op.engine), QVariant::fromValue(qulonglong(*op.engine)));
        state_site->setCurrentIndex(op.engine ? state_site->findData(QVariant::fromValue(qulonglong(*op.engine))) : 0);
        break;
    }

    const Trigger &t = r.when;
    select(when_combo, trigger_name(t.on_turn() ? TriggerType::TurnsTrue : t.type));
    every_frames->setValue(int(std::min<uint64_t>(t.every, INT_MAX)));
    chance->setValue(t.chance * 100.0);
    once_frame->setValue(int(std::min<uint64_t>(t.frame, INT_MAX)));
    hotkey->setValue(t.hotkey);
    every_notes->setValue(int(std::min<uint32_t>(t.every_notes, INT_MAX)));
    note_voice->setCurrentIndex(note_voice->findData(t.note.voice));
    note_instrument->setValue(t.note.instrument);
    window_enabled->setChecked(t.window.has_value());
    window_start->setValue(t.window ? int(std::min<uint64_t>(t.window->start, INT_MAX)) : 0);
    window_end->setValue(t.window ? int(std::min<uint64_t>(t.window->end, INT_MAX)) : 3600);
    auto key = [](const std::string &name, bool negated) { return name.empty() ? QString() : (negated ? "!" : "") + qs(name); };
    fillTriggers(key(t.only_while, t.only_while_not), key(t.turns, t.type == TriggerType::TurnsFalse));

    for (auto [k, check] : kind_checks)
        check->setChecked(r.behaviour & kind_bit(k));
    showing_check->setChecked(r.showing);
    select(role_combo, role_name(r.aim.role));
    in_functions->setChecked(r.aim.in_busy_functions);
    low_risk->setChecked(r.aim.low_risk);
    {
        QSignalBlocker quiet(class_mode); // no suggestion while loading
        select(class_mode, !r.aim.classes.empty() ? "only" : !r.aim.except.empty() ? "except" : "all");
    }
    for (auto [c, check] : class_checks)
    {
        auto &list = !r.aim.classes.empty() ? r.aim.classes : r.aim.except;
        check->setChecked(std::find(list.begin(), list.end(), c) != list.end());
    }

    count_spin->setValue(int(std::min(r.count, kMaxCount)));
    select(pick_combo, r.pick == Pick::Sticky ? "sticky" : "fresh");
    intensity_spin->setValue(r.intensity * 100.0);
    enabled_check->setChecked(r.enabled);
    avoid_check->setChecked(r.avoid_hot);
    select(test_first_combo, !r.test_first ? "" : *r.test_first ? "always" : "never");

    // The region last: choosing it locks the range fields to it.
    if (!r.region.empty() && regions.count(r.region))
        select(region_combo, qs(r.region));
}

// A mask that isn't all or one bit (from a recipe written by hand) gets an entry of its own.
void RuleEditor::selectBits(uint8_t bits)
{
    QSignalBlocker quiet(bits_combo);
    int i = bits_combo->findData(int(bits));
    if (i < 0)
    {
        bits_combo->addItem(tr("Only bits %1").arg(hex2(bits)), int(bits));
        i = bits_combo->count() - 1;
        bits_combo->setItemData(i, tr("Only the bits set in %1 change; the others stay as the game has them").arg(hex2(bits)),
                                Qt::ToolTipRole);
    }
    bits_combo->setCurrentIndex(i);
}

// The two places a rule names a memory trigger, "Only while" and "each time it turns": each of
// the game's triggers, true and not. One the rule names that the game doesn't have stays listed,
// saying so. Data: the name, "!" before it for not.
void RuleEditor::fillTriggers(const QString &gate, const QString &turning)
{
    TriggerList list{ triggers, scripted };
    auto missing = tr("The rule names a trigger this game doesn't have: it never fires. Make it on the Triggers page or in "
                      "the script, or pick another.");
    QSignalBlocker quiet(while_combo), still(turns_combo);
    while_combo->clear();
    while_combo->addItem(tr("Always (no trigger)"), QString());
    while_combo->setItemData(0, tr("The rule fires on its own timing, whatever the game is doing"), Qt::ToolTipRole);
    ui::addTriggers(while_combo, list, gate,
                    { "%1", tr("Not %1"), tr("Only in frames where %1"), tr("Only in frames where it is not so that %1"), missing });
    turns_combo->clear();
    ui::addTriggers(turns_combo, list, turning,
                    { tr("%1 turns true"), tr("%1 turns false"), tr("Fires in the first frame where %1"),
                      tr("Fires in the first frame where it is no longer so that %1"), missing });
    if (!turns_combo->count())
    {
        turns_combo->addItem(tr("This game has no triggers yet"), QString());
        turns_combo->setItemData(0, tr("Make one on the Workshop's Triggers page, then come back"), Qt::ToolTipRole);
    }
}

void RuleEditor::setTriggers(const MemoryTriggers &list, const std::vector<std::string> &from_script)
{
    triggers = list;
    scripted = from_script;
    fillTriggers(while_combo->currentData().toString(), turns_combo->currentData().toString());
    refresh();
}

// The combo keeps a recipe area as "area:<name>", so it can't be taken for one of the game's.
static const char *const kAreaKey = "area:";

void RuleEditor::setAreas(const std::vector<RecipeArea> &list)
{
    areas = list;
    QSignalBlocker quiet(region_combo);
    for (int i = region_combo->count() - 1; i > 0; i--)
        if (region_combo->itemData(i).toString().startsWith(kAreaKey))
            region_combo->removeItem(i);
    int at = 1; // after Custom range, before the game's
    for (auto &a : areas)
    {
        region_combo->insertItem(at, tr("%1 (%2)").arg(qs(a.name), target_name(a.where.target)), kAreaKey + qs(a.name));
        region_combo->setItemData(at, int(a.where.target) + 1, kMemoryRole);
        region_combo->setItemData(at++, tr("An area of this recipe: %1 in %2. The rule moves when the area does.")
                                            .arg(placeText(a.where), targetLabel(a.where.target)),
                                  Qt::ToolTipRole);
    }
    refresh(); // the Area row shows when it has something to offer
    if (!original.area.empty())
        if (int i = region_combo->findData(kAreaKey + qs(original.area)); i >= 0)
            region_combo->setCurrentIndex(i);
    regionChosen();
    refresh();
    fitToContents();
}

void RuleEditor::setOp(OpType op)
{
    select(op_combo, op_name(op));
    refresh();
}

void RuleEditor::setCompact(bool on)
{
    where_box->setVisible(!on);
    op_combo->setVisible(!on);
    where_line->setVisible(on);
    refresh();
    fitToContents();
}

std::optional<Region> RuleEditor::chosenPlace() const
{
    QString key = region_combo->currentData().toString();
    if (key.startsWith(kAreaKey))
    {
        for (auto &a : areas)
            if (qs(a.name) == key.mid(int(strlen(kAreaKey))))
                return a.where;
        return std::nullopt;
    }
    if (auto it = regions.find(key.toStdString()); it != regions.end())
        return it->second;
    return std::nullopt;
}

// The one chip setting the rule is on, or nothing.
const ChipSetting *RuleEditor::chipSetting() const
{
    auto t = target_of(target_combo);
    QString quiet;
    auto first = address(first_edit, "", t, sizes, quiet), last = address(last_edit, "", t, sizes, quiet);
    if (!is_chip(t) || !first || !last || *first != *last || *first < 0 || size_t(*first) >= chip_settings(t).size())
        return nullptr;
    return &chip_settings(t)[size_t(*first)];
}

// Random goes below 0 on a setting that goes both ways, where -1 is one step down (#93).
void RuleEditor::setRandomRange()
{
    auto setting = chipSetting();
    bool both = setting && setting->both_ways;
    if ((random_min->minimum() < 0) == both)
        return;
    QSignalBlocker a(random_min), b(random_max);
    for (auto s : { random_min, random_max })
        s->setMinimum(both ? -128 : 0);
    random_min->setToolTip(both ? tr("The setting becomes a random value from Lowest to Highest. Below 0 is the other way.")
                                : tr("Each byte becomes a random value from Lowest to Highest (0-255)"));
    random_max->setToolTip(random_min->toolTip());
}

void RuleEditor::regionChosen()
{
    // The arrow keys can land on a heading, which is nothing to pick: on to the next one.
    if (int i = region_combo->currentIndex(); region_combo->itemData(i, kHeadingRole).toBool())
    {
        int step = i < region_before ? -1 : 1;
        while (i > 0 && i < region_combo->count() &&
               (region_combo->itemData(i, kHeadingRole).toBool() ||
                !qobject_cast<QStandardItemModel *>(region_combo->model())->item(i)->isEnabled()))
            i += step;
        region_before = i;
        region_combo->setCurrentIndex(i < region_combo->count() ? i : region_before - step);
        return;
    }
    region_before = region_combo->currentIndex();
    auto where = chosenPlace();
    bool custom = !where;
    first_edit->setEnabled(custom);
    last_edit->setEnabled(custom);
    bits_combo->setEnabled(custom);
    if (custom)
        return;
    // The area says where, and what shape: the fields show it and can't be typed in.
    select(target_combo, target_name(where->target));
    first_edit->setText(hexa(where->first, where->target));
    last_edit->setText(hexa(where->last, where->target));
    select(shape_combo, where->rect ? "rect" : "range");
    selectBits(where->bits);
    if (where->rect)
    {
        rect_row->setValue(int(where->rect->row));
        rect_width->setValue(int(where->rect->width));
        rect_height->setValue(int(where->rect->height));
    }
}

RuleEditor::Built RuleEditor::build() const
{
    Built b;
    Rule &r = b.rule;
    QString &err = b.error;
    r = original; // salt and anything else the form doesn't show

    r.name = name_edit->text().trimmed().toStdString();
    if (r.name.empty())
        err = tr("name: give the rule a name");

    r.range.target = target_of(target_combo);
    QString place_key = region_combo->currentData().toString();
    r.region.clear();
    r.area.clear();
    r.rect.reset();
    if (auto where = chosenPlace())
    {
        set_place(r, *where); // a rectangle too
        if (place_key.startsWith(kAreaKey))
            r.area = place_key.mid(int(strlen(kAreaKey))).toStdString();
        else
            r.region = place_key.toStdString();
    }
    else if (shape_combo->currentData() == "rect")
    {
        auto first = address(first_edit, "from", r.range.target, sizes, err);
        set_rect(r, r.range.target, uint32_t(first.value_or(0)),
                 Rect{ uint32_t(rect_row->value()), uint32_t(rect_width->value()), uint32_t(rect_height->value()) });
        r.bits = uint8_t(bits_combo->currentData().toInt());
    }
    else
    {
        r.region.clear();
        // A range typed in one of the two is both, before it's left too (UX-35).
        auto is_range = [&](QLineEdit *e) { auto p = place_in(e, r.range.target, sizes); return p && p->range; };
        auto first = address(is_range(last_edit) ? last_edit : first_edit, "from", r.range.target, sizes, err);
        auto last = address(is_range(first_edit) ? first_edit : last_edit, "to", r.range.target, sizes, err, true);
        r.range.first = uint32_t(first.value_or(0));
        r.range.last = uint32_t(last.value_or(0));
        // A shape (UX-17) can't be drawn here yet: it stays while its memory and ends do.
        if (r.shape && (r.range.target != original.range.target || r.range.first != original.range.first ||
                        r.range.last != original.range.last))
            r.shape.reset();
        r.bits = uint8_t(bits_combo->currentData().toInt());
    }

    Op op;
    op.type = parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random);
    switch (op.type)
    {
    case OpType::Random:
        op.min = random_min->value();
        op.max = random_max->value();
        break;
    case OpType::Add:
        op.min = add_min->value();
        op.max = add_max->value();
        op.clamp = add_clamp->isChecked();
        break;
    case OpType::Bitflip:
        op.bits = bitflip_bits->value();
        if (bitflip_mode->currentData() == "mask")
            if (auto m = number(bitflip_mask, "mask", 0, 255, err))
                op.mask = uint8_t(*m);
        break;
    case OpType::Swap:
        op.width = swap_width->currentData().toInt();
        if (swap_mode->currentData() == "fixed")
        {
            op.a = uint32_t(address(swap_a, "address A", r.range.target, sizes, err).value_or(0));
            op.b = uint32_t(address(swap_b, "address B", r.range.target, sizes, err).value_or(0));
        }
        break;
    case OpType::Copy:
    {
        AddressRange from{ target_of(copy_target), 0, 0 };
        auto is_range = [&](QLineEdit *e) { auto p = place_in(e, from.target, sizes); return p && p->range; };
        from.first = uint32_t(address(is_range(copy_last) ? copy_last : copy_first, "copy from", from.target, sizes, err).value_or(0));
        from.last = uint32_t(address(is_range(copy_first) ? copy_first : copy_last, "copy to", from.target, sizes, err, true).value_or(0));
        op.from = from;
        op.length = uint32_t(copy_length->value());
        break;
    }
    case OpType::Follow:
    {
        auto named = regions.find(follow_area->currentData().toString().toStdString());
        AddressRange from{ target_of(follow_target), 0, 0 };
        if (named != regions.end())
        {
            from = named->second;
            op.width = int(from.length());
        }
        else
        {
            op.width = follow_width->currentData().toInt();
            from.first = uint32_t(number(follow_at, "address", 0, 0xFFFFFF, err).value_or(0));
            from.last = from.first + uint32_t(op.width) - 1;
        }
        op.from = from;
        op.follow = parse_follow(follow_how->currentData().toString().toStdString()).value_or(FollowHow::Scaled);
        op.amount = 1;
        op.max = 255;
        if (op.follow == FollowHow::Moves)
            op.amount = follow_times->value() == follow_times_shown ? original.op.amount : follow_times->value();
        if (op.follow == FollowHow::Scaled)
        {
            op.min = follow_min->value();
            op.max = follow_max->value();
            if (!follow_learn->isChecked())
            {
                // A file may give only one end and learn the other: it stays that way until its field is changed.
                bool one = original.op.type == OpType::Follow && !original.op.low != !original.op.high;
                if (!one || original.op.low || follow_low->value() != 0)
                    op.low = follow_low->value();
                if (!one || original.op.high || follow_high->value() != (original.op.width == 2 ? 0xFFFF : 0xFF))
                    op.high = follow_high->value();
            }
        }
        break;
    }
    case OpType::Freeze:
        if (freeze_mode->currentData() == "value")
            if (auto v = number(freeze_value, "value", 0, 255, err))
                op.value = uint8_t(*v);
        break;
    case OpType::Shuffle:
        op.window = shuffle_window->value();
        break;
    case OpType::Shift:
        op.dx = shift_dx->value();
        op.dy = shift_dy->value();
        op.wrap = shift_wrap->isChecked();
        if (!op.wrap)
            if (auto v = number(shift_fill, "fill", 0, 255, err))
                op.value = uint8_t(*v);
        break;
    case OpType::Flip:
        op.axis = parse_axis(flip_axis->currentData().toString().toStdString()).value_or(Axis::Horizontal);
        break;
    case OpType::Levels:
        op.curve = parse_curve(levels_curve->currentData().toString().toStdString()).value_or(Curve::Invert);
        op.amount = op.curve == Curve::Invert                  ? 0.0
                    : levels_amount->value() == levels_shown ? original.op.amount // more decimals than the field shows
                                                             : levels_amount->value();
        break;
    case OpType::Filter:
        op.kernel = parse_kernel(filter_kernel->currentData().toString().toStdString()).value_or(Kernel::Blur);
        break;
    case OpType::Stamp:
        op.source = uint32_t(address(stamp_from, "copy from", r.range.target, sizes, err).value_or(0));
        break;
    case OpType::Fill:
        if (auto v = number(fill_value, "value", 0, 255, err))
            op.value = uint8_t(*v);
        break;
    case OpType::Echo:
        op.frames_ago = echo_ago->value() == echo_ago_shown ? original.op.frames_ago // as loaded, whatever the field can show
                                                            : uint32_t(std::max(1L, std::lround(echo_ago->value() * 60.0)));
        break;
    case OpType::OpcodeSwap:
    case OpType::BranchFlip:
    case OpType::NopOut:
        break;
    case OpType::PointerSwap:
        op.likely = swap_likely->isChecked();
        op.mutual = swap_mutual->isChecked();
        break;
    case OpType::Kill:
        op.any = kill_from->currentIndex() == 1;
        op.showing = kill_from->currentIndex() == 2;
        op.put_back = kill_back->value() == kill_back_shown ? original.op.put_back // as loaded, whatever the field can show
                                                            : uint32_t(std::lround(kill_back->value() * 60.0));
        break;
    case OpType::ScriptSwap:
    case OpType::ScriptNudge:
    {
        auto *c = op.type == OpType::ScriptSwap ? script_engine : nudge_engine;
        auto data = c->currentData();
        if (data.isValid())
            op.engine = uint32_t(data.toULongLong());
        if (op.type == OpType::ScriptNudge)
        {
            op.min = nudge_min->value();
            op.max = nudge_max->value();
        }
        break;
    }
    case OpType::WordSwap:
        op.scramble = word_how->currentData() == "scramble";
        op.say = word_how->currentData() == "say" ? word_say->text().toStdString() : std::string();
        if (word_how->currentData() == "say" && typed_words(op.say).empty() && err.isEmpty())
            err = tr("words: type at least one, letters a to z");
        break;
    case OpType::StateJump:
        if (auto data = state_site->currentData(); data.isValid())
            op.engine = uint32_t(data.toULongLong());
        break;
    }
    r.op = op;

    Trigger t;
    t.type = parse_trigger(when_combo->currentData().toString().toStdString()).value_or(TriggerType::EveryFrames);
    switch (t.type)
    {
    case TriggerType::EveryFrames: t.every = uint32_t(every_frames->value()); break;
    case TriggerType::ChancePerFrame: t.chance = chance->value() / 100.0; break;
    case TriggerType::OnceAtFrame: t.frame = uint64_t(once_frame->value()); break;
    case TriggerType::Hotkey: t.hotkey = hotkey->value(); break;
    case TriggerType::Note:
        t.every_notes = uint32_t(every_notes->value());
        t.note = { note_voice->currentData().toInt(), note_instrument->value() };
        break;
    case TriggerType::AtLoad: break;
    case TriggerType::TurnsTrue:
    case TriggerType::TurnsFalse:
        if (QString on = turns_combo->currentData().toString(); on.startsWith('!'))
            t = { .type = TriggerType::TurnsFalse, .turns = on.mid(1).toStdString() };
        else
            t.turns = on.toStdString();
        break;
    }
    if (window_enabled->isChecked() && t.type != TriggerType::AtLoad)
        t.window = FrameWindow{ uint64_t(window_start->value()), uint64_t(window_end->value()) };
    if (QString gate = while_combo->currentData().toString(); !gate.isEmpty() && t.type != TriggerType::AtLoad && !t.on_turn())
    {
        t.only_while_not = gate.startsWith('!');
        t.only_while = gate.mid(t.only_while_not ? 1 : 0).toStdString();
    }
    r.when = t;

    r.count = uint32_t(count_spin->value());
    r.pick = pick_combo->currentData() == "sticky" ? Pick::Sticky : Pick::Fresh;
    r.intensity = intensity_spin->value() / 100.0;
    r.enabled = enabled_check->isChecked();
    r.avoid_hot = avoid_check->isChecked();
    r.test_first.reset();
    if (is_code_memory(r.range.target) && r.when.type != TriggerType::AtLoad) // nothing else is tested
        if (auto choice = test_first_combo->currentData().toString(); !choice.isEmpty())
            r.test_first = choice == "always";

    r.behaviour = 0;
    if (r.range.target == Target::WRAM && !is_area_op(op.type) && !is_state_op(op.type)) // else it's hidden
        for (auto [k, check] : kind_checks)
            if (check->isChecked())
                r.behaviour |= kind_bit(k);
    r.showing = r.range.target == Target::WRAM && !is_area_op(op.type) && !is_state_op(op.type) && showing_check->isChecked();

    // The aim, for ROM rules only; code ops always aim at opcodes.
    r.aim = {};
    // A pointer swap aims at jump tables, a kill at functions, a script op at script commands.
    if (r.range.target == Target::ROM && !is_jump_op(op.type) && !is_function_op(op.type) && !is_script_op(op.type) &&
        !is_word_op(op.type) &&
        !is_area_op(op.type)) // they fill a whole area: the section is hidden
    {
        if (!is_code_op(op.type))
            r.aim.role = parse_role(role_combo->currentData().toString().toStdString()).value_or(Role::Any);
        std::vector<OpClass> ticked;
        for (auto [c, check] : class_checks)
            if (check->isChecked())
                ticked.push_back(c);
        if (class_mode->currentData() == "only")
        {
            r.aim.classes = ticked;
            if (ticked.empty() && err.isEmpty())
                err = tr("instructions: tick at least one, or choose Any instruction");
        }
        else if (class_mode->currentData() == "except")
            r.aim.except = ticked;
        r.aim.in_busy_functions = in_functions->isChecked();
        r.aim.low_risk = low_risk->isChecked();
    }

    if (err.isEmpty())
        if (auto problem = validate_rule(r, sizes))
            err = qs(*problem);
    return b;
}

void RuleEditor::fitToContents()
{
    // As tall as the sections need, up to most of the screen; the rest scrolls.
    auto want = sections->sizeHint();
    // Room: the screen, less the summary and buttons below and the title bar above.
    auto m = layout()->contentsMargins();
    int inside = want.width() + scroll->verticalScrollBar()->sizeHint().width();
    summary_label->setMinimumHeight(summary_label->heightForWidth(inside)); // every line of it, clear of the rows above
    int chrome = summary_label->minimumHeight() + error_label->sizeHint().height() +
                 (try_line->isHidden() ? 0 : try_line->sizeHint().height()) + buttons->sizeHint().height() + m.top() + m.bottom() + 3 * std::max(layout()->spacing(), 6);
    int room = (screen() ? screen()->availableGeometry().height() : 900) - chrome - 64;
    scroll->setMinimumWidth(inside);
    scroll->setMinimumHeight(std::min(want.height(), room));
    adjustSize();
}

void RuleEditor::setTryer(RuleTryer *t)
{
    tryer = t;
    try_button->setVisible(t != nullptr);
    refresh();
}

void RuleEditor::showTryNews()
{
    auto news = tryer ? tryer->news() : RuleTryer::News{};
    if (news.text == try_line->text())
        return;
    try_line->setMessage(news.text, news.crashed ? ui::Tone::Warning : ui::Tone::Normal);
    try_line->setVisible(!news.text.isEmpty());
    fitToContents();
}

void RuleEditor::done(int result)
{
    try_timer->stop();
    if (tryer && std::exchange(tried, false))
        tryer->endTry(); // before the rule goes in the recipe: it starts from the game as it was
    QDialog::done(result);
}

void RuleEditor::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    fitToContents();
    QTimer::singleShot(0, this, [this] { fitToContents(); }); // after the first layout pass

}

Rule RuleEditor::rule() const
{
    return build().rule;
}

QString RuleEditor::error() const
{
    return build().error;
}

void RuleEditor::setAllRules(double value)
{
    all_rules = value;
    refresh();
}

void RuleEditor::setScriptEngines(const std::vector<std::pair<uint32_t, QString>> &engines)
{
    for (auto *c : { script_engine, nudge_engine })
    {
        auto keep = c->currentData();
        QSignalBlocker quiet(c);
        while (c->count() > 1)
            c->removeItem(1);
        for (auto &[site, label] : engines)
            c->addItem(label, QVariant::fromValue(qulonglong(site)));
        if (keep.isValid() && c->findData(keep) < 0) // someone else's rule: it keeps its engine
            c->addItem(tr("The engine at ROM 0x%1 (not found in this game yet)").arg(keep.toULongLong(), 6, 16, QChar('0')), keep);
        int at = keep.isValid() ? c->findData(keep) : 0;
        c->setCurrentIndex(at < 0 ? 0 : at);
        c->setEnabled(!engines.empty());
    }
    for (auto *note : { script_none, nudge_none })
        if (auto form = qobject_cast<QFormLayout *>(note->parentWidget()->layout()))
            form->setRowVisible(note, engines.empty()); // the whole row, so no gap is left
}

void RuleEditor::setStateJumps(const std::vector<std::pair<uint32_t, QString>> &jumps)
{
    auto keep = state_site->currentData();
    QSignalBlocker quiet(state_site);
    while (state_site->count() > 1)
        state_site->removeItem(1);
    for (auto &[site, label] : jumps)
    {
        state_site->addItem(label, QVariant::fromValue(qulonglong(site)));
        state_site->setItemData(state_site->count() - 1,
                                tr("Only the variables this jump of the game picks its routine by"), Qt::ToolTipRole);
    }
    if (keep.isValid() && state_site->findData(keep) < 0) // someone else's rule: it keeps its jump
        state_site->addItem(jumpNotFound(uint32_t(keep.toULongLong())), keep);
    state_site->setCurrentIndex(keep.isValid() ? state_site->findData(keep) : 0);
    state_site->setEnabled(!jumps.empty());
    if (auto form = qobject_cast<QFormLayout *>(state_none->parentWidget()->layout()))
        form->setRowVisible(state_none, jumps.empty());
}

void RuleEditor::setWords(const WordsKnown &known)
{
    QStringList some;
    for (auto &w : known.some)
        some << qs(w);
    words_known->setText(!known.looked  ? tr("Looking for the game's text…")
                         : !known.words ? tr("No text the app can read in this game: it knows English, written as letters. This rule "
                                             "does nothing here.")
                                        : tr("%1 words found in this game, such as %2.")
                                              .arg(QLocale().toString(qulonglong(known.words)), some.join(", ")));
    ui::setTone(words_known, known.looked && !known.words ? ui::Tone::Warning : ui::Tone::Secondary);
}

void RuleEditor::setRamKinds(std::vector<uint8_t> kinds)
{
    ram_kinds = std::move(kinds);
    refresh();
}

void RuleEditor::setRamShowing(std::vector<uint8_t> showing)
{
    ram_showing = std::move(showing);
    refresh();
}

void RuleEditor::countKinds(const Region &place)
{
    std::array<size_t, kRamKinds> many{};
    bool plain = !place.rect && !place.shape;
    for (size_t o = place.first; o <= place.last && o < ram_kinds.size(); o++)
        if (plain || place.contains(uint32_t(o)))
            many[ram_kinds[o]]++;
    const QString names[] = { tr("Still"), tr("Flag"), tr("Counter"), tr("Smooth"), tr("Jumpy") };
    for (auto [k, check] : kind_checks)
        check->setText(ram_kinds.empty() ? names[int(k)]
                                         : tr("%1 (%2)").arg(names[int(k)], QLocale().toString(qulonglong(many[size_t(k)]))));
    kinds_none->setVisible(ram_kinds.empty());
    size_t show = 0;
    for (size_t o = place.first; o <= place.last && o < ram_showing.size(); o++)
        show += ram_showing[o] && (plain || place.contains(uint32_t(o)));
    showing_check->setText(ram_showing.empty() ? tr("Only bytes that do something (none known yet)")
                                               : tr("Only bytes that do something (%1)").arg(QLocale().toString(qulonglong(show))));
}

void RuleEditor::refresh()
{
    // What follows Where (#69): code ops only for the ROM; leaving the ROM with one picked
    // moves to Random value and says why. Off the ROM they aren't listed at all (UX-4), and
    // are off as well, so the arrow keys and the wheel pass them by.
    {
        auto on = target_of(target_combo);
        auto view = qobject_cast<QListView *>(op_combo->view());
        if (auto model = qobject_cast<QStandardItemModel *>(op_combo->model()))
            for (auto t : kOps)
                if (!works_anywhere(t))
                {
                    bool fits = works_on(t, on);
                    int row = op_combo->findData(QString(op_name(t)));
                    auto item = model->item(row);
                    item->setEnabled(fits);
                    item->setToolTip(fits ? op_tip(t)
                                     : t == OpType::Echo
                                         ? op_tip(t) + "\n\n" + tr("Greyed: only corruption changes %1, so there is no past to go back to.").arg(target_name(on))
                                     : rom_only(t)
                                         ? op_tip(t) + "\n\n" + tr("Greyed: it works on the game's code. To use it, choose rom under Where.")
                                         : op_tip(t) + "\n\n" + tr("Greyed: it works on work RAM. To use it, choose wram under Where."));
                    if (view)
                        view->setRowHidden(row, !fits);
                }
        for (auto [row, only] : op_headings)
            if (view)
                view->setRowHidden(row, on != only);
        auto picked = parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random);
        if (!works_on(picked, on))
        {
            QSignalBlocker quiet(op_combo);
            op_combo->setCurrentIndex(op_combo->findData(QString(op_name(OpType::Random))));
            op_note->setText((picked == OpType::Echo
                                  ? tr("%1 works on memory the game itself changes: switched to Random value.")
                              : picked == OpType::Follow
                                  ? tr("%1 works on memory that changes while the game runs, not on the rom: switched to Random value.")
                              : rom_only(picked)
                                  ? tr("%1 works on the game's code, which only the rom has: switched to Random value.")
                                  : tr("%1 works on what the game keeps in wram only: switched to Random value."))
                                 .arg(op_label(picked)));
            op_note->show();
        }
        else if (op_note->isVisible() && picked != OpType::Random)
            op_note->hide();
    }
    op_pages->setCurrentIndex(page_index(parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random)));
    when_pages->setCurrentIndex(when_combo->currentIndex());
    bitflip_bits->setEnabled(bitflip_mode->currentData() == "bits");
    bitflip_mask->setEnabled(bitflip_mode->currentData() == "mask");
    swap_a->setEnabled(swap_mode->currentData() == "fixed");
    swap_b->setEnabled(swap_mode->currentData() == "fixed");
    freeze_value->setEnabled(freeze_mode->currentData() == "value");
    {
        bool address = follow_area->currentData().toString().isEmpty();
        for (auto w : std::initializer_list<QWidget *>{ follow_target, follow_at, follow_width })
            follow_form->setRowVisible(w, address);
        bool scaled = follow_how->currentData() == "scaled";
        follow_form->setRowVisible(follow_min, scaled);
        follow_form->setRowVisible(follow_max, scaled);
        follow_form->setRowVisible(follow_learn_row, scaled);
        follow_form->setRowVisible(follow_low, scaled && !follow_learn->isChecked());
        follow_form->setRowVisible(follow_high, scaled && !follow_learn->isChecked());
        follow_form->setRowVisible(follow_times, follow_how->currentData() == "moves");
    }
    shift_fill->setEnabled(!shift_wrap->isChecked());
    levels_amount->setEnabled(levels_curve->currentData() != QString(curve_name(Curve::Invert)));
    // Only the areas in the chosen memory are offered (UX-29), and a chip's settings (the row is
    // called Setting there: #88, #93); the row is there when it has something to offer. With one picked, the
    // addresses under it say nothing more, and go away.
    auto memory_now = target_of(target_combo);
    bool chip = is_chip(memory_now);
    auto setting = chipSetting();
    {
        auto view = qobject_cast<QListView *>(region_combo->view());
        auto model = qobject_cast<QStandardItemModel *>(region_combo->model());
        int offered = 0;
        for (int i = 1; i < region_combo->count(); i++)
        {
            int of = region_combo->itemData(i, kChipRole).toInt();
            if (of == 0)
                of = region_combo->itemData(i, kMemoryRole).toInt();
            bool shown = of == int(memory_now) + 1 || i == region_combo->currentIndex();
            if (view && model)
            {
                view->setRowHidden(i, !shown);
                model->item(i)->setEnabled(shown);
            }
            offered += shown;
        }
        region_combo->setItemText(0, chip ? tr("Any of them, by number") : tr("Custom range"));
        region_combo->setItemData(0, chip ? tr("Type the first and last setting's number yourself; the Memory page lists them")
                                          : tr("Type the first and last byte yourself"),
                                  Qt::ToolTipRole);
        where_form->setRowVisible(region_combo, offered > 0);
        if (auto label = qobject_cast<QLabel *>(where_form->labelForField(region_combo)))
            label->setText(chip ? tr("Setting") : tr("Area"));
        auto where = chosenPlace();
        QString note;
        if (where && is_chip(where->target) && region_combo->currentData(kChipRole).toInt())
            note = region_combo->currentData(Qt::ToolTipRole).toString().replace('\n', ' ');
        else if (chip)
            note = memory_now == Target::CPU
                       ? tr("Each byte is one setting of what the processor gets wrong. \"Wrong by\" says how much, and nothing is wrong "
                            "while it's 0. \"Wrong places\" picks which places, so a rule on it makes another broken game each time.")
                   : memory_now == Target::SOUND
                       ? tr("Each byte is one setting of what you hear; 0 leaves it as the game set it. Pick one by name "
                            "under Setting, or let the rule pick among a range of them. The Workshop's Sound page lets "
                            "you hear them first.")
                       : tr("Each byte is one setting of the picture chip; 0 leaves it as the game set it. "
                            "Pick one by name under Setting, or let the rule pick among a range of them.");
        place_note->setText(note);
        where_form->setRowVisible(place_note, !note.isEmpty());
        bool named = chip && where;
        where_form->setRowVisible(range_fields, !named);
        where_form->setRowVisible(shape_combo, !chip || shape_combo->currentData() == "rect");
        where_form->setRowVisible(bits_combo, !chip || bits_combo->currentData().toInt() != 0xFF);
    }
    // Moving, blurring or stamping a list of settings like a picture means nothing; Fill does.
    if (auto view = qobject_cast<QListView *>(op_combo->view()))
        for (auto t : { OpType::Shift, OpType::Flip, OpType::Levels, OpType::Filter, OpType::Stamp })
            view->setRowHidden(op_combo->findData(QString(op_name(t))),
                               chip && op_combo->currentData() != QString(op_name(t)));
    // A setting's values in words.
    setRandomRange();
    {
        auto say = [&](QLabel *label, const QString &text) {
            label->setText(text);
            if (auto form = qobject_cast<QFormLayout *>(label->parentWidget()->layout()))
                form->setRowVisible(label, !text.isEmpty());
        };
        auto words = [&](int v) {
            return qs(chip_value_text(memory_now, uint32_t(setting - chip_settings(memory_now).data()), v));
        };
        auto field = [&](const QLineEdit *e) {
            auto v = parse_number(e->text().toStdString());
            return setting && v && *v >= 0 && *v <= 255 ? tr("That is: %1.").arg(words(int(*v))) : QString();
        };
        say(random_words, setting ? tr("From: %1. To: %2.").arg(words(random_min->value()), words(random_max->value())) : QString());
        say(fill_words, field(fill_value));
        say(follow_words, setting && follow_how->currentData() == "scaled"
                              ? tr("From: %1. To: %2.").arg(words(follow_min->value() & 0xFF), words(follow_max->value() & 0xFF))
                              : QString());
        say(freeze_words, freeze_mode->currentData() == "value" ? field(freeze_value) : QString());
    }
    where_form->setRowVisible(rect_fields, shape_combo->currentData() == "rect");
    bool custom_range = region_combo->currentData().toString().isEmpty();
    bool rect = shape_combo->currentData() == "rect";
    shape_combo->setEnabled(custom_range);
    rect_fields->setEnabled(custom_range && rect);
    last_edit->setEnabled(custom_range && !rect);
    auto area_op = is_area_op(parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random));
    count_spin->setEnabled(!area_op); // area ops act on the whole area
    pick_combo->setEnabled(!area_op);
    bool rom = target_of(target_combo) == Target::ROM;
    auto op_type = parse_op(op_combo->currentData().toString().toStdString()).value_or(OpType::Random);
    bool code_op = is_code_op(op_type), jump_op = is_jump_op(op_type), function_op = is_function_op(op_type),
         script_op = is_script_op(op_type), state_op = is_state_op(op_type), word_op = is_word_op(op_type);
    aim_box->setEnabled(rom && !area_op);
    role_combo->setEnabled(!code_op);
    if (auto label = qobject_cast<QLabel *>(how_form->labelForField(count_spin)))
        label->setText(jump_op       ? tr("Entries each time")
                       : function_op ? tr("Functions each time")
                       : script_op   ? tr("Commands each time")
                       : word_op     ? tr("Words each time")
                       : state_op    ? tr("Variables each time")
                       : chip        ? tr("Settings each time")
                                     : tr("Bytes each time"));
    if (auto label = qobject_cast<QLabel *>(how_form->labelForField(pick_combo)))
        label->setText(jump_op       ? tr("Which entries")
                       : function_op ? tr("Which functions")
                       : script_op   ? tr("Which commands")
                       : word_op     ? tr("Which words")
                       : state_op    ? tr("Which variables")
                       : chip        ? tr("Which settings")
                                     : tr("Which bytes"));
    // One setting: how many and which are settled. And no change to a chip is dangerous or tested.
    how_form->setRowVisible(count_spin, !setting);
    how_form->setRowVisible(pick_combo, !setting);
    how_form->setRowVisible(avoid_row, !chip);
    how_form->setRowVisible(test_first_combo, !chip);
    count_spin->setToolTip(jump_op       ? tr("How many jump table entries it changes each time it fires")
                           : function_op ? tr("How many functions it turns off each time it fires")
                           : script_op   ? tr("How many script commands it changes each time it fires")
                           : word_op     ? tr("How many words it changes each time it fires. 100,000 is every word of any game, and "
                                              "Strength is then how many of them")
                           : state_op    ? tr("How many state variables it changes each time it fires")
                           : chip        ? tr("How many of the settings it changes each time it fires")
                                         : tr("How many bytes it changes each time it fires"));
    // Sections that don't apply are hidden, and the pages take only the room they need;
    // the dialog fits itself again when that changes.
    bool show_aim = rom && !area_op && !jump_op && !function_op && !script_op && !word_op, show_rect = rect;
    bool show_ram = target_of(target_combo) == Target::WRAM && !area_op && !state_op;
    bool layout_changed = aim_box->isVisibleTo(this) != show_aim || ram_box->isVisibleTo(this) != show_ram ||
                          shown_chip != (setting ? 2 : chip) ||
                          shown_page != op_pages->currentIndex() || shown_when_page != when_pages->currentIndex() ||
                          rect_fields->isVisibleTo(this) != show_rect;
    aim_box->setVisible(show_aim);
    ram_box->setVisible(show_ram);
    where_form->setRowVisible(rect_fields, show_rect);
    shown_chip = setting ? 2 : chip;
    shown_page = op_pages->currentIndex();
    shown_when_page = when_pages->currentIndex();
    if (layout_changed)
        QTimer::singleShot(0, this, [this] { fitToContents(); });
    for (auto [c, check] : class_checks)
        check->setEnabled(class_mode->currentData() != "all");
    bool at_load = when_combo->currentData() == QString(trigger_name(TriggerType::AtLoad));
    window_enabled->setEnabled(!at_load); // the run's start isn't a frame
    bool on_turn = when_combo->currentData() == QString(trigger_name(TriggerType::TurnsTrue));
    while_combo->setEnabled(!at_load && !on_turn); // nor has the game run yet; and one trigger is enough
    bool code = is_code_memory(target_of(target_combo));
    test_first_combo->setEnabled(code && !at_load);
    test_first_combo->setToolTip(
        !code     ? tr("Only ROM changes are tested ahead: going back after a crash undoes changes to other memory")
        : at_load ? tr("Changes made at the start aren't tested: the game hasn't run yet")
                  : tr("Whether each change first plays a little ahead, unseen, and only lands if the game survives "
                       "it. It then lands a moment after the rule fires. The Safety page says how far ahead (Look "
                       "ahead) and can turn off every test."));
    window_start->setEnabled(window_enabled->isChecked());
    window_end->setEnabled(window_enabled->isChecked());

    auto b = build();
    if (show_ram)
        countKinds(place_of(b.rule));
    {
        // Compact: one line for the place, since it was picked on the picture.
        QString name = qs(!b.rule.area.empty() ? b.rule.area : b.rule.region);
        QString place = tr("%1, %2").arg(targetLabel(b.rule.range.target), placeText(place_of(b.rule)));
        where_line->setText(name.isEmpty() ? tr("On %1.").arg(place) : tr("On %1: %2.").arg(name, place));
    }
    if (custom_range && rect)
    {
        QSignalBlocker quiet(last_edit);
        last_edit->setText(hexa(b.rule.range.last, b.rule.range.target)); // the rectangle's bottom-right byte
    }
    summary_label->setText(qs(describe_rule(b.rule)));
    if (scroll->minimumWidth() > 0 && summary_label->heightForWidth(scroll->minimumWidth()) != summary_label->minimumHeight())
        QTimer::singleShot(0, this, [this] { fitToContents(); }); // it wraps onto more lines, or fewer
    strength_note->setText(qs(describe_strength(b.rule, all_rules)));
    error_label->setText(b.error);
    error_icon->setVisible(!b.error.isEmpty());
    if (!b.error.isEmpty())
        error_icon->setPixmap(ui::pixmap("alert-circle", ui::toneColor(ui::Tone::Error, palette()),
                                         error_label->fontMetrics().height(), devicePixelRatioF()));
    buttons->button(QDialogButtonBox::Ok)->setEnabled(b.error.isEmpty());
    bool can = can_try(b.rule);
    try_button->setEnabled(b.error.isEmpty() && can);
    try_button->setToolTip(!can ? tr("%1 can't be tried: it takes the game running for a while. Add it and press Corrupt.").arg(op_label(b.rule.op.type))
                                : tr("Does this once in the running game, now, whatever its When. The next try, or closing "
                                     "this window, puts back what it changed. If it crashes the game within ten seconds, the game "
                                     "goes back to just before."));
}
