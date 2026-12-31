#include "doctest/doctest.h"
#include "corrupt/recipe_json.h"
#include "corrupt/picture_chip.h"
#include "corrupt/rule_text.h"
#include "RuleEditor.hpp"
#include "RuleTryer.hpp"
#include "UiKit.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QAbstractItemView>
#include <QStandardItemModel>
#include <QToolTip>

using namespace corrupt;

namespace
{

template <typename W>
W *child(RuleEditor &e, const char *name)
{
    auto w = e.findChild<W *>(name);
    REQUIRE_MESSAGE(w, name);
    return w;
}

void choose(RuleEditor &e, const char *combo, const QString &data)
{
    auto c = child<QComboBox>(e, combo);
    int i = c->findData(data);
    REQUIRE_MESSAGE(i >= 0, combo, " has no ", data.toStdString());
    c->setCurrentIndex(i);
}

bool ok_enabled(RuleEditor &e)
{
    return child<QDialogButtonBox>(e, "buttons")->button(QDialogButtonBox::Ok)->isEnabled();
}

// Every op and trigger type, with the optional bits set.
std::vector<Rule> sample_rules()
{
    std::vector<Rule> rules;
    auto base = [] {
        Rule r = default_rule();
        r.name = "sample";
        r.range = { Target::WRAM, 0x2000, 0x2FFF };
        return r;
    };

    Rule r = base();
    r.op = { .type = OpType::Add, .min = -3, .max = 5, .clamp = true };
    r.when = { .type = TriggerType::EveryFrames, .every = 30, .window = FrameWindow{ 60, 600 } };
    r.count = 4;
    r.pick = Pick::Sticky;
    r.intensity = 0.5;
    r.salt = 77;
    r.avoid_hot = true;
    rules.push_back(r);

    r = base();
    r.range = { Target::CGRAM, 0, 0x1FF };
    r.op = { .type = OpType::Random, .min = 16, .max = 31 };
    r.when = { .type = TriggerType::ChancePerFrame, .chance = 0.025 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Bitflip, .bits = 3 };
    r.when = { .type = TriggerType::OnceAtFrame, .frame = 900 };
    r.enabled = false;
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Bitflip, .mask = uint8_t(0x81) };
    r.when = { .type = TriggerType::Hotkey, .hotkey = 4 };
    rules.push_back(r);

    r = base(); // #99
    r.when = { .type = TriggerType::Note, .note = { .voice = 3, .instrument = 12 }, .every_notes = 4 };
    rules.push_back(r);
    r.when = { .type = TriggerType::Note };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Swap, .width = 2, .a = 0x0F00u, .b = 0x0F02u };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Swap, .width = 1 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Copy, .from = AddressRange{ Target::VRAM, 0x1000, 0x1FFF }, .length = 16 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Freeze, .value = uint8_t(0x63) };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Freeze };
    rules.push_back(r);

    r = base(); // #102
    r.op = { .type = OpType::Follow, .min = 200, .max = -3, .width = 1, .amount = 1, .from = AddressRange{ Target::WRAM, 0x123, 0x123 } };
    rules.push_back(r);
    r.op.low = 4;
    rules.push_back(r); // the high end is learned
    r.op.high = 90;
    rules.push_back(r);
    r.op.low.reset();
    rules.push_back(r);
    r.op = { .type = OpType::Follow, .max = 255, .width = 2, .amount = -1.5, .from = AddressRange{ Target::WRAM, 0x123, 0x124 },
             .follow = FollowHow::Moves };
    rules.push_back(r);
    r.op.amount = 1.0 / 16; // a character's steps in sixteenths (#104)
    rules.push_back(r);
    r.op.amount = 0.00390625; // finer than the field shows
    rules.push_back(r);
    r.op.follow = FollowHow::Same;
    r.op.amount = 1;
    rules.push_back(r);

    r = base();
    r.range = { Target::OAM, 0, 0x21F };
    r.op = { .type = OpType::Shuffle, .window = 12 };
    rules.push_back(r);

    r = base();
    r.range = { Target::WRAM, 0x0100, 0x01FF };
    r.region = "enemy_table";
    rules.push_back(r);

    // Rectangles and area ops.
    r = base();
    set_rect(r, Target::ROM, 0x1000, Rect{ 64, 16, 32 });
    r.op = { .type = OpType::Shift, .dx = 3, .dy = -2 };
    r.when = { .type = TriggerType::AtLoad };
    rules.push_back(r);

    r = base();
    set_rect(r, Target::WRAM, 0x2000, Rect{ 32, 8, 4 });
    r.op = { .type = OpType::Shift, .value = uint8_t(0x7F), .dx = -1, .wrap = false };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Flip, .axis = Axis::Vertical };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Levels, .curve = Curve::Posterize, .amount = 4 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Levels, .curve = Curve::Gamma, .amount = 2.5 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Levels, .curve = Curve::Invert };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Filter, .kernel = Kernel::Emboss };
    rules.push_back(r);

    r = base();
    set_rect(r, Target::WRAM, 0x2000, Rect{ 16, 4, 4 });
    r.op = { .type = OpType::Stamp, .source = 0x3000 };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Fill, .value = uint8_t(0xEA) };
    rules.push_back(r);

    r = base();
    r.op = { .type = OpType::Echo, .frames_ago = 47 }; // not a whole number of the field's steps
    rules.push_back(r);

    // Aimed ROM rules and code ops.
    r = base();
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op = { .type = OpType::Add, .min = -1, .max = 1 };
    r.aim = { .role = Role::Operand, .classes = { OpClass::Arith, OpClass::Compare } };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op = { .type = OpType::OpcodeSwap };
    r.when = { .type = TriggerType::AtLoad };
    r.aim = { .except = { OpClass::Stack, OpClass::Width } }; // the editor lists them in class order
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op = { .type = OpType::BranchFlip };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0x10000, 0x1FFFF };
    r.op = { .type = OpType::NopOut };
    r.aim = { .classes = { OpClass::Jump } };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op = { .type = OpType::Random, .min = 0, .max = 255 };
    r.aim = { .role = Role::Data };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFFF };
    r.op = { .type = OpType::PointerSwap };
    r.when = { .type = TriggerType::AtLoad };
    r.count = 3;
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFFF };
    r.op = { .type = OpType::PointerSwap, .likely = true, .mutual = true };
    r.when = { .type = TriggerType::Hotkey, .hotkey = 1 };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFFF };
    r.op = { .type = OpType::ScriptSwap };
    rules.push_back(r);

    r = base();
    r.range = { Target::ROM, 0, 0xFFFFF };
    r.op = { .type = OpType::ScriptNudge, .min = -3, .max = 2 };
    r.op.engine = 0x009A8E; // not among this game's engines: kept as it was
    rules.push_back(r);
    return rules;
}

Regions sample_regions()
{
    return { { "enemy_table", { Target::WRAM, 0x0100, 0x01FF } }, { "palette_shadow", { Target::WRAM, 0x0300, 0x04FF } } };
}

// Compare through the canonical JSON: it covers every saved field.
std::string as_json(const Rule &rule)
{
    Recipe r;
    r.name = "x";
    r.rules = { rule };
    return write_recipe(r);
}

void maybe_shot(RuleEditor &e, const char *name)
{
    if (auto dir = getenv("CORRUPT_SHOTS_DIR"))
    {
        QDir().mkpath(dir);
        QApplication::processEvents(); // the dialog fits itself after a change
        e.adjustSize();
        e.grab().save(QString("%1/%2.png").arg(dir, name));
    }
}

} // namespace

TEST_CASE("a rule goes through the editor unchanged, for every op and trigger")
{
    SizedMemory sizes;
    for (auto &rule : sample_rules())
    {
        RuleEditor e(rule, sample_regions(), sizes);
        CAPTURE(describe_rule(rule));
        CHECK(as_json(e.rule()) == as_json(rule));
        CHECK(e.rule().salt == rule.salt);
        CHECK(e.rule().avoid_hot == rule.avoid_hot);
        CHECK(e.error().isEmpty());
        CHECK(ok_enabled(e));
    }
}

