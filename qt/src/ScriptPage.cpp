#include "ScriptPage.hpp"
#include "UiKit.hpp"

#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QPushButton>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTableWidget>
#include <QTextBlock>
#include <QTimer>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
constexpr int kLookEvery = 100;   // ms, as the Triggers page
constexpr int kTypingRests = 600; // ms without a key before the script is used

QString qs(const std::string &s) { return QString::fromStdString(s); }

QString first_word(const QString &line)
{
    static const QRegularExpression word("^\\s*([A-Za-z]+)");
    return word.match(line).captured(1).toLower();
}

// Its words bold, its notes quiet. Colours from the palette, so light and dark both work.
class Highlighter : public QSyntaxHighlighter
{
  public:
    Highlighter(QTextDocument *document, QWidget *widget) : QSyntaxHighlighter(document), widget(widget) {}

  protected:
    void highlightBlock(const QString &text) override
    {
        // A name can hold any word ("Every third"), so on the lines that name a trigger only the
        // words around it count.
        static const QRegularExpression names("^\\s*(trigger|fire|on(?:\\s+not)?|turn)\\s", QRegularExpression::CaseInsensitiveOption),
            ending("\\s(on|off)\\s*$", QRegularExpression::CaseInsensitiveOption),
            words("\"[^\"]*\"|\\b(var|every|frames?|if|else|elseif|elif|end|then|not|and|or)\\b",
                  QRegularExpression::CaseInsensitiveOption);
        QTextCharFormat bold;
        bold.setFontWeight(QFont::Bold);
        auto mark = [&](const QRegularExpressionMatch &m) {
            if (m.capturedLength(1) > 0)
                setFormat(int(m.capturedStart(1)), int(m.capturedLength(1)), bold);
        };
        if (auto m = names.match(text); m.hasMatch())
        {
            mark(m);
            if (first_word(text) == "turn")
                mark(ending.match(text));
        }
        else
            for (auto it = words.globalMatch(text); it.hasNext();)
                mark(it.next());
        bool quoted = false;
        for (int i = 0; i < text.size(); i++)
        {
            if (text[i] == '"')
                quoted = !quoted;
            else if (!quoted && ((text[i] == '#' && text.mid(i + 1, 1) != "$") || text.mid(i, 2) == "//"))
            {
                QTextCharFormat quiet;
                quiet.setForeground(ui::toneColor(ui::Tone::Secondary, widget->palette()));
                setFormat(i, int(text.size()) - i, quiet);
                break;
            }
        }
    }

  private:
    QWidget *widget;
};

bool plain_name(const QString &name)
{
    static const QRegularExpression plain("^[A-Za-z_][A-Za-z0-9_]*$");
    return plain.match(name).hasMatch();
}
} // namespace

int script_depth(const QStringList &before, const QString &line)
{
    int depth = 0;
    for (auto &l : before)
    {
        auto w = first_word(l);
        if (w == "on" || w == "every" || w == "if")
            depth++;
        else if (w == "end")
            depth = std::max(0, depth - 1);
    }
    auto w = first_word(line);
    if (w == "end" || w == "else" || w == "elseif" || w == "elif")
        depth--;
    return std::max(0, depth);
}

void ScriptEdit::keyPressEvent(QKeyEvent *event)
{
    if (isReadOnly())
        return QPlainTextEdit::keyPressEvent(event);
    if (event->key() == Qt::Key_Tab && !event->modifiers())
        return insertPlainText("    ");
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && !(event->modifiers() & ~Qt::KeypadModifier))
    {
        auto cursor = textCursor();
        cursor.beginEditBlock();
        cursor.removeSelectedText();
        QStringList before;
        for (auto b = document()->begin(); b != cursor.block(); b = b.next())
            before << b.text();
        QString line = cursor.block().text();
        auto w = first_word(line);
        if (cursor.atBlockEnd() && (w == "end" || w.startsWith("el"))) // it closes: back out with it
        {
            QString tidy = QString(4 * script_depth(before, line), ' ') + line.trimmed();
            cursor.select(QTextCursor::BlockUnderCursor);
            cursor.movePosition(QTextCursor::StartOfBlock);
            cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
            cursor.insertText(tidy);
            line = tidy;
        }
        before << line.left(cursor.positionInBlock());
        cursor.insertText("\n" + QString(4 * script_depth(before, {}), ' '));
        cursor.endEditBlock();
        setTextCursor(cursor);
        ensureCursorVisible();
        return;
    }
    QPlainTextEdit::keyPressEvent(event);
}

