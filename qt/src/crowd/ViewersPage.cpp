#include "crowd/ViewersPage.hpp"

#include "UiKit.hpp"
#include "crowd/commands.h"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

using crowd::Role;
using crowd::Verb;

namespace
{
QString qs(const std::string &s) { return QString::fromStdString(s); }

QLabel *help(const QString &text, QWidget *parent)
{
    auto l = new QLabel(text, parent);
    l->setWordWrap(true);
    ui::setTone(l, ui::Tone::Secondary);
    return l;
}

QSpinBox *spin(const char *object, int lo, int hi, const QString &suffix, const QString &tip, QWidget *parent)
{
    auto s = new QSpinBox(parent);
    s->setObjectName(object);
    s->setRange(lo, hi);
    s->setSuffix(suffix);
    s->setToolTip(tip);
    s->setKeyboardTracking(false); // "30" isn't 3 first
    return s;
}

// A row whose label a screen reader finds: a layout has no buddy to give it.
void addRow(QFormLayout *form, const QString &label, QWidget *field)
{
    field->setAccessibleName(label);
    form->addRow(label, ui::row(field));
}

struct Row
{
    Verb verb;
    const char *label, *tip;
};
const Row kRows[crowd::kVerbs] = {
    { Verb::Button, QT_TR_NOOP("!1 to !9"), QT_TR_NOOP("Presses that button of the recipe. In a vote the number alone is enough.") },
    { Verb::Chaos, QT_TR_NOOP("!chaos 80"), QT_TR_NOOP("Sets Chaos, all rules' strength, up to the most you allow") },
    { Verb::Reroll, QT_TR_NOOP("!reroll"), QT_TR_NOOP("Re-rolls: the same rules hit other places") },
    { Verb::Strength, QT_TR_NOOP("!strength 2 50"), QT_TR_NOOP("Sets one rule's strength: here the second rule's, to 50%") },
    { Verb::Rule, QT_TR_NOOP("!rule 2 off"), QT_TR_NOOP("Turns one rule on or off: here the second") },
    { Verb::Normal, QT_TR_NOOP("!normal"), QT_TR_NOOP("Takes the corruption away and plays on from here") },
    { Verb::Corrupt, QT_TR_NOOP("!corrupt off"), QT_TR_NOOP("Turns corruption on or off") },
    { Verb::Crashed, QT_TR_NOOP("!crashed"), QT_TR_NOOP("Says the game crashed: it goes back, as with It Crashed") },
};
} // namespace