TEST_CASE("aiming: only for the ROM, code ops aim at opcodes, and leaving out suggests width and stack")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    auto role = child<QComboBox>(e, "role");
    auto mode = child<QComboBox>(e, "class_mode");
    choose(e, "target", "wram");
    CHECK(!role->isEnabled());
    CHECK(!mode->isEnabled());

    choose(e, "target", "rom");
    child<QLineEdit>(e, "first")->setText("0x0");
    child<QLineEdit>(e, "last")->setText("0xFFFF");
    CHECK(role->isEnabled());
    choose(e, "role", "operand");
    CHECK(e.rule().aim.role == Role::Operand);

    choose(e, "class_mode", "except");
    CHECK(child<QCheckBox>(e, "class_width")->isChecked()); // suggested, not forced
    CHECK(child<QCheckBox>(e, "class_stack")->isChecked());
    CHECK(e.rule().aim.except == std::vector<OpClass>{ OpClass::Stack, OpClass::Width });
    child<QCheckBox>(e, "class_stack")->setChecked(false);
    CHECK(e.rule().aim.except == std::vector<OpClass>{ OpClass::Width });

    choose(e, "class_mode", "only");
    for (auto c : e.findChildren<QCheckBox *>())
        if (c->objectName().startsWith("class_"))
            c->setChecked(false);
    CHECK(!ok_enabled(e)); // "only" with nothing ticked picks nothing
    child<QCheckBox>(e, "class_branch")->setChecked(true);
    CHECK(ok_enabled(e));
    CHECK(e.rule().aim.classes == std::vector<OpClass>{ OpClass::Branch });

    choose(e, "op", "opcode_swap");
    CHECK(!role->isEnabled()); // code ops always aim at opcodes
    CHECK(e.rule().aim.role == Role::Any);
    CHECK(ok_enabled(e));
    maybe_shot(e, "rule-editor-aim");

    choose(e, "target", "wram");
    CHECK(!e.rule().aim.active());
    // opcode_swap is ROM only: leaving the ROM moves to Random value instead of a red error (#69)
    CHECK(child<QComboBox>(e, "op")->currentData().toString() == "random");
    CHECK(ok_enabled(e));
}

TEST_CASE("a pointer swap counts entries, has no aim, and keeps its two choices")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    e.show();
    choose(e, "target", "rom");
    child<QLineEdit>(e, "first")->setText("0x0");
    child<QLineEdit>(e, "last")->setText("0xFFFFF");
    choose(e, "op", "pointer_swap");
    QApplication::processEvents();
    CHECK(ok_enabled(e));
    CHECK_FALSE(child<QComboBox>(e, "role")->isVisible()); // it aims at jump tables, not the code map
    bool entries = false;
    for (auto label : e.findChildren<QLabel *>())
        entries |= label->isVisible() && label->text() == "Entries each time";
    CHECK(entries);
    CHECK_FALSE(e.rule().aim.active());
    child<QCheckBox>(e, "swap_likely")->setChecked(true);
    child<QCheckBox>(e, "swap_mutual")->setChecked(true);
    CHECK(e.rule().op.likely);
    CHECK(e.rule().op.mutual);
    CHECK(child<QLabel>(e, "summary")->text().contains("swap pointers both ways"));
    maybe_shot(e, "rule-editor-pointer-swap");
    choose(e, "target", "wram");
    CHECK(!ok_enabled(e)); // ROM only
}

TEST_CASE("a rectangle is drawn from its corner, row width and size; area ops need no count")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    choose(e, "target", "rom");
    child<QLineEdit>(e, "first")->setText("0x8000");
    choose(e, "shape", "rect");
    child<QSpinBox>(e, "rect_row")->setValue(64);
    child<QSpinBox>(e, "rect_width")->setValue(16);
    child<QSpinBox>(e, "rect_height")->setValue(8);
    CHECK_FALSE(child<QLineEdit>(e, "last")->isEnabled()); // follows from the rectangle
    choose(e, "op", "shift");
    child<QSpinBox>(e, "shift_dx")->setValue(5);
    CHECK_FALSE(child<QSpinBox>(e, "count")->isEnabled());
    auto r = e.rule();
    REQUIRE(r.rect);
    CHECK(r.range.first == 0x8000);
    CHECK(r.range.last == 0x8000 + 7 * 64 + 15);
    CHECK(r.rect->width == 16);
    CHECK(r.op.type == OpType::Shift);
    CHECK(r.op.dx == 5);
    CHECK(e.error().isEmpty());

    choose(e, "shape", "range"); // back to a plain range
    child<QLineEdit>(e, "last")->setText("0x80FF");
    CHECK_FALSE(e.rule().rect);
    choose(e, "op", "random");
    CHECK(child<QSpinBox>(e, "count")->isEnabled());
    maybe_shot(e, "rule-editor-rect");
}

TEST_CASE("editing fields builds the matching rule")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    child<QLineEdit>(e, "name")->setText("palette chaos");
    choose(e, "target", "cgram");
    child<QLineEdit>(e, "first")->setText("0x20");
    child<QLineEdit>(e, "last")->setText("$3F");
    choose(e, "op", "add");
    child<QSpinBox>(e, "add_min")->setValue(-4);
    child<QSpinBox>(e, "add_max")->setValue(4);
    choose(e, "when", "chance_per_frame");
    child<QDoubleSpinBox>(e, "chance")->setValue(5.0); // percent
    child<QSpinBox>(e, "count")->setValue(3);

    Rule r = e.rule();
    CHECK(r.name == "palette chaos");
    CHECK(r.range.target == Target::CGRAM);
    CHECK(r.range.first == 0x20u);
    CHECK(r.range.last == 0x3Fu);
    CHECK(r.region.empty());
    CHECK(r.op.type == OpType::Add);
    CHECK(r.op.min == -4);
    CHECK(r.op.max == 4);
    CHECK(r.when.type == TriggerType::ChancePerFrame);
    CHECK(r.when.chance == doctest::Approx(0.05));
    CHECK(r.count == 3u);
    CHECK(ok_enabled(e));
    CHECK(child<QLabel>(e, "summary")->text().toStdString() == describe_rule(r));
    maybe_shot(e, "rule-editor-add");
}

TEST_CASE("an address outside the target disables OK and says why")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    choose(e, "target", "oam");
    child<QLineEdit>(e, "first")->setText("0");
    child<QLineEdit>(e, "last")->setText("0x300");
    CHECK_FALSE(ok_enabled(e));
    auto text = child<QLabel>(e, "error")->text();
    CHECK(text.contains("oam"));
    CHECK(text.contains("0x220")); // the target's size
    maybe_shot(e, "rule-editor-error");

    child<QLineEdit>(e, "last")->setText("0x21F");
    CHECK(ok_enabled(e));
    CHECK(child<QLabel>(e, "error")->text().isEmpty());
}

TEST_CASE("From and To take addresses and ranges as RAM maps write them (UX-35)")
{
    SizedMemory sizes;
    sizes.sizes[size_t(Target::ROM)] = 0x80000;
    RuleEditor e(default_rule(), {}, sizes);
    auto first = child<QLineEdit>(e, "first");
    auto last = child<QLineEdit>(e, "last");
    auto range = [&] { return std::pair{ e.rule().range.first, e.rule().range.last }; };
    auto paste = [](QLineEdit *field, const char *text) {
        field->selectAll();
        field->insert(text);
    };

    paste(first, "$7E160E-$7E1619"); // settled at once, in both fields
    CHECK(first->text() == "0x0160E");
    CHECK(last->text() == "0x01619");
    CHECK(range() == std::pair{ 0x160Eu, 0x1619u });
    CHECK(ok_enabled(e));
    paste(last, "$7E161F"); // one address: that end only
    CHECK(range() == std::pair{ 0x160Eu, 0x161Fu });
    paste(last, "7E:0100-7E:01FF"); // a range in To is both too
    CHECK(range() == std::pair{ 0x100u, 0x1FFu });

    // Typed key by key: read as it stands, rewritten on leaving.
    first->selectAll();
    for (QChar c : QString("$7E0072+4"))
    {
        QKeyEvent key(QEvent::KeyPress, 0, Qt::NoModifier, QString(c));
        QApplication::sendEvent(first, &key);
    }
    CHECK(first->text() == "$7E0072+4");
    CHECK(range() == std::pair{ 0x72u, 0x75u });
    CHECK(ok_enabled(e));
    emit first->editingFinished();
    CHECK(first->text() == "0x00072");
    CHECK(last->text() == "0x00075");

    // An address in work RAM moves the rule there; the other end is all of it.
    child<QComboBox>(e, "target")->setCurrentIndex(child<QComboBox>(e, "target")->findData("rom"));
    paste(first, "$7E160E");
    CHECK(e.rule().range.target == Target::WRAM);
    CHECK(range() == std::pair{ 0x160Eu, 0x1FFFFu });
    CHECK(ok_enabled(e));

    // The copy source too; an address of a fixed swap has to be in the rule's own memory.
    choose(e, "op", "copy");
    choose(e, "copy_target", "vram");
    paste(child<QLineEdit>(e, "copy_first"), "$7F0000-$7F00FF");
    REQUIRE(e.rule().op.from);
    CHECK(e.rule().op.from->target == Target::WRAM);
    CHECK(e.rule().op.from->first == 0x10000u);
    CHECK(e.rule().op.from->last == 0x100FFu);
    choose(e, "target", "vram");
    first->setText("0");
    last->setText("0xFFFF");
    choose(e, "op", "swap");
    choose(e, "swap_mode", "fixed");
    child<QLineEdit>(e, "swap_a")->setText("$7E160E");
    emit child<QLineEdit>(e, "swap_a")->editingFinished();
    CHECK(child<QLineEdit>(e, "swap_a")->text() == "$7E160E"); // not the last byte of vram
    CHECK_FALSE(ok_enabled(e));
    CHECK(e.error().contains("wram"));
}