void ScriptEdit::focusOutEvent(QFocusEvent *event)
{
    QPlainTextEdit::focusOutEvent(event);
    if (onLeft)
        onLeft();
}

ScriptPage::ScriptPage(CorruptionControl &control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("script_page");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(ui::heading(tr("Script"), this));
    auto intro = new QLabel(tr("For what a rule can't say alone: count jumps, wait for two things at once, switch something "
                               "on until later. A script listens to the game's triggers, keeps numbers, and makes triggers "
                               "of its own. Pick those in a rule's <b>When</b>, or in a <b>Strength Map</b>, like any other. "
                               "It belongs to the recipe, and is saved and shared with it."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);

    auto top = new QHBoxLayout;
    auto menu_button = [&](const QString &text, const QString &tip, const char *name) {
        auto b = new QPushButton(ui::icon("chevron-down"), text, this);
        b->setLayoutDirection(Qt::RightToLeft);
        b->setToolTip(tip);
        b->setObjectName(name);
        top->addWidget(b);
        return b;
    };
    trigger_button = menu_button(tr("Insert Trigger"),
                                 tr("Put one of the game's triggers, or the script's own, where the cursor is. On an empty "
                                    "line it starts a block that runs each time the trigger turns true."),
                                 "script_insert_trigger");
    example_button = menu_button(tr("Examples"), tr("Add a small script that works to the end of this one, to change to your liking"),
                                 "script_examples");
    top->addStretch(1);
    layout->addLayout(top);

    auto columns = new QHBoxLayout;
    columns->setSpacing(12);
    layout->addLayout(columns, 1);
    edit = new ScriptEdit(this);
    edit->setObjectName("script_text");
    edit->setAccessibleName(tr("The recipe's script"));
    edit->setToolTip(tr("The recipe's script. It is used as soon as you stop typing, if it makes sense."));
    edit->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setPlaceholderText(tr("var jumps = 0\ntrigger Three jumps\n\non Jumping\n    jumps += 1\n    if jumps > 2\n"
                                "        jumps = 0\n        fire Three jumps\n    end\nend"));
    edit->setMinimumHeight(14 * edit->fontMetrics().lineSpacing());
    new Highlighter(edit->document(), edit);
    columns->addWidget(edit, 3);

    auto side = new QVBoxLayout;
    columns->addLayout(side, 2);
    side->addWidget(ui::heading(tr("Right Now"), this));
    values = new QTableWidget(0, 2, this);
    values->setObjectName("script_values");
    values->setHorizontalHeaderLabels({ tr("Name"), tr("Value") });
    values->horizontalHeaderItem(0)->setToolTip(tr("The script's variables, then its own triggers"));
    values->horizontalHeaderItem(1)->setToolTip(tr("What a variable holds; whether a trigger is true, and how often it "
                                                   "turned true since the run started"));
    values->horizontalHeader()->setHighlightSections(false);
    values->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    values->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    values->setColumnWidth(1, values->fontMetrics().horizontalAdvance(tr("false · %1 times").arg(QLocale().toString(12345))) + 24);
    values->verticalHeader()->setVisible(false);
    values->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    values->setEditTriggers(QAbstractItemView::NoEditTriggers);
    values->setSelectionMode(QAbstractItemView::NoSelection);
    values->setFocusPolicy(Qt::NoFocus);
    values->setAccessibleName(tr("What the script's variables and triggers are right now"));
    values->setToolTip(tr("What the script's variables and triggers are right now"));
    values->setMinimumWidth(values->columnWidth(1) + 14 * values->fontMetrics().averageCharWidth());
    side->addWidget(values, 1);
    values_empty = new QLabel(tr("The script's variables and triggers show here."), this);
    values_empty->setObjectName("script_values_empty");
    values_note = new QLabel(tr("They move while you corrupt."), this);
    values_note->setObjectName("script_values_note");
    for (auto l : { values_empty, values_note })
    {
        l->setWordWrap(true);
        ui::setTone(l, ui::Tone::Secondary);
        side->addWidget(l);
    }
    side->addSpacing(ui::sectionGap(this));
    side->addWidget(ui::heading(tr("The Words"), this));
    auto words = new QLabel(this);
    words->setObjectName("script_words");
    words->setTextFormat(Qt::RichText);
    words->setWordWrap(true);
    ui::setTone(words, ui::Tone::Secondary);
    auto row = [](const QString &code, const QString &what) {
        return QString("<tr><td style='white-space:nowrap; padding-right:10px'><code>%1</code></td><td>%2</td></tr>")
            .arg(code.toHtmlEscaped(), what);
    };
    words->setText("<table cellspacing='0' cellpadding='1'>" + row("var n = 0", tr("a number to keep")) +
                   row("trigger T", tr("a trigger of its own")) + row("on X … end", tr("each time X turns true")) +
                   row("on not X … end", tr("each time X turns false")) + row("every frame … end", tr("60 times a second")) +
                   row("every 60 frames … end", tr("once a second")) + row("n = 5, n += 1, n++", tr("change a number")) +
                   row("if n > 2 and X … end", tr("also <code>else if</code>, <code>else</code>")) +
                   row("fire T", tr("true for one frame")) + row("turn T on", tr("true until <code>turn T off</code>")) +
                   row("\"Two words\"", tr("quotes in an if, when a name has a space")) + row("# …", tr("a note to yourself")) +
                   "</table>");
    side->addWidget(words);
    side->addStretch(0);

    message = new ui::StatusLine(this);
    message->setObjectName("script_message");
    layout->addWidget(message);

    auto pop = [this](QPushButton *button, std::function<void(QMenu &)> fill) {
        connect(button, &QPushButton::clicked, this, [button, fill] {
            QMenu menu(button);
            menu.setToolTipsVisible(true);
            fill(menu);
            menu.exec(button->mapToGlobal(QPoint(0, button->height())));
        });
    };
    pop(trigger_button, [this](QMenu &menu) {
        auto own = this->control.status().script_triggers;
        for (auto &name : own)
            menu.addAction(qs(name), this, [this, name] { insertTrigger(qs(name)); })->setToolTip(tr("One of the script's own"));
        if (!own.empty())
            menu.addSeparator();
        auto game = this->control.triggers();
        for (auto &[name, t] : game)
            if (std::find(own.begin(), own.end(), name) == own.end())
                menu.addAction(qs(name), this, [this, name = name] { insertTrigger(qs(name)); })
                    ->setToolTip(tr("True while %1").arg(qs(describe_memory_trigger(t))));
        if (game.empty())
        {
            auto none = menu.addAction(tr("This game has no triggers yet"));
            none->setToolTip(tr("Make one on the Triggers page, then come back"));
            none->setEnabled(false);
        }
    });
    pop(example_button, [this](QMenu &menu) {
        menu.addAction(tr("Every Third Time"), this, [this] { insertExample(0); })
            ->setToolTip(tr("Counts how often a trigger turns true, and fires one of its own on every third"));
        menu.addAction(tr("On, Then Off Again"), this, [this] { insertExample(1); })
            ->setToolTip(tr("A trigger that one jump switches on and the next switches off"));
        menu.addAction(tr("After Two Seconds"), this, [this] { insertExample(2); })
            ->setToolTip(tr("Turns true once something has been so for two seconds, until it stops"));
    });

    typing = new QTimer(this);
    typing->setSingleShot(true);
    typing->setInterval(kTypingRests);
    connect(typing, &QTimer::timeout, this, &ScriptPage::apply);
    connect(edit, &QPlainTextEdit::textChanged, this, [this] {
        if (loading || edit->toPlainText().toStdString() == known)
            return;
        typing->start();
    });
    edit->onLeft = [this] {
        if (typing->isActive())
            apply();
    };
    looking = new QTimer(this);
    looking->setInterval(kLookEvery);
    connect(looking, &QTimer::timeout, this, &ScriptPage::look);
    refresh(control.status());
}

void ScriptPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    look();
    looking->start();
}