ViewersPage::ViewersPage(ViewersControl *control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("viewers_page");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(ui::heading(tr("Viewers"), this));
    layout->addWidget(help(tr("The people watching your stream run the corruption: they type <b>!1</b> in the chat to "
                              "press button 1. They can't paint, open files or change your recipes."),
                           this));

    auto service = [&](QCheckBox *&check, const char *check_name, const QString &text, const QString &tip, QLineEdit *&field,
                       const char *field_name, const QString &label, const QString &hint, const QString &field_tip,
                       ui::StatusLine *&state, const char *state_name) {
        layout->addSpacing(ui::sectionGap(this));
        check = new QCheckBox(text, this);
        check->setObjectName(check_name);
        check->setToolTip(tip);
        layout->addLayout(ui::row(check));
        auto form = ui::form();
        field = new QLineEdit(this);
        field->setObjectName(field_name);
        field->setPlaceholderText(hint);
        field->setToolTip(field_tip);
        form->addRow(label, field);
        layout->addLayout(form);
        state = new ui::StatusLine(this);
        state->setObjectName(state_name);
        layout->addWidget(state);
        connect(check, &QCheckBox::clicked, this, [this] { changed(); });
        connect(field, &QLineEdit::editingFinished, this, [this] { changed(); });
    };
    service(twitch, "viewers_twitch", tr("Listen to Twitch chat"),
            tr("Reads your channel's chat for commands. It only reads: no sign-in, and it can't write in the chat."), channel,
            "viewers_channel", tr("Channel"), tr("your channel's name"),
            tr("The channel whose chat to read: its name, or its twitch.tv address"), twitch_state, "viewers_twitch_state");
    service(backend, "viewers_backend", tr("Listen to another backend"),
            tr("Connects to a program that passes viewers' commands on: a bot, a Discord bridge, a page with buttons. "
               "The guide says how one talks to this app."),
            address, "viewers_address", tr("Address"), tr("ws://127.0.0.1:9000 or wss://…"),
            tr("The backend's WebSocket address. ws:// for a program on this computer; anywhere else it must be wss://. "
               "It is trusted to say who is a moderator."),
            backend_state, "viewers_backend_state");

    layout->addSpacing(ui::sectionGap(this));
    layout->addWidget(ui::heading(tr("Right Now"), this));
    now = new ui::StatusLine(this);
    now->setObjectName("viewers_now");
    layout->addWidget(now);
    votes = new QLabel(this);
    votes->setObjectName("viewers_votes");
    votes->setTextFormat(Qt::PlainText);
    votes->setWordWrap(true);
    layout->addWidget(votes);
    last = new ui::StatusLine(this);
    last->setObjectName("viewers_last");
    layout->addWidget(last);
    auto buttons = new QHBoxLayout;
    pause = new QPushButton(ui::icon("player-pause"), tr("Pause Viewers"), this);
    pause->setObjectName("viewers_pause");
    pause->setAutoDefault(false);
    pause->setCheckable(true);
    pause->setToolTip(tr("Stops doing what viewers say at once, and forgets what waits. It stays connected; click again to go on."));
    copy = new QPushButton(ui::icon("copy"), tr("Copy Commands"), this);
    copy->setObjectName("viewers_copy");
    copy->setAutoDefault(false);
    copy->setToolTip(tr("Copies one line with what everyone can type now, the recipe's buttons too, to pin in your chat"));
    buttons->addWidget(pause);
    buttons->addWidget(copy);
    buttons->addStretch(1);
    layout->addLayout(buttons);
    connect(pause, &QPushButton::clicked, this, [this](bool on) {
        if (this->control)
            this->control->pauseViewers(on);
        refresh();
    });
    connect(copy, &QPushButton::clicked, this, [this] {
        if (!this->control)
            return;
        if (auto clip = QGuiApplication::clipboard())
            clip->setText(qs(crowd::cheat_sheet(this->control->viewers().news)));
        copied = 6;
        refresh();
    });

    layout->addSpacing(ui::sectionGap(this));
    layout->addWidget(ui::heading(tr("How It's Decided"), this));
    deciding = ui::form();
    mode = new QComboBox(this);
    mode->setObjectName("viewers_mode");
    mode->addItems({ tr("One command after another"), tr("By vote") });
    ui::itemTips(mode, { tr("Every command runs, in the order they came, with some seconds between them"),
                         tr("Commands are votes: the first opens a round, and when it ends the one with the most votes runs") });
    mode->setToolTip(tr("Whether each command runs, or viewers vote. What only moderators may do always runs at once."));
    addRow(deciding, tr("Commands run"), mode);
    gap = spin("viewers_gap", 0, 300, tr(" s"), tr("How long after one command the next one runs, so each can be seen"), this);
    addRow(deciding, tr("Time between them"), gap);
    wait = spin("viewers_wait", 0, 3600, tr(" s"),
                tr("How long a viewer waits after a command of theirs before the next. Moderators don't wait."), this);
    addRow(deciding, tr("Wait per viewer"), wait);
    round = spin("viewers_round", 5, 300, tr(" s"),
                 tr("How long a vote is open. Your stream is some seconds behind the game: leave time for it."), this);
    addRow(deciding, tr("A vote lasts"), round);
    most = spin("viewers_most", 0, 100, tr("%"), tr("The most viewers can set Chaos, or a rule's strength, to"), this);
    addRow(deciding, tr("Strength at most"), most);
    layout->addLayout(deciding);
    connect(mode, &QComboBox::currentIndexChanged, this, [this] {
        showMode();
        changed();
    });
    for (auto s : { gap, wait, round, most })
        connect(s, &QSpinBox::valueChanged, this, [this] { changed(); });

    layout->addSpacing(ui::sectionGap(this));
    layout->addWidget(ui::heading(tr("Who May Do What"), this));
    auto form = ui::form();
    for (auto &row : kRows)
    {
        auto c = new QComboBox(this);
        c->setObjectName(QString("viewers_who_") + crowd::verb_name(row.verb));
        c->addItems({ tr("Everyone"), tr("Subscribers and VIPs"), tr("Moderators"), tr("Only you"), tr("Nobody") });
        ui::itemTips(c, { tr("Anyone in the chat"), tr("Subscribers, VIPs, moderators and you"),
                          tr("Your moderators and you. It runs at once, also during a vote."),
                          tr("Only the channel's own account. It runs at once, also during a vote."), tr("Turned off, for you too") });
        c->setToolTip(tr("%1. Who may do it.").arg(tr(row.tip)));
        addRow(form, tr(row.label), c);
        who[size_t(row.verb)] = c;
        connect(c, &QComboBox::currentIndexChanged, this, [this] { changed(); });
    }
    layout->addLayout(form);
    layout->addStretch(1);
    ui::alignForms(this);

    fill(control ? control->viewers().settings : crowd::Settings{});
    refresh();
}