TEST_CASE("From and To clamp to the memory on leaving them; picking a memory fills its whole range (UX-3)")
{
    SizedMemory sizes;
    sizes.sizes[size_t(Target::ROM)] = 0x100000; // a 1 MB game
    RuleEditor e(default_rule(), {}, sizes);
    auto first = child<QLineEdit>(e, "first");
    auto last = child<QLineEdit>(e, "last");
    auto target = child<QComboBox>(e, "target");
    auto pick = [&](const char *name) { // as by hand: activated, not only the index
        int i = target->findData(name);
        REQUIRE(i >= 0);
        target->setCurrentIndex(i);
        emit target->activated(i);
    };

    pick("oam");
    CHECK(e.rule().range.first == 0u);
    CHECK(e.rule().range.last == 0x21Fu);
    CHECK(ok_enabled(e));
    pick("rom");
    CHECK(e.rule().range.last == 0xFFFFFu); // this game's ROM, not a nominal size
    pick("wram");
    CHECK(e.rule().range.last == 0x1FFFFu);

    last->setText("0x30000"); // past the end: an error while typing...
    CHECK_FALSE(ok_enabled(e));
    emit last->editingFinished(); // ...and its last byte on leaving
    CHECK(e.rule().range.last == 0x1FFFFu);
    CHECK(ok_enabled(e));
    first->setText("0x1FFFF0");
    emit first->editingFinished();
    CHECK(e.rule().range.first == 0x1FFFFu);
    first->setText("-5"); // below the start: its first byte
    emit first->editingFinished();
    CHECK(e.rule().range.first == 0u);
    first->setText("0x2g00"); // not a number: left for the error line
    emit first->editingFinished();
    CHECK(first->text() == "0x2g00");
    CHECK_FALSE(ok_enabled(e));
    first->setText("0x1000");
    emit first->editingFinished();
    CHECK(e.rule().range.first == 0x1000u); // inside: untouched

    choose(e, "op", "copy"); // the copy source clamps to its own memory
    choose(e, "copy_target", "cgram");
    auto copy_last = child<QLineEdit>(e, "copy_last");
    copy_last->setText("0xFFFF");
    emit copy_last->editingFinished();
    REQUIRE(e.rule().op.from);
    CHECK(e.rule().op.from->last == 0x1FFu);

    // Loading a rule, or choosing the memory in code, keeps the rule's own range.
    Rule r = default_rule();
    r.range = { Target::VRAM, 0x1000, 0x10FF };
    RuleEditor loaded(r, {}, sizes);
    CHECK(loaded.rule().range.first == 0x1000u);
    CHECK(loaded.rule().range.last == 0x10FFu);
}

TEST_CASE("text that isn't a number is an error, not a zero")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    child<QLineEdit>(e, "first")->setText("0x2g00");
    CHECK_FALSE(ok_enabled(e));
    CHECK(child<QLabel>(e, "error")->text().contains("from"));
}

TEST_CASE("a game without save RAM can't take an sram rule")
{
    SizedMemory sizes;
    sizes.sizes[size_t(Target::SRAM)] = 0;
    RuleEditor e(default_rule(), {}, sizes);
    choose(e, "target", "sram");
    child<QLineEdit>(e, "first")->setText("0");
    child<QLineEdit>(e, "last")->setText("0xFF");
    CHECK_FALSE(ok_enabled(e));
}

TEST_CASE("a memory the game lacks isn't offered; a loaded rule on it keeps it, greyed, saying why (UX-4)")
{
    SizedMemory sizes;
    sizes.sizes[size_t(Target::SRAM)] = 0;
    auto hidden = [](RuleEditor &e, const char *combo, const char *target) {
        auto c = child<QComboBox>(e, combo);
        return qobject_cast<QListView *>(c->view())->isRowHidden(c->findData(QString(target)));
    };
    auto item = [](RuleEditor &e, const char *combo, const char *target) {
        auto c = child<QComboBox>(e, combo);
        return qobject_cast<QStandardItemModel *>(c->model())->item(c->findData(QString(target)));
    };
    {
        RuleEditor e(default_rule(), {}, sizes); // a work RAM rule
        for (auto combo : { "target", "copy_target" })
        {
            INFO(combo);
            CHECK(hidden(e, combo, "sram"));
            CHECK_FALSE(item(e, combo, "sram")->isEnabled());
            CHECK_FALSE(hidden(e, combo, "wram"));
            CHECK_FALSE(hidden(e, combo, "rom"));
            CHECK(item(e, combo, "rom")->isEnabled());
        }
    }
    {
        Rule r = default_rule();
        r.range = { Target::SRAM, 0, 0xFF };
        RuleEditor e(r, {}, sizes); // a recipe made for another game
        CHECK(child<QComboBox>(e, "target")->currentData().toString() == "sram");
        CHECK_FALSE(hidden(e, "target", "sram"));
        CHECK_FALSE(item(e, "target", "sram")->isEnabled());
        CHECK(item(e, "target", "sram")->toolTip().contains("this game has no"));
        CHECK_FALSE(ok_enabled(e));
        choose(e, "target", "wram"); // and can be moved to a memory the game has
        CHECK(ok_enabled(e));
    }
    {
        SizedMemory none; // no game yet: every size is 0, so nothing to go by
        for (auto &n : none.sizes)
            n = 0;
        RuleEditor e(default_rule(), {}, none);
        CHECK_FALSE(hidden(e, "target", "sram"));
        CHECK(item(e, "target", "sram")->isEnabled());
    }
}

TEST_CASE("a named region fills the range and is kept for saving")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    choose(e, "region", "palette_shadow");
    Rule r = e.rule();
    CHECK(r.region == "palette_shadow");
    CHECK(r.range.target == Target::WRAM);
    CHECK(r.range.first == 0x300u);
    CHECK(r.range.last == 0x4FFu);
    CHECK_FALSE(child<QLineEdit>(e, "first")->isEnabled());
    CHECK(child<QLineEdit>(e, "first")->text() == "0x00300");

    choose(e, "region", "");
    CHECK(e.rule().region.empty());
    CHECK(child<QLineEdit>(e, "first")->isEnabled());
    CHECK(e.rule().range.first == 0x300u); // the range stays as a starting point
}

TEST_CASE("the picture chip (#88): a memory like the others; its settings are places under Area, only while it is the memory")
{
    SizedMemory sizes;
    Rule r = default_rule();
    r.name = "roll";
    RuleEditor e(r, {}, sizes);
    e.show();
    auto memory = child<QComboBox>(e, "target");
    auto area = child<QComboBox>(e, "region");
    auto note = child<QLabel>(e, "place_note");
    int picture = memory->findData("picture");
    REQUIRE(picture >= 0);
    CHECK(memory->itemText(picture).startsWith("picture"));
    CHECK(memory->itemData(picture, Qt::ToolTipRole).toString().contains("nothing here can crash it"));

    // On work RAM, with no areas of the game's: no Area row, nothing of the chip's offered.
    CHECK_FALSE(area->isVisible());
    CHECK_FALSE(note->isVisible());
    auto model = qobject_cast<QStandardItemModel *>(area->model());
    auto view = qobject_cast<QListView *>(area->view());
    REQUIRE(model);
    REQUIRE(view);
    int lean = area->findData("Lean");
    REQUIRE(lean > 0);
    CHECK_FALSE(model->item(lean)->isEnabled());
    CHECK(view->isRowHidden(lean));

    // Picked by hand: all of it, and the settings are offered, each saying what it does.
    memory->setCurrentIndex(picture);
    emit memory->activated(picture);
    CHECK(e.error().isEmpty());
    CHECK(e.rule().range.target == Target::PICTURE);
    CHECK(e.rule().range.first == 0u);
    CHECK(e.rule().range.last == kPictureBytes - 1);
    CHECK(area->isVisible());
    CHECK(note->isVisible());
    CHECK(note->text().contains("0 leaves it as the game set it"));
    CHECK(model->item(lean)->isEnabled());
    CHECK_FALSE(view->isRowHidden(lean));
    CHECK(area->itemData(lean, Qt::ToolTipRole).toString().contains("leans right"));
    for (auto &setting : picture_settings())
        CHECK_MESSAGE(area->findData(QString(setting.name)) > 0, setting.name);
    CHECK(area->findData("Whole picture: place") > 0);
    CHECK(area->itemData(area->findData("Slabs"), Qt::ToolTipRole).toString().contains("3 settings"));

    // One setting: the rule is on that byte, by name, and Random starts on values worth trying.
    int mode = area->findData("Mode");
    area->setCurrentIndex(mode);
    emit area->activated(mode);
    Rule on_mode = e.rule();
    CHECK(e.error().isEmpty());
    CHECK(on_mode.region == "Mode");
    CHECK(on_mode.range.target == Target::PICTURE);
    CHECK(on_mode.range.first == picture::Mode);
    CHECK(on_mode.range.last == picture::Mode);
    CHECK(on_mode.op.type == OpType::Random);
    CHECK(on_mode.op.min == 1);
    CHECK(on_mode.op.max == 8);
    CHECK(note->text().contains("background mode 0 to 7"));
    CHECK(describe_rule(on_mode).find("picture · Mode: random, mode 0 to mode 7") != std::string::npos);
    CHECK(ui::audit(&e).isEmpty());

    // It opens as it was saved, and comes back out the same.
    auto parsed = parse_recipe(write_recipe(Recipe{ .name = "x", .rules = { on_mode } }), {});
    REQUIRE(parsed.recipe);
    RuleEditor again(parsed.recipe->rules[0], {}, sizes);
    again.show();
    CHECK(child<QComboBox>(again, "region")->currentData().toString() == "Mode");
    CHECK(child<QComboBox>(again, "region")->isVisible());
    CHECK(write_recipe(Recipe{ .name = "x", .rules = { again.rule() } }) == write_recipe(Recipe{ .name = "x", .rules = { on_mode } }));

    // Back to a typed range frees the memory; off picture the settings go again.
    area->setCurrentIndex(0);
    CHECK(memory->isEnabled());
    memory->setCurrentIndex(memory->findData("wram"));
    emit memory->activated(memory->currentIndex());
    CHECK_FALSE(model->item(lean)->isEnabled());
    CHECK_FALSE(area->isVisible());
    CHECK_FALSE(note->isVisible());
}