void ScriptPage::hideEvent(QHideEvent *event)
{
    looking->stop();
    if (typing->isActive())
        apply();
    QWidget::hideEvent(event);
}

void ScriptPage::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && edit)
        if (auto h = edit->document()->findChild<QSyntaxHighlighter *>())
        {
            loading = true; // new colours, not new text
            h->rehighlight();
            loading = false;
        }
}

void ScriptPage::refresh(const PanelStatus &status)
{
    usable = status.game_loaded && status.has_recipe;
    for (QWidget *w : std::initializer_list<QWidget *>{ edit, trigger_button, example_button })
        w->setEnabled(usable);
    values_note->setVisible(usable && !status.engine.active && !shown_names.empty());
    if (status.recipe_generation != recipe) // another recipe: what was typed belonged to the last one
    {
        recipe = status.recipe_generation;
        typing->stop();
        known.clear();
        error.reset();
        loading = true;
        edit->clear();
        loading = false;
    }
    look();
}

void ScriptPage::look()
{
    auto now = usable ? control.lookAtScript() : ScriptLook{};
    if (now.text != known) // changed elsewhere: loaded, renamed, taken out on the Recipe page
    {
        typing->stop();
        known = now.text;
        error.reset();
        loading = true;
        edit->setPlainText(qs(known));
        loading = false;
    }
    showValues(now);
    sayHow();
}