void ViewersPage::showMode()
{
    bool vote = mode->currentIndex() == 1;
    // Something paid for still waits its turn during votes, but that is a detail of a backend.
    deciding->setRowVisible(1, !vote);
    deciding->setRowVisible(2, !vote);
    deciding->setRowVisible(3, vote);
}

void ViewersPage::fill(const crowd::Settings &s)
{
    filling = true;
    shown = s;
    twitch->setChecked(s.twitch);
    backend->setChecked(s.backend);
    if (!channel->hasFocus())
        channel->setText(qs(s.channel));
    if (!address->hasFocus())
        address->setText(qs(s.backend_url));
    mode->setCurrentIndex(s.vote ? 1 : 0);
    gap->setValue(s.gap_s);
    wait->setValue(s.viewer_wait_s);
    round->setValue(s.round_s);
    most->setValue(int(s.chaos_max * 100 + 0.5));
    for (size_t i = 0; i < crowd::kVerbs; i++)
        who[i]->setCurrentIndex(int(s.who[i]));
    showMode();
    filling = false;
}

void ViewersPage::changed()
{
    if (filling || !control)
        return;
    crowd::Settings s;
    s.twitch = twitch->isChecked();
    s.channel = channel->text().trimmed().toStdString();
    s.backend = backend->isChecked();
    s.backend_url = address->text().trimmed().toStdString();
    s.vote = mode->currentIndex() == 1;
    s.gap_s = gap->value();
    s.viewer_wait_s = wait->value();
    s.round_s = round->value();
    s.chaos_max = most->value() / 100.0;
    for (size_t i = 0; i < crowd::kVerbs; i++)
        s.who[i] = Role(who[i]->currentIndex());
    if (s == control->viewers().settings)
        return; // leaving a field untouched keeps what is said about it
    problem = control->setViewers(s);
    auto kept = control->viewers().settings;
    problem_is_backend = s.backend && !kept.backend;
    fill(kept);
    refresh();
}

void ViewersPage::refresh()
{
    ViewersState s = control ? control->viewers() : ViewersState{};
    if (!(s.settings == shown))
        fill(s.settings); // changed from somewhere else
    auto show = [&](ui::StatusLine *line, const ViewersLine &l, bool on, const QString &off, bool its_problem) {
        if (its_problem)
            line->setMessage(qs(problem), ui::Tone::Error);
        else if (!on)
            line->setMessage(off, ui::Tone::Secondary);
        else
            line->setMessage(qs(l.words), l.ready ? ui::Tone::Ok : ui::Tone::Warning);
    };
    show(twitch_state, s.twitch, s.settings.twitch, tr("Off."), !problem.empty() && !problem_is_backend);
    show(backend_state, s.backend, s.settings.backend, tr("Off."), !problem.empty() && problem_is_backend);

    pause->setEnabled(s.on());
    {
        QSignalBlocker block(pause);
        pause->setChecked(s.paused);
    }
    pause->setText(s.paused ? tr("Viewers Paused") : tr("Pause Viewers"));
    copy->setEnabled(!crowd::cheat_sheet(s.news).empty());

    auto &n = s.news;
    if (copied > 0 && copied--)
        now->setMessage(tr("Copied. Pin it in your chat."), ui::Tone::Ok);
    else if (!s.on())
        now->setMessage(tr("Nobody is listened to: turn on a chat above."), ui::Tone::Secondary);
    else if (s.paused)
        now->setMessage(tr("Paused: what viewers say does nothing."), ui::Tone::Warning);
    else if (!n.game.loaded)
        now->setMessage(tr("Waiting for a game."), ui::Tone::Secondary);
    else if (!n.game.running)
        now->setMessage(tr("Waiting for corruption to run."), ui::Tone::Secondary);
    else if (!n.options.empty())
        now->setMessage(tr("A vote ends in %1 s.").arg(n.ends_in));
    else if (n.voting)
        now->setMessage(tr("The first vote opens a round."));
    else if (n.waiting)
        now->setMessage(n.waiting == 1 ? tr("1 command waits its turn.") : tr("%1 commands wait their turn.").arg(n.waiting));
    else
        now->setMessage(tr("Listening."));

    QStringList lines;
    for (size_t i = 0; i < n.options.size() && i < 5; i++)
        lines << tr("%1  %2: %3").arg(qs(n.options[i].say), qs(n.options[i].text)).arg(n.options[i].votes);
    votes->setText(lines.join('\n'));
    votes->setVisible(!lines.isEmpty());
    last->setMessage(n.last.empty() ? QString() : tr("Last: %1").arg(qs(n.last)), ui::Tone::Secondary);
    last->setVisible(!n.last.empty());
}