TEST_CASE("a rule on a shape keeps it while its memory and ends stay; typing other ends makes it a range (UX-17)")
{
    SizedMemory sizes;
    Rule shaped = default_rule();
    set_shape(shaped, Target::WRAM, Shape::of_runs({ { 0x102, 0x103 }, { 0x10A, 0x10D } }, 8));
    RuleEditor e(shaped, {}, sizes);
    CHECK(child<QLineEdit>(e, "first")->text() == "0x00102");
    Rule kept = e.rule();
    REQUIRE(kept.shape);
    CHECK(*kept.shape == *shaped.shape);
    CHECK(placeText(place_of(kept)).contains("6 bytes in a shape"));

    child<QLineEdit>(e, "last")->setText("0x00200");
    Rule typed = e.rule();
    CHECK_FALSE(typed.shape);
    CHECK(typed.range.first == 0x102u);
    CHECK(typed.range.last == 0x200u);
}

TEST_CASE("op-specific choices: fixed swap, xor mask, freeze value, copy source, window")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);

    choose(e, "op", "swap");
    choose(e, "swap_mode", "fixed");
    child<QLineEdit>(e, "swap_a")->setText("0x0F00");
    child<QLineEdit>(e, "swap_b")->setText("0x0F02");
    choose(e, "swap_width", "2");
    Rule r = e.rule();
    REQUIRE(r.op.a);
    REQUIRE(r.op.b);
    CHECK(*r.op.a == 0x0F00u);
    CHECK(*r.op.b == 0x0F02u);
    CHECK(r.op.width == 2);
    maybe_shot(e, "rule-editor-swap");

    choose(e, "op", "bitflip");
    choose(e, "bitflip_mode", "mask");
    child<QLineEdit>(e, "bitflip_mask")->setText("0x81");
    r = e.rule();
    REQUIRE(r.op.mask);
    CHECK(*r.op.mask == 0x81);

    choose(e, "op", "freeze");
    choose(e, "freeze_mode", "value");
    child<QLineEdit>(e, "freeze_value")->setText("99");
    r = e.rule();
    REQUIRE(r.op.value);
    CHECK(*r.op.value == 99);
    child<QLineEdit>(e, "freeze_value")->setText("300");
    CHECK_FALSE(ok_enabled(e));

    choose(e, "op", "copy");
    choose(e, "copy_target", "vram");
    child<QLineEdit>(e, "copy_first")->setText("0x1000");
    child<QLineEdit>(e, "copy_last")->setText("0x10FF");
    child<QSpinBox>(e, "copy_length")->setValue(32);
    r = e.rule();
    REQUIRE(r.op.from);
    CHECK(r.op.from->target == Target::VRAM);
    CHECK(r.op.from->last == 0x10FFu);
    CHECK(r.op.length == 32u);
    CHECK(ok_enabled(e));

    child<QCheckBox>(e, "window_enabled")->setChecked(true);
    child<QSpinBox>(e, "window_start")->setValue(600);
    child<QSpinBox>(e, "window_end")->setValue(100);
    CHECK_FALSE(ok_enabled(e)); // start after end
    child<QSpinBox>(e, "window_end")->setValue(1200);
    r = e.rule();
    REQUIRE(r.when.window);
    CHECK(r.when.window->start == 600u);
    CHECK(r.when.window->end == 1200u);
    CHECK(ok_enabled(e));
}

TEST_CASE("an empty name is not allowed")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    child<QLineEdit>(e, "name")->setText("  ");
    CHECK_FALSE(ok_enabled(e));
    CHECK(child<QLabel>(e, "error")->text().contains("name"));
}

TEST_CASE("work RAM by behaviour: ticks with how many there are in the place, kept both ways (#96)")
{
    SizedMemory sizes;
    Rule r = default_rule();
    r.range = { Target::WRAM, 0x100, 0x1FF };
    r.op = {};
    r.op.type = OpType::Random;
    r.op.max = 255;
    RuleEditor e(r, sample_regions(), sizes);
    e.show();
    auto smooth = child<QCheckBox>(e, "kind_smooth"), flag = child<QCheckBox>(e, "kind_flag");
    CHECK(smooth->isVisible());
    CHECK(child<QLabel>(e, "kinds_none")->isVisible()); // nothing watched yet
    std::vector<uint8_t> kinds(0x20000, uint8_t(RamKind::Still));
    kinds[0x100] = kinds[0x1FF] = kinds[0x200] = uint8_t(RamKind::Smooth);
    e.setRamKinds(kinds);
    CHECK_FALSE(child<QLabel>(e, "kinds_none")->isVisible());
    CHECK(smooth->text() == "Smooth (2)");
    CHECK(flag->text() == "Flag (0)");
    CHECK(e.rule().behaviour == 0);
    smooth->setChecked(true);
    flag->setChecked(true);
    CHECK(e.rule().behaviour == (kind_bit(RamKind::Smooth) | kind_bit(RamKind::Flag)));
    CHECK(ok_enabled(e));
    if (qEnvironmentVariableIsSet("CORRUPT_SHOTS_DIR"))
    {
        for (int i = 0; i < 5; i++)
            QApplication::processEvents(); // it fits itself to what it shows
        e.grab().save(QDir(qEnvironmentVariable("CORRUPT_SHOTS_DIR")).filePath("rule-editor-behaviour.png"));
    }
    // Or by what they do (#114).
    auto showing = child<QCheckBox>(e, "showing");
    CHECK(showing->text().contains("none known yet"));
    std::vector<uint8_t> shows(0x20000, 0);
    shows[0x100] = shows[0x120] = shows[0x3000] = 1;
    e.setRamShowing(shows);
    CHECK(showing->text() == "Only bytes that do something (2)");
    CHECK_FALSE(e.rule().showing);
    showing->setChecked(true);
    CHECK(e.rule().showing);
    CHECK(ok_enabled(e));
    RuleEditor again(e.rule(), sample_regions(), sizes);
    CHECK(as_json(again.rule()) == as_json(e.rule()));
    choose(e, "op", "fill"); // the whole area: nothing to pick among
    CHECK_FALSE(smooth->isVisible());
    CHECK(e.rule().behaviour == 0);
    CHECK_FALSE(e.rule().showing);
    choose(e, "op", "random");
    CHECK(smooth->isVisible());
    choose(e, "target", "vram");
    CHECK_FALSE(smooth->isVisible());
    CHECK(e.rule().behaviour == 0);
}

TEST_CASE("low-risk changes only: a ROM aim, explained in view, kept both ways (#77)")
{
    SizedMemory sizes;
    Rule r = default_rule();
    r.range = { Target::ROM, 0, 0xFFFF };
    r.op.type = OpType::BranchFlip;
    RuleEditor e(r, sample_regions(), sizes);
    auto low = child<QCheckBox>(e, "low_risk");
    CHECK_FALSE(low->isChecked());
    CHECK(child<QLabel>(e, "low_risk_note")->text().contains("rarely stopped the game"));
    CHECK(low->accessibleDescription().contains("ways the code never took"));
    low->setChecked(true);
    CHECK(e.rule().aim.low_risk);
    CHECK(ok_enabled(e));
    RuleEditor again(e.rule(), sample_regions(), sizes);
    CHECK(child<QCheckBox>(again, "low_risk")->isChecked());
    CHECK(as_json(again.rule()) == as_json(e.rule()));
    maybe_shot(again, "rule-editor-low-risk");
}

TEST_CASE("avoid dangerous bytes is a checkbox, kept both ways")
{
    SizedMemory sizes;
    Rule r = default_rule();
    RuleEditor e(r, sample_regions(), sizes);
    auto avoid = child<QCheckBox>(e, "avoid_hot");
    CHECK_FALSE(avoid->isChecked());
    CHECK_FALSE(avoid->toolTip().isEmpty());
    avoid->setChecked(true);
    CHECK(e.rule().avoid_hot);

    r.avoid_hot = true;
    RuleEditor again(r, sample_regions(), sizes);
    CHECK(child<QCheckBox>(again, "avoid_hot")->isChecked());
    child<QCheckBox>(again, "avoid_hot")->setChecked(false);
    CHECK_FALSE(again.rule().avoid_hot);
    maybe_shot(again, "rule-editor-avoid");
}