void ScriptPage::apply()
{
    typing->stop();
    if (!usable)
        return;
    auto text = edit->toPlainText().toStdString();
    error = control.setScript(text);
    if (!error)
        known = text;
    look();
}

void ScriptPage::sayHow()
{
    markLine(error ? error->line : 0);
    if (!usable)
        return message->setMessage(tr("Load a game first."), ui::Tone::Secondary);
    if (error)
    {
        QString what = error->line ? tr("Line %1: %2.").arg(error->line).arg(qs(error->what)) : qs(error->what) + ".";
        return message->setMessage(known.empty() ? what : tr("%1 Until then, the last version that worked goes on.").arg(what),
                                   ui::Tone::Error);
    }
    if (known.empty())
        return message->setMessage(tr("No script yet. Type one, or start from an example."), ui::Tone::Secondary);
    message->setMessage(tr("In use. Pick its triggers in a rule's When or a Strength Map."), ui::Tone::Ok);
}

void ScriptPage::markLine(int line)
{
    QList<QTextEdit::ExtraSelection> marks;
    if (line > 0)
        if (auto block = edit->document()->findBlockByNumber(line - 1); block.isValid())
        {
            QTextEdit::ExtraSelection s;
            s.cursor = QTextCursor(block);
            QColor c = ui::toneColor(ui::Tone::Error, palette());
            c.setAlpha(50);
            s.format.setBackground(c);
            s.format.setProperty(QTextFormat::FullWidthSelection, true);
            marks << s;
        }
    auto was = edit->extraSelections();
    if (was.size() != marks.size() ||
        (!marks.isEmpty() && was[0].cursor.blockNumber() != marks[0].cursor.blockNumber()))
        edit->setExtraSelections(marks);
}

