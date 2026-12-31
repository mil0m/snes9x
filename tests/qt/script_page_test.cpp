#include "doctest/doctest.h"
#include "MemoryViewer.hpp"
#include "RecipeActions.hpp"
#include "ScriptPage.hpp"
#include "StrengthMapDialog.hpp"
#include "RuleEditor.hpp"
#include "UiKit.hpp"
#include "fake_control.h"
#include "corrupt/rule_text.h"

#include <QApplication>
#include <QComboBox>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextLayout>
#include <QElapsedTimer>

using namespace corrupt;

// The Script page (UX-41).

namespace
{
template <typename W>
W *child(QWidget &w, const char *name)
{
    auto c = w.findChild<W *>(name);
    REQUIRE_MESSAGE(c, name);
    return c;
}

// A session with a script in its recipe, and the engine's own reading of it.
struct ScriptControl : FakeControl
{
    std::string text;
    TriggerScript script;
    ScriptState state;
    int sets = 0;
    ScriptControl()
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, 0x72, 0x72 };
        t.value = 11;
        game_triggers["Facing right"] = t;
        game_triggers["Jumping"] = t;
        state = script.start();
    }
    ScriptLook lookAtScript() override
    {
        ScriptLook out;
        out.text = text;
        for (size_t i = 0; i < script.variables().size(); i++)
            out.variables.push_back({ script.variables()[i], state.values[i] });
        for (size_t i = 0; i < script.own_triggers().size(); i++)
            out.triggers.push_back({ script.own_triggers()[i], state.on[i] != 0, state.times[i] });
        return out;
    }
    std::optional<ScriptError> setScript(const std::string &t) override
    {
        sets++;
        ScriptError e;
        auto parsed = TriggerScript::parse(t, e);
        if (!parsed)
            return e;
        text = t;
        script = *parsed;
        state = script.start();
        s.script_triggers = script.own_triggers();
        return std::nullopt;
    }
    void step(bool jumping)
    {
        static uint64_t frame = 0;
        script.step(state, { { "Jumping", jumping } }, ++frame);
    }
};

struct Page
{
    ScriptControl control;
    ScriptPage page{ control };
    ScriptEdit *edit = static_cast<ScriptEdit *>(child<QPlainTextEdit>(page, "script_text"));
    QString said() { return page.findChild<QWidget *>("script_message") ? static_cast<ui::StatusLine *>(page.findChild<QWidget *>("script_message"))->text() : QString(); }
    QStringList values()
    {
        QStringList out;
        auto t = child<QTableWidget>(page, "script_values");
        for (int i = 0; i < t->rowCount(); i++)
            out << t->item(i, 0)->text() + "=" + t->item(i, 1)->text();
        return out;
    }
    void key(int key, const QString &text)
    {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
        QApplication::sendEvent(edit, &press);
    }
    void type(const QString &text)
    {
        for (auto c : text)
            c == '\n' ? key(Qt::Key_Return, "\r") : key(0, QString(c));
    }
};
} // namespace