TEST_CASE("test before it lands: a choice for ROM rules, greyed for the rest")
{
    SizedMemory sizes;
    Rule r = default_rule();
    r.range = { Target::ROM, 0x100, 0x1FF };
    r.when = { .type = TriggerType::EveryFrames, .every = 60 };
    RuleEditor e(r, sample_regions(), sizes);
    auto test = child<QComboBox>(e, "test_first");
    CHECK(test->isEnabled());
    CHECK(test->currentText() == "As the recipe says");
    CHECK(test->toolTip().contains("only lands if the game survives"));
    for (int i = 0; i < test->count(); i++)
        CHECK_FALSE(test->itemData(i, Qt::ToolTipRole).toString().isEmpty());
    CHECK_FALSE(e.rule().test_first);
    test->setCurrentIndex(test->findData("never"));
    CHECK(e.rule().test_first == false);
    test->setCurrentIndex(test->findData("always"));
    CHECK(e.rule().test_first == true);
    maybe_shot(e, "rule-editor-test-first");
    if (auto dir = getenv("CORRUPT_SHOTS_DIR")) // the row is below the fold: its section too
        test->parentWidget()->grab().save(QString("%1/rule-editor-test-first-how.png").arg(dir));

    RuleEditor again(e.rule(), sample_regions(), sizes);
    CHECK(child<QComboBox>(again, "test_first")->currentText() == "Always");

    // At the start of a run, or on other memory, there is nothing to test, and nothing is kept.
    auto when = child<QComboBox>(again, "when");
    when->setCurrentIndex(when->findData(trigger_name(TriggerType::AtLoad)));
    CHECK_FALSE(child<QComboBox>(again, "test_first")->isEnabled());
    CHECK_FALSE(again.rule().test_first);

    RuleEditor wram(default_rule(), sample_regions(), sizes);
    CHECK_FALSE(child<QComboBox>(wram, "test_first")->isEnabled());
    CHECK(child<QComboBox>(wram, "test_first")->toolTip().contains("Only ROM changes are tested"));
}

TEST_CASE("the editor's look: headed sections, not boxes; forms whose fields grow; sized from the start")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    CHECK(e.findChildren<QGroupBox *>().isEmpty());
    QStringList headings;
    for (auto h : e.findChildren<QLabel *>("heading"))
        headings << h->text();
    CHECK(headings.contains("Where"));
    CHECK(headings.contains("What"));
    CHECK(headings.contains("When"));
    CHECK(headings.contains("How Much"));
    for (auto form : e.findChildren<QFormLayout *>())
        CHECK(form->fieldGrowthPolicy() == QFormLayout::AllNonFixedFieldsGrow);
    // Before any event loop runs, the dialog already asks for the sections' height (or most
    // of the screen), so it never first opens too short.
    auto scroll = e.findChild<QScrollArea *>("sections");
    REQUIRE(scroll);
    CHECK(scroll->minimumHeight() >= std::min(scroll->widget()->sizeHint().height(), 400));
    // Errors read as errors in both looks: the error tone, not a fixed red.
    auto error = child<QLabel>(e, "error");
    CHECK(error->palette().color(QPalette::WindowText) != e.palette().color(QPalette::WindowText));
}

TEST_CASE("On a note: every one of any voice at first; one voice, one instrument, every so many (#99)")
{
    Rule r = default_rule();
    r.range = { Target::WRAM, 0, 0xFF };
    SizedMemory sizes;
    RuleEditor e(r, sample_regions(), sizes);
    auto when = e.findChild<QComboBox *>("when");
    when->setCurrentIndex(when->findData(trigger_name(TriggerType::Note)));
    CHECK(e.rule().when.type == TriggerType::Note);
    CHECK(e.rule().when.note == NoteFilter{});
    CHECK(e.rule().when.every_notes == 1);
    e.findChild<QSpinBox *>("every_notes")->setValue(4);
    auto voice = e.findChild<QComboBox *>("note_voice");
    voice->setCurrentIndex(voice->findData(3));
    e.findChild<QSpinBox *>("note_instrument")->setValue(12);
    CHECK(e.rule().when.every_notes == 4);
    CHECK(e.rule().when.note == NoteFilter{ .voice = 3, .instrument = 12 });
    CHECK(describe_rule(e.rule()).find("4") != std::string::npos);
    CHECK(ui::audit(&e).isEmpty());
    maybe_shot(e, "rule-editor-note");
}

TEST_CASE("Follow a value: a named one or an address, and only the fields its way needs (#102)")
{
    Rule r = default_rule();
    r.range = { Target::WRAM, 0, 0xFF };
    SizedMemory sizes;
    Regions regions{ { "health", { Target::WRAM, 0x0456, 0x0457 } }, { "level", { Target::WRAM, 0, 0xFFF } } };
    RuleEditor e(r, regions, sizes);
    e.show();
    auto op = e.findChild<QComboBox *>("op");
    int row = op->findData(QString("follow"));
    REQUIRE(row > 0);
    op->setCurrentIndex(row);
    emit op->activated(row);
    CHECK(e.rule().when.every == 1); // by hand: every frame, the same places
    CHECK(e.rule().pick == Pick::Sticky);

    auto area = e.findChild<QComboBox *>("follow_area");
    CHECK(area->findData(QString("level")) < 0); // an area, not a value
    CHECK(e.findChild<QLineEdit *>("follow_at")->isVisible());
    maybe_shot(e, "rule-editor-follow");
    area->setCurrentIndex(area->findData(QString("health")));
    CHECK_FALSE(e.findChild<QLineEdit *>("follow_at")->isVisible());
    REQUIRE(e.rule().op.from);
    CHECK(e.rule().op.from->first == 0x0456);
    CHECK(e.rule().op.width == 2);

    CHECK(e.findChild<QSpinBox *>("follow_min")->isVisible());
    CHECK_FALSE(e.findChild<QSpinBox *>("follow_low")->isVisible());
    e.findChild<QCheckBox *>("follow_learn")->setChecked(false);
    CHECK(e.findChild<QSpinBox *>("follow_low")->isVisible());
    choose(e, "follow_how", "moves");
    CHECK_FALSE(e.findChild<QSpinBox *>("follow_min")->isVisible());
    CHECK_FALSE(e.findChild<QCheckBox *>("follow_learn")->isVisible());
    CHECK(e.findChild<QDoubleSpinBox *>("follow_times")->isVisible());
    CHECK(ok_enabled(e));
    CHECK(ui::audit(&e).isEmpty());

    choose(e, "target", "rom"); // code doesn't move
    CHECK(e.rule().op.type == OpType::Random);
}

TEST_CASE("nothing in it is unnamed for a screen reader")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), sample_regions(), sizes);
    auto issues = ui::audit(&e);
    CAPTURE(issues.join("\n").toStdString());
    CHECK(issues.isEmpty());
}

TEST_CASE("What follows Where: grouped under headings, code ones only for the ROM")
{
    SizedMemory sizes; // the editor keeps a reference: not a temporary
    RuleEditor e(default_rule(), {}, sizes); // work RAM
    auto op = child<QComboBox>(e, "op");
    auto model = qobject_cast<QStandardItemModel *>(op->model());
    REQUIRE(model);
    auto item_for = [&](const char *name) { return model->item(op->findData(QString(name))); };
    // Headings: not choosable.
    int code_heading = op->findText("Code: the ROM only");
    REQUIRE(code_heading >= 0);
    CHECK_FALSE(model->item(code_heading)->isSelectable());
    CHECK(op->findText("Bytes") >= 0);
    CHECK(op->findText("Areas, like a picture") >= 0);
    // The code ones aren't listed for work RAM (UX-4), nor is their heading; they are off too,
    // so the keyboard can't land on one, and lost their "(ROM)" tag.
    auto list = qobject_cast<QListView *>(op->view());
    REQUIRE(list);
    CHECK(list->isRowHidden(code_heading));
    CHECK_FALSE(list->isRowHidden(op->findText("Bytes")));
    CHECK_FALSE(list->isRowHidden(op->findData(QString("shift"))));
    for (auto name : { "opcode_swap", "branch_flip", "nop_out", "pointer_swap", "kill", "script_swap", "script_nudge" })
    {
        INFO(name);
        CHECK(list->isRowHidden(op->findData(QString(name))));
        CHECK_FALSE(item_for(name)->isEnabled());
        CHECK(item_for(name)->toolTip().contains("rom"));
        CHECK_FALSE(item_for(name)->text().contains("(ROM)"));
    }
    CHECK(item_for("random")->isEnabled());
    CHECK(item_for("shift")->isEnabled());
    if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty()) // the list as it opens
    {
        e.show();
        op->showPopup();
        QApplication::processEvents();
        op->view()->window()->grab().save(QString("%1/rule-editor-what-list.png").arg(QString::fromLocal8Bit(dir)));
        op->hidePopup();
    }
    choose(e, "target", "rom");
    CHECK_FALSE(list->isRowHidden(code_heading));
    for (auto name : { "opcode_swap", "branch_flip", "nop_out", "pointer_swap", "kill", "script_swap", "script_nudge" })
    {
        CHECK(item_for(name)->isEnabled());
        CHECK_FALSE(list->isRowHidden(op->findData(QString(name))));
    }
    // Nothing on the form tells a work RAM rule about the ROM's aim (UX-4).
    choose(e, "target", "wram");
    CHECK(e.findChild<QLabel *>("no_aim_hint") == nullptr);
    CHECK_FALSE(child<QComboBox>(e, "role")->isVisibleTo(&e));
    choose(e, "target", "rom");
    // The pages still follow the choice, headings or not.
    choose(e, "op", "freeze");
    CHECK(child<QWidget>(e, "freeze_value")->isVisibleTo(&e));
}