void ScriptPage::showValues(const ScriptLook &now)
{
    std::vector<QString> names;
    for (auto &[name, value] : now.variables)
        names.push_back(qs(name));
    for (auto &t : now.triggers)
        names.push_back(qs(t.name));
    if (names != shown_names)
    {
        shown_names = names;
        values->setRowCount(int(names.size()));
        for (int i = 0; i < int(names.size()); i++)
        {
            bool variable = size_t(i) < now.variables.size();
            auto name = new QTableWidgetItem(names[size_t(i)]);
            name->setToolTip(variable ? tr("A variable of the script") : tr("A trigger the script makes"));
            values->setItem(i, 0, name);
            auto value = new QTableWidgetItem;
            value->setToolTip(name->toolTip());
            value->setTextAlignment(int((variable ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter));
            values->setItem(i, 1, value);
        }
        values->setVisible(!names.empty());
        values_empty->setVisible(names.empty());
    }
    int row = 0;
    auto say = [&](const QString &text) {
        if (auto item = values->item(row++, 1); item->text() != text)
            item->setText(text);
    };
    for (auto &[name, value] : now.variables)
        say(QLocale().toString(value));
    for (auto &t : now.triggers)
    {
        QString word = t.on ? tr("true") : tr("false");
        say(!t.times ? word : (t.times == 1 ? tr("%1 · once") : tr("%1 · %2 times")).arg(word).arg(t.times == 1 ? QString() : QLocale().toString(t.times)));
    }
}

void ScriptPage::insertTrigger(const QString &name)
{
    auto cursor = edit->textCursor();
    QString before = cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression whole("^\\s*(on|on\\s+not|fire|turn)\\s+$", QRegularExpression::CaseInsensitiveOption);
    if (cursor.block().text().trimmed().isEmpty() && !cursor.hasSelection())
    {
        // An empty line outside the blocks: a block of its own. Inside one, an if.
        QStringList above;
        for (auto b = edit->document()->begin(); b != cursor.block(); b = b.next())
            above << b.text();
        int depth = script_depth(above, {});
        QString in(4 * depth, ' ');
        QString start = depth ? "if " + (plain_name(name) ? name : "\"" + name + "\"") : "on " + name;
        cursor.movePosition(QTextCursor::StartOfBlock);
        cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
        cursor.insertText(in + start + "\n" + in + "    \n" + in + "end");
        cursor.movePosition(QTextCursor::Up);
        cursor.movePosition(QTextCursor::EndOfBlock);
        edit->setTextCursor(cursor);
    }
    else
        cursor.insertText(whole.match(before).hasMatch() || plain_name(name) ? name : "\"" + name + "\"");
    edit->setFocus();
}

// The game's trigger an example listens to: one about jumping if there is one.
QString ScriptPage::jumpTrigger()
{
    auto all = control.triggers();
    for (auto word : { "jump", "air" })
        for (auto &[name, t] : all)
            if (qs(name).contains(word, Qt::CaseInsensitive))
                return qs(name);
    return all.empty() ? QString("Jumping") : qs(all.begin()->first);
}

QString ScriptPage::freeName(const QString &wanted, bool trigger) const
{
    QString text = edit->toPlainText();
    QString name = wanted;
    for (int i = 2; QRegularExpression("^\\s*(var|trigger)\\s+\"?" + QRegularExpression::escape(name) + "\"?\\s*(=.*)?$",
                                       QRegularExpression::MultilineOption | QRegularExpression::CaseInsensitiveOption)
                        .match(text)
                        .hasMatch();
         i++)
        name = trigger ? QString("%1 %2").arg(wanted).arg(i) : QString("%1%2").arg(wanted).arg(i);
    return name;
}

void ScriptPage::insertExample(int which)
{
    QString on = jumpTrigger(), text;
    QString in_if = plain_name(on) ? on : "\"" + on + "\"";
    if (which == 0)
        text = QString("# Fires once every third time.\nvar %1 = 0\ntrigger %2\n\non %3\n    %1 += 1\n    if %1 > 2\n"
                       "        %1 = 0\n        fire %2\n    end\nend\n")
                   .arg(freeName("count", false), freeName("Every third", true), on);
    else if (which == 1)
    {
        QString mine = freeName("Switched", true);
        text = QString("# One switches it on, the next off again.\ntrigger %1\n\non %2\n    if %3\n        turn %1 off\n    else\n"
                       "        turn %1 on\n    end\nend\n")
                   .arg(mine, on, plain_name(mine) ? mine : "\"" + mine + "\"");
    }
    else
        text = QString("# True once it has lasted two seconds (120 frames), until it stops.\nvar %1 = 0\ntrigger %2\n\n"
                       "every frame\n    if %3\n        %1 += 1\n    else\n        %1 = 0\n        turn %2 off\n    end\n"
                       "    if %1 == 120\n        turn %2 on\n    end\nend\n")
                   .arg(freeName("held", false), freeName("Two seconds", true), in_if);
    auto cursor = QTextCursor(edit->document());
    cursor.movePosition(QTextCursor::End);
    QString have = edit->toPlainText();
    QString gap = have.trimmed().isEmpty() ? "" : have.endsWith("\n\n") ? "" : have.endsWith('\n') ? "\n" : "\n\n";
    cursor.insertText(gap + text);
    edit->setTextCursor(cursor);
    edit->setFocus();
    apply();
}