TEST_SUITE("script page (UX-41)")
{
    TEST_CASE("typed, it lays itself out, and is used once the typing rests")
    {
        Page p;
        CHECK(p.said().contains("No script yet"));
        p.type("var jumps = 0\ntrigger Three jumps\non Jumping\njumps++\nif jumps > 2\njumps = 0\nfire Three jumps\nend\nend");
        CHECK(p.edit->toPlainText() == "var jumps = 0\ntrigger Three jumps\non Jumping\n    jumps++\n    if jumps > 2\n"
                                       "        jumps = 0\n        fire Three jumps\n    end\n    end");
        CHECK(p.control.sets == 0);
        p.key(Qt::Key_Return, "\r"); // the last end steps back too
        CHECK(p.edit->toPlainText().endsWith("\n    end\nend\n"));
        QElapsedTimer waited;
        for (waited.start(); waited.elapsed() < 5000 && !p.control.sets;)
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        CHECK(p.control.sets == 1);
        CHECK(p.control.text == p.edit->toPlainText().toStdString());
        CHECK(p.said().startsWith("In use"));
        CHECK(p.values() == QStringList{ "jumps=0", "Three jumps=false" });
    }

    TEST_CASE("the values are what they are right now, and how often a trigger turned true")
    {
        Page p;
        p.page.insertExample(0);
        CHECK(p.said().startsWith("In use"));
        for (int i = 0; i < 14; i++)
            p.control.step(i % 2);
        p.page.look();
        CHECK(p.values() == QStringList{ "count=1", "Every third=false · 2 times" });
        p.page.insertExample(0); // again: other names
        CHECK(p.said().startsWith("In use"));
        p.page.insertExample(1);
        p.page.insertExample(2);
        CHECK(p.said().startsWith("In use"));
        CHECK(p.control.script.own_triggers() ==
              std::vector<std::string>{ "Every third", "Every third 2", "Switched", "Two seconds" });
        CHECK(p.control.script.game_triggers() == std::vector<std::string>{ "Jumping" });
    }

    TEST_CASE("a mistake: which line, what is wrong, and the last version goes on")
    {
        Page p;
        p.page.insertExample(0);
        auto worked = p.control.text;
        p.edit->setPlainText("var x\non Jumping\nx + 1\nend");
        p.page.apply();
        CHECK(p.said().startsWith("Line 3: "));
        CHECK(p.said().contains("last version that worked goes on"));
        CHECK(p.control.text == worked);
        REQUIRE(p.edit->extraSelections().size() == 1);
        CHECK(p.edit->extraSelections()[0].cursor.blockNumber() == 2);
        CHECK(p.values() == QStringList{ "count=0", "Every third=false" });
        p.page.look(); // what is typed stays
        CHECK(p.edit->toPlainText() == "var x\non Jumping\nx + 1\nend");
        p.edit->setPlainText("var x\non Jumping\nx += 1\nend");
        p.page.apply();
        CHECK(p.said().startsWith("In use"));
        CHECK(p.edit->extraSelections().isEmpty());
        p.edit->setPlainText("");
        p.page.apply();
        CHECK(p.said().contains("No script yet"));
        CHECK(p.values().isEmpty());
    }

    TEST_CASE("another recipe, or a change from elsewhere, is what shows; leaving the page uses what is typed")
    {
        Page p;
        p.edit->setPlainText("var x\nnonsense");
        p.page.apply();
        p.control.text = "";
        p.control.s.recipe_generation++;
        p.page.refresh(p.control.s);
        CHECK(p.edit->toPlainText().isEmpty());
        CHECK(p.said().contains("No script yet"));
        p.control.setScript("var other = 3");
        p.page.look();
        CHECK(p.edit->toPlainText() == "var other = 3");
        CHECK(p.values() == QStringList{ "other=3" });
        p.page.show();
        p.edit->setPlainText("var other = 4");
        p.page.hide();
        CHECK(p.control.text == "var other = 4");
        p.control.s.game_loaded = false;
        p.page.refresh(p.control.s);
        CHECK_FALSE(p.edit->isEnabled());
        CHECK(p.said() == "Load a game first.");
    }

    TEST_CASE("Insert Trigger: a block on an empty line, an if inside one, quotes where they're needed")
    {
        Page p;
        p.page.insertTrigger("Facing right");
        CHECK(p.edit->toPlainText() == "on Facing right\n    \nend");
        p.page.insertTrigger("Jumping");
        CHECK(p.edit->toPlainText() == "on Facing right\n    if Jumping\n        \n    end\nend");
        p.page.apply();
        CHECK(p.said().startsWith("In use"));
        p.edit->setPlainText("var x\nevery frame\nx = 1 + ");
        p.edit->moveCursor(QTextCursor::End);
        p.page.insertTrigger("Facing right");
        CHECK(p.edit->toPlainText().endsWith("x = 1 + \"Facing right\""));
        p.edit->setPlainText("on not ");
        p.edit->moveCursor(QTextCursor::End);
        p.page.insertTrigger("Facing right");
        CHECK(p.edit->toPlainText() == "on not Facing right");
    }

    TEST_CASE("the language's words are bold; the same words in a trigger's name aren't")
    {
        Page p;
        p.edit->setPlainText("trigger Every third\nturn Not and off\nif \"End or not\" and x # if");
        auto bold = [&](int line) {
            auto block = p.edit->document()->findBlockByNumber(line);
            QStringList out;
            for (auto &f : block.layout()->formats())
                if (f.format.fontWeight() == QFont::Bold)
                    out << block.text().mid(f.start, f.length);
            return out;
        };
        CHECK(bold(0) == QStringList{ "trigger" });
        CHECK(bold(1) == QStringList{ "turn", "off" });
        CHECK(bold(2) == QStringList{ "if", "and" });
    }

    TEST_CASE("every control says what it does")
    {
        Page p;
        p.page.insertExample(0);
        auto missing = ui::audit(&p.page);
        CHECK_MESSAGE(missing.isEmpty(), missing.join("\n").toStdString());
    }

    TEST_CASE("its triggers are picked like the game's: the rule editor and the strength map")
    {
        MemoryTrigger t;
        t.where = { Target::WRAM, 0x72, 0x72 };
        Rule r;
        r.name = "r";
        r.range = { Target::ROM, 0, 0xFF };
        r.when = { .type = TriggerType::TurnsTrue, .turns = "Three jumps" };
        SizedMemory sizes;
        sizes.sizes[size_t(Target::ROM)] = 0x1000;
        RuleEditor e(r, {}, sizes);
        e.setTriggers({ { "Jumping", t } }, { "Three jumps" });
        auto turns = child<QComboBox>(e, "turns");
        CHECK(turns->currentText() == "Three jumps turns true");
        CHECK(turns->findText("Jumping turns true") >= 0);
        CHECK(e.rule().when.turns == "Three jumps");

        StrengthMapDialog map("r", { { { .trigger = "Three jumps" }, MapChange::Add, 1 } }, -1, 100, Target::ROM);
        map.setTriggers({ { "Jumping", t } }, { "Three jumps" });
        for (auto b : map.findChildren<QPushButton *>())
            CHECK_FALSE(b->text().contains("no such trigger"));
        map.setTriggers({ { "Jumping", t } });
        bool said = false;
        for (auto b : map.findChildren<QPushButton *>())
            said |= b->text().contains("no such trigger");
        CHECK(said);
    }
}