TEST_CASE("every entry of What says what it does when hovered, greyed or not (UX-1)")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes); // work RAM: the code ones are greyed
    auto op = child<QComboBox>(e, "op");
    auto model = qobject_cast<QStandardItemModel *>(op->model());
    REQUIRE(model);
    auto tips = [&](bool on_rom) {
        QStringList seen;
        for (int i = 0; i < op->count(); i++)
        {
            auto item = model->item(i);
            auto tip = item->data(Qt::ToolTipRole).toString();
            const std::string where = item->text().toStdString() + (on_rom ? " (rom)" : " (wram)");
            INFO(where);
            CHECK_FALSE(tip.isEmpty());
            CHECK(tip != item->text()); // says more than the label
            CHECK_FALSE(seen.contains(tip)); // each its own
            seen << tip;
        }
        return seen;
    };
    tips(false);
    // A greyed code op still says what it does, then why it's greyed.
    auto nop = model->item(op->findData(QString("nop_out")));
    CHECK(nop->toolTip().contains("nothing"));
    CHECK(nop->toolTip().contains("choose rom"));
    if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty()) // the longest tips, as they show
        for (auto name : { "nop_out", "pointer_swap" })
        {
            QToolTip::showText(QPoint(0, 0), model->item(op->findData(QString(name)))->toolTip(), op);
            QApplication::processEvents();
            for (auto w : QApplication::topLevelWidgets())
                if (w->inherits("QTipLabel") && w->isVisible())
                    w->grab().save(QString("%1/rule-editor-what-tip-%2.png").arg(QString::fromLocal8Bit(dir), name));
            QToolTip::hideText();
        }
    choose(e, "target", "rom");
    tips(true);
    CHECK(nop->toolTip().contains("nothing"));
    CHECK_FALSE(nop->toolTip().contains("choose rom"));
}

TEST_CASE("leaving the ROM with a code op picked moves to Random value and says why")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    e.show();
    choose(e, "target", "rom");
    choose(e, "op", "nop_out");
    auto note = child<QLabel>(e, "op_note");
    CHECK(note->isHidden());
    choose(e, "target", "wram");
    CHECK(child<QComboBox>(e, "op")->currentData().toString() == "random");
    CHECK_FALSE(note->isHidden());
    CHECK(note->text().contains("NOP out"));
    CHECK(note->text().contains("rom"));
    CHECK(ok_enabled(e)); // a rule that works, not a red error
    choose(e, "op", "add"); // the note was about that switch only
    CHECK(note->isHidden());
}

TEST_CASE("under Strength, a line says what the rule does at it, times all rules (#73)")
{
    SizedMemory sizes;
    Rule r = default_rule();
    r.op = { .type = OpType::Add, .min = -2, .max = 2 };
    r.count = 8;
    RuleEditor e(r, sample_regions(), sizes);
    auto note = child<QLabel>(e, "strength_note");
    CHECK(note->text() == "At 100%: changes 8 bytes each time it fires, adding -2..2.");
    child<QDoubleSpinBox>(e, "intensity")->setValue(50.0);
    CHECK(note->text() == "At 50%: changes 4 of its 8 bytes each time it fires, adding -1..1 instead of -2..2.");
    e.setAllRules(0.5);
    CHECK(note->text().startsWith("At 25% (50% × 50% for all rules): changes 2 of its 8 bytes"));
    child<QSpinBox>(e, "count")->setValue(1); // follows the rest of the form too
    CHECK(note->text().contains("1 in 4 of its chances"));
}

TEST_CASE("turning functions off: what it picks from, and back on after a single frame (#105, #107)")
{
    SizedMemory sizes;
    Rule rule;
    rule.name = "skips";
    rule.range = { Target::ROM, 0, 0x7FFF };
    rule.op.type = OpType::Kill;
    rule.op.put_back = 1;
    rule.op.showing = true;
    RuleEditor e(rule, {}, sizes);
    e.show();
    auto from = child<QComboBox>(e, "kill_from");
    auto back = child<QDoubleSpinBox>(e, "kill_back");
    CHECK(from->currentIndex() == 2);
    CHECK(back->value() == doctest::Approx(0.02));
    CHECK(e.rule().op.showing);
    CHECK(e.rule().op.put_back == 1);
    back->setValue(0);
    CHECK(e.rule().op.put_back == 0);
    back->setValue(0.02);
    CHECK(e.rule().op.put_back == 1);
    from->setCurrentIndex(1);
    CHECK(e.rule().op.any);
    CHECK_FALSE(e.rule().op.showing);
    from->setCurrentIndex(0);
    CHECK_FALSE(e.rule().op.any);
}

TEST_CASE("script ops pick an engine of the game's, or any; without one the page says to play a while (#44)")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    e.show();
    choose(e, "target", "rom");
    child<QLineEdit>(e, "first")->setText("0x0");
    child<QLineEdit>(e, "last")->setText("0xFFFFF");
    choose(e, "op", "script_swap");
    QApplication::processEvents();
    CHECK(ok_enabled(e));
    CHECK_FALSE(child<QComboBox>(e, "role")->isVisible()); // it aims at script commands, not the code map
    auto engine = child<QComboBox>(e, "script_engine");
    CHECK_FALSE(engine->isEnabled());
    bool says = false;
    for (auto label : e.findChildren<QLabel *>())
        says |= label->isVisible() && label->text().startsWith("No script engine found in this game yet");
    CHECK(says);
    CHECK_FALSE(e.rule().op.engine);

    e.setScriptEngines({ { 0x009A8E, "$C0:9A8E: 52 commands, 25 to swap" },
                         { 0x0077FE, "$C0:77FE: 10 commands, 7 to swap" } });
    QApplication::processEvents();
    CHECK(engine->isEnabled());
    CHECK(engine->count() == 3);
    engine->setCurrentIndex(2);
    REQUIRE(e.rule().op.engine);
    CHECK(*e.rule().op.engine == 0x0077FE);
    CHECK(child<QLabel>(e, "summary")->text().contains("swap script commands"));
    QApplication::processEvents(); // the dialog fits itself one turn later
    maybe_shot(e, "rule-editor-script-swap");

    choose(e, "op", "script_nudge");
    child<QSpinBox>(e, "nudge_min")->setValue(-4);
    child<QSpinBox>(e, "nudge_max")->setValue(4);
    child<QComboBox>(e, "nudge_engine")->setCurrentIndex(1);
    auto r = e.rule();
    CHECK(r.op.type == OpType::ScriptNudge);
    CHECK(r.op.min == -4);
    CHECK(r.op.max == 4);
    CHECK(r.op.engine == std::optional<uint32_t>(0x009A8E));
    child<QSpinBox>(e, "nudge_min")->setValue(0);
    child<QSpinBox>(e, "nudge_max")->setValue(0);
    QApplication::processEvents();
    CHECK_FALSE(ok_enabled(e)); // a nudge by nothing
}

TEST_CASE("Change words (#133): what the text is like, what each word becomes, and your own words")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    e.show();
    choose(e, "target", "rom");
    choose(e, "op", "word_swap");
    QApplication::processEvents();
    auto known = child<QLabel>(e, "words_known");
    CHECK(known->text().startsWith("Looking for"));
    WordsKnown none;
    none.looked = true;
    e.setWords(none);
    CHECK(known->text().startsWith("No text the app can read"));
    e.setWords({ true, 3021, { "sword", "castle" } });
    CHECK(known->text().contains("such as sword, castle"));

    auto how = child<QComboBox>(e, "word_how");
    auto mine = child<QLineEdit>(e, "word_say");
    CHECK_FALSE(mine->isVisible());
    CHECK(e.rule().op.type == OpType::WordSwap);
    CHECK_FALSE(e.rule().op.scramble);
    CHECK_FALSE(e.rule().aim.active());
    CHECK(e.rule().range.first == 0); // the whole ROM: text is anywhere
    CHECK(e.rule().range.last == sizes.size(Target::ROM) - 1);
    CHECK(e.rule().count == kEveryWord);
    how->setCurrentIndex(1);
    CHECK(e.rule().op.scramble);
    how->setCurrentIndex(2);
    QApplication::processEvents();
    CHECK(mine->isVisible());
    mine->setText("123");
    CHECK_FALSE(e.error().isEmpty());
    mine->setText("frog cheese");
    CHECK(e.error().isEmpty());
    CHECK(e.rule().op.say == "frog cheese");
    CHECK(child<QLabel>(e, "summary")->text().contains("frog cheese"));
    QApplication::processEvents();
    maybe_shot(e, "rule-editor-words");

    RuleEditor again(e.rule(), {}, sizes);
    CHECK(again.rule().op.say == "frog cheese");
    child<QComboBox>(again, "word_how")->setCurrentIndex(0);
    CHECK(again.rule().op.say.empty());
}

TEST_CASE("Jump to another state: only for wram, any variable or one jump's, and what to do when none is known (#33)")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    e.show();
    choose(e, "target", "wram");
    choose(e, "op", "state_jump");
    QApplication::processEvents();
    CHECK(ok_enabled(e));
    auto which = child<QComboBox>(e, "state_site");
    CHECK_FALSE(which->isEnabled());
    CHECK(e.rule().range.first == 0); // all of work RAM: most states are in its low part
    CHECK(e.rule().range.last == 0x1FFFF);
    auto says_none = [&] {
        for (auto label : e.findChildren<QLabel *>())
            if (label->isVisible() && label->text().startsWith("No state variable found in this game yet"))
                return true;
        return false;
    };
    CHECK(says_none());
    CHECK_FALSE(e.rule().op.engine);

    e.setStateJumps({ { 0x01100E, "$82:900E: 16 places, 5 states" }, { 0x000123, "$80:8123: 1 place, 12 states" } });
    QApplication::processEvents();
    CHECK_FALSE(says_none());
    CHECK(which->isEnabled());
    which->setCurrentIndex(2);
    CHECK(e.rule().op.engine == std::optional<uint32_t>(0x000123));
    CHECK(child<QLabel>(e, "summary")->text().contains("jump to another state"));
    QApplication::processEvents();
    maybe_shot(e, "rule-editor-state-jump");

    // Someone else's rule keeps a jump this game hasn't found.
    auto rule = e.rule();
    rule.range = default_rule().range; // and a range chosen on purpose
    CHECK(RuleEditor(rule, {}, sizes).rule().range.first == default_rule().range.first);
    rule.op.engine = 0x004567;
    RuleEditor theirs(rule, {}, sizes);
    CHECK(theirs.rule().op.engine == std::optional<uint32_t>(0x004567));
    theirs.setStateJumps({ { 0x000123, "$80:8123" } });
    CHECK(theirs.rule().op.engine == std::optional<uint32_t>(0x004567));

    choose(e, "target", "vram"); // it leaves with work RAM, and says so
    QApplication::processEvents();
    CHECK(e.rule().op.type == OpType::Random);
    CHECK(child<QLabel>(e, "op_note")->text().contains("wram"));
}

TEST_CASE("a time echo is set in seconds, and leaves where only corruption changes things (#94)")
{
    SizedMemory sizes;
    Rule sprites = default_rule();
    sprites.range = { Target::OAM, 0, 0x21F };
    RuleEditor e(sprites, {}, sizes);
    e.show();
    choose(e, "op", "echo");
    QApplication::processEvents();
    CHECK(ok_enabled(e));
    CHECK(e.rule().op.frames_ago == 60);
    child<QDoubleSpinBox>(e, "echo_ago")->setValue(0.5);
    CHECK(e.rule().op.frames_ago == 30);
    CHECK_FALSE(child<QSpinBox>(e, "count")->isEnabled()); // the whole area
    CHECK(child<QLabel>(e, "summary")->text().contains("back to 0.5 s ago"));
    maybe_shot(e, "rule-editor-echo");

    choose(e, "target", "rom");
    QApplication::processEvents();
    CHECK(e.rule().op.type == OpType::Random);
    CHECK(child<QLabel>(e, "op_note")->text().contains("Time echo"));
    CHECK(opWorksOn(OpType::Echo, Target::VRAM));
    CHECK_FALSE(opWorksOn(OpType::Echo, Target::PICTURE));
    CHECK_FALSE(opWorksOn(OpType::StateJump, Target::VRAM));
}

TEST_SUITE("the rule editor: bits and triggers (#90)")
{
    MemoryTriggers game_triggers()
    {
        MemoryTrigger air;
        air.where = { Target::WRAM, 0x72, 0x72 };
        air.bit = 3;
        MemoryTrigger low;
        low.where = { Target::WRAM, 0x100, 0x100 };
        low.test = TriggerTest::Below;
        low.value = 2;
        return { { "Airborne", air }, { "Nearly dead", low } };
    }

    TEST_CASE("Only while: always by default; a trigger, or not it, is kept in the rule's when")
    {
        SizedMemory sizes;
        Rule rule = default_rule();
        RuleEditor e(rule, {}, sizes);
        auto gate = child<QComboBox>(e, "while");
        CHECK(gate->count() == 1); // no triggers yet: Always
        CHECK(e.rule().when.only_while.empty());
        CHECK(!gate->toolTip().isEmpty());
        e.setTriggers(game_triggers());
        CHECK(gate->count() == 5);
        CHECK(gate->currentIndex() == 0);
        for (int i = 0; i < gate->count(); i++)
            CHECK_MESSAGE(!gate->itemData(i, Qt::ToolTipRole).toString().isEmpty(), i);
        CHECK(gate->itemData(1, Qt::ToolTipRole).toString().contains("wram 0x00072 bit 3 is 1"));
        choose(e, "while", "Airborne");
        CHECK(e.rule().when.only_while == "Airborne");
        CHECK(!e.rule().when.only_while_not);
        CHECK(child<QLabel>(e, "summary")->text().contains("while Airborne"));
        choose(e, "while", "!Nearly dead");
        CHECK(e.rule().when.only_while == "Nearly dead");
        CHECK(e.rule().when.only_while_not);
        CHECK(ok_enabled(e));
        CHECK(ui::audit(&e).isEmpty());
    }

    TEST_CASE("a rule's gate loads, also when the game doesn't have the trigger, and that is said")
    {
        SizedMemory sizes;
        Rule rule = default_rule();
        rule.when.only_while = "Airborne";
        rule.when.only_while_not = true;
        RuleEditor e(rule, {}, sizes);
        e.setTriggers(game_triggers());
        CHECK(child<QComboBox>(e, "while")->currentData().toString() == "!Airborne");
        CHECK(e.rule().when.only_while == "Airborne");
        CHECK(e.rule().when.only_while_not);

        rule.when.only_while = "Swimming";
        rule.when.only_while_not = false;
        RuleEditor gone(rule, {}, sizes);
        gone.setTriggers(game_triggers());
        auto gate = child<QComboBox>(gone, "while");
        CHECK(gate->currentText().contains("no such trigger"));
        CHECK(gone.rule().when.only_while == "Swimming"); // kept: the library may get it later
        CHECK(gate->count() == 6);
    }

    TEST_CASE("each time a trigger turns: picked, kept in the rule's when, and no second trigger beside it (UX-38)")
    {
        SizedMemory sizes;
        Rule rule = default_rule();
        rule.when.only_while = "Airborne";
        RuleEditor e(rule, {}, sizes);
        choose(e, "when", "turns_true");
        CHECK(!ok_enabled(e)); // no triggers yet: nothing to pick
        CHECK(child<QComboBox>(e, "turns")->currentText().contains("no triggers yet"));
        e.setTriggers(game_triggers());
        CHECK(ok_enabled(e));
        auto turns = child<QComboBox>(e, "turns");
        CHECK(turns->count() == 4);
        for (int i = 0; i < turns->count(); i++)
            CHECK_MESSAGE(!turns->itemData(i, Qt::ToolTipRole).toString().isEmpty(), i);
        choose(e, "turns", "Nearly dead");
        CHECK(e.rule().when.type == TriggerType::TurnsTrue);
        CHECK(e.rule().when.turns == "Nearly dead");
        CHECK(e.rule().when.only_while.empty());
        CHECK(!child<QComboBox>(e, "while")->isEnabled());
        choose(e, "turns", "!Airborne");
        CHECK(e.rule().when.type == TriggerType::TurnsFalse);
        CHECK(e.rule().when.turns == "Airborne");
        CHECK(child<QLabel>(e, "summary")->text().contains("when Airborne turns false"));
        CHECK(ui::audit(&e).isEmpty());

        auto kept = e.rule();
        kept.when.turns = "Swimming";
        RuleEditor gone(kept, {}, sizes);
        gone.setTriggers(game_triggers());
        CHECK(gone.rule().when.type == TriggerType::TurnsFalse);
        CHECK(gone.rule().when.turns == "Swimming");
        CHECK(child<QComboBox>(gone, "turns")->currentText().contains("no such trigger"));
    }

    TEST_CASE("once, when the run starts, can't wait for a trigger")
    {
        SizedMemory sizes;
        Rule rule = default_rule();
        rule.when.only_while = "Airborne";
        RuleEditor e(rule, {}, sizes);
        e.setTriggers(game_triggers());
        choose(e, "when", "at_load");
        CHECK(!child<QComboBox>(e, "while")->isEnabled());
        CHECK(e.rule().when.only_while.empty());
    }

    TEST_CASE("Bits: whole bytes by default; one bit is kept in the rule and said in its line")
    {
        SizedMemory sizes;
        Rule rule = default_rule();
        rule.range = { Target::WRAM, 0x72, 0x72 };
        RuleEditor e(rule, {}, sizes);
        auto bits = child<QComboBox>(e, "bits");
        CHECK(bits->count() == 9);
        CHECK(bits->currentData().toInt() == 0xFF);
        CHECK(e.rule().bits == 0xFF);
        bits->setCurrentIndex(bits->findData(0x08));
        CHECK(e.rule().bits == 0x08);
        CHECK(child<QLabel>(e, "summary")->text().contains("(bit 3)"));
        for (int i = 0; i < bits->count(); i++)
            CHECK_MESSAGE(!bits->itemData(i, Qt::ToolTipRole).toString().isEmpty(), i);

        // A mask written by hand gets an entry of its own and survives the editor.
        rule.bits = 0x0C;
        RuleEditor odd(rule, {}, sizes);
        CHECK(child<QComboBox>(odd, "bits")->count() == 10);
        CHECK(odd.rule().bits == 0x0C);
        CHECK(ui::audit(&odd).isEmpty());
    }

    TEST_CASE("a named bit of the game: picking it under Area brings its bit, and the field is locked to it")
    {
        SizedMemory sizes;
        Regions regions;
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 0x08;
        regions["Airborne flag"] = flag;
        RuleEditor e(default_rule(), regions, sizes);
        auto area = child<QComboBox>(e, "region");
        int i = area->findData("Airborne flag");
        REQUIRE(i >= 0);
        CHECK(area->itemData(i, Qt::ToolTipRole).toString().contains("only bit 3"));
        area->setCurrentIndex(i);
        auto bits = child<QComboBox>(e, "bits");
        CHECK(bits->currentData().toInt() == 0x08);
        CHECK(!bits->isEnabled());
        CHECK(e.rule().bits == 0x08);
        CHECK(e.rule().region == "Airborne flag");
        area->setCurrentIndex(0); // back to a typed range
        CHECK(bits->isEnabled());
    }

    TEST_CASE("Area lists only the areas in the chosen memory, and follows it (UX-29)")
    {
        SizedMemory sizes;
        Regions regions;
        Region flag(Target::WRAM, 0x72, 0x72);
        flag.bits = 0x08;
        regions["Airborne flag"] = flag;
        regions["font"] = Region(Target::VRAM, 0x2000, 0x2FFF);
        RecipeArea title{ "title tiles", rect_region(Target::VRAM, 0x1000, Rect{ 64, 16, 8 }) };
        RecipeArea looks{ "my looks", Region(Target::PICTURE, 0, 3) };
        Rule r = default_rule(); // on work RAM
        r.name = "x";
        RuleEditor e(r, regions, sizes);
        e.setAreas({ title, looks });
        e.show();
        auto memory = child<QComboBox>(e, "target");
        auto area = child<QComboBox>(e, "region");
        auto bits = child<QComboBox>(e, "bits");
        auto model = qobject_cast<QStandardItemModel *>(area->model());
        auto view = qobject_cast<QListView *>(area->view());
        REQUIRE(model);
        REQUIRE(view);
        auto offers = [&](const char *key) {
            int i = area->findData(QString(key));
            REQUIRE(i > 0);
            CHECK(view->isRowHidden(i) != model->item(i)->isEnabled());
            return model->item(i)->isEnabled();
        };
        auto pick_memory = [&](const char *name) {
            memory->setCurrentIndex(memory->findData(name));
            emit memory->activated(memory->currentIndex());
        };

        auto open_shot = [&](QComboBox *c, const char *name) { // the list as it opens
            auto dir = getenv("CORRUPT_SHOTS_DIR");
            if (!dir)
                return;
            c->showPopup();
            QApplication::processEvents();
            c->view()->window()->grab().save(QString("%1/%2.png").arg(dir, name));
            c->hidePopup();
        };

        CHECK(offers("Airborne flag"));
        CHECK_FALSE(offers("font"));
        CHECK_FALSE(offers("area:title tiles"));
        CHECK_FALSE(offers("area:my looks"));

        pick_memory("vram");
        CHECK_FALSE(offers("Airborne flag"));
        CHECK(offers("font"));
        CHECK(offers("area:title tiles"));
        open_shot(area, "area-list-vram");
        open_shot(child<QComboBox>(e, "op"), "op-list-vram");

        pick_memory("picture"); // the recipe's own areas there, beside the chip's settings
        CHECK(offers("area:my looks"));
        CHECK(offers("Lean"));
        CHECK_FALSE(offers("font"));

        pick_memory("cgram"); // none there: no row
        CHECK_FALSE(area->isVisible());

        // With an area picked the memory can still be changed: that leaves the area, and its shape
        // and bits, which came with it.
        pick_memory("vram");
        area->setCurrentIndex(area->findData("area:title tiles"));
        CHECK(e.rule().area == "title tiles");
        CHECK(memory->isEnabled());
        pick_memory("wram");
        CHECK(e.rule().area.empty());
        CHECK_FALSE(e.rule().rect);
        CHECK(e.rule().range.target == Target::WRAM);
        CHECK(e.rule().range.first == 0u);
        CHECK(area->currentIndex() == 0);
        CHECK(offers("Airborne flag"));
        area->setCurrentIndex(area->findData("Airborne flag"));
        CHECK(e.rule().bits == 0x08);
        pick_memory("vram");
        CHECK(e.rule().bits == 0xFF);
        CHECK(e.rule().region.empty());
        CHECK(bits->isEnabled());
        CHECK(child<QLineEdit>(e, "first")->isEnabled());
        CHECK(e.error().isEmpty());
        CHECK(ui::audit(&e).isEmpty());

        // Picking the same memory again keeps the area.
        area->setCurrentIndex(area->findData("font"));
        pick_memory("vram");
        CHECK(e.rule().region == "font");
        CHECK(parse_number(child<QLineEdit>(e, "first")->text().toStdString()) == 0x2000);
    }

    TEST_CASE("Try: fires the rule as the form stands, says what came of it, and closing puts it back (UX-28)")
    {
        struct Fake : RuleTryer
        {
            std::vector<Rule> tried;
            int ended = 0;
            News now;
            void tryRule(const Rule &r) override { tried.push_back(r); }
            void endTry() override { ended++; }
            News news() override { return now; }
        } tryer;
        Rule r = default_rule();
        r.name = "noise";
        r.range = { Target::WRAM, 0x2000, 0x2FFF };
        SizedMemory sizes;
        {
            RuleEditor none(r, {}, sizes);
            CHECK(child<QPushButton>(none, "try")->isHidden()); // nothing to try it in
        }
        RuleEditor e(r, {}, sizes);
        e.setTryer(&tryer);
        auto button = child<QPushButton>(e, "try");
        CHECK_FALSE(button->isHidden());
        CHECK(button->isEnabled());
        CHECK_FALSE(button->toolTip().isEmpty());
        child<QSpinBox>(e, "count")->setValue(7);
        tryer.now = { "Changed 7 bytes, once.", false };
        button->click();
        REQUIRE(tryer.tried.size() == 1);
        CHECK(tryer.tried[0].count == 7);
        auto line = static_cast<ui::StatusLine *>(child<QWidget>(e, "try_news"));
        CHECK(line->text() == "Changed 7 bytes, once.");
        CHECK_FALSE(line->isHidden());
        e.show();
        QApplication::processEvents();
        if (auto dir = qgetenv("CORRUPT_SHOTS_DIR"); !dir.isEmpty())
            e.grab().save(QString("%1/rule-editor-try.png").arg(QString::fromLocal8Bit(dir)));
        CHECK(ui::audit(&e).isEmpty());
        // Not valid, or a time echo: nothing to try.
        child<QLineEdit>(e, "first")->setText("");
        CHECK_FALSE(button->isEnabled());
        child<QLineEdit>(e, "first")->setText("0x2000");
        CHECK(button->isEnabled());
        choose(e, "op", op_name(OpType::Echo));
        CHECK_FALSE(button->isEnabled());
        CHECK(button->toolTip().contains("echo"));
        CHECK(tryer.ended == 0);
        e.reject();
        CHECK(tryer.ended == 1);
        // Closed without a try: nothing to put back.
        RuleEditor quiet(r, {}, sizes);
        quiet.setTryer(&tryer);
        quiet.accept();
        CHECK(tryer.ended == 1);
    }
}

TEST_CASE("Change words (#133): going past it leaves no hundred thousand and no whole ROM behind")
{
    SizedMemory sizes;
    RuleEditor e(default_rule(), {}, sizes);
    e.show();
    choose(e, "target", "rom");
    choose(e, "op", "word_swap");
    CHECK(e.rule().count == kEveryWord);
    choose(e, "op", "random");
    CHECK(e.rule().count == default_rule().count);
    CHECK(e.rule().range.first == default_rule().range.first);
    CHECK(e.rule().range.last == default_rule().range.last);
    // What somebody typed stays.
    choose(e, "op", "word_swap");
    child<QLineEdit>(e, "last")->setText("0x1234");
    child<QSpinBox>(e, "count")->setValue(7);
    choose(e, "op", "random");
    CHECK(e.rule().range.first == 0);
    CHECK(e.rule().range.last == 0x1234);
    CHECK(e.rule().count == 7);
}
