#include "ShowWindow.hpp"
#include "ExploreRunner.hpp"
#include "UiKit.hpp"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace corrupt;

namespace
{
constexpr size_t kFewLeft = 3;        // then it looks for more
constexpr double kSearchMinutes = 5;  // each time
constexpr double kEnoughToKeep = 5;   // seconds played, to make a first moment of them

QString qs(const std::string &s) { return QString::fromStdString(s); }
} // namespace

ShowWindow::ShowWindow(CorruptionControl &control, ExploreRunner &runner, QWidget *parent)
    : QDialog(parent), control(control), runner(runner)
{
    setObjectName("show_window");
    setWindowTitle(tr("The Show"));
    resize(620, 0);
    auto layout = new QVBoxLayout(this);
    heading = ui::heading({}, this);
    heading->setObjectName("show_heading");
    heading->setTextFormat(Qt::PlainText);
    heading->setWordWrap(true);
    layout->addWidget(heading);
    about = new QLabel(this);
    about->setObjectName("show_about");
    about->setTextFormat(Qt::PlainText);
    about->setWordWrap(true);
    ui::setTone(about, ui::Tone::Secondary);
    layout->addWidget(about);
    strip = new QLabel(this);
    strip->setObjectName("show_strip");
    strip->setToolTip(tr("Six pictures across the run"));
    layout->addWidget(strip);
    progress = new QProgressBar(this);
    progress->setObjectName("show_progress");
    progress->setAccessibleName(tr("How far it is"));
    progress->setToolTip(tr("How far this one is. The next comes by itself."));
    progress->setTextVisible(false);
    progress->setMaximumHeight(8);
    layout->addWidget(progress);

    auto button = [&](const char *icon, const QString &text, const char *name, const QString &tip, QHBoxLayout *row, auto does) {
        auto b = new QPushButton(ui::icon(icon), text, this);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, does);
        row->addWidget(b);
        return b;
    };
    auto first = new QHBoxLayout;
    good_button = button("thumb-up", tr("Good Find"), "show_good",
                         tr("The game breaks or acts wrong in a way worth seeing. It stays with the find, for everyone in the library. Key: G"), first,
                         [this] { rate(true); });
    good_button->setShortcut(Qt::Key_G);
    not_button = button("thumb-down", tr("Not a Find"), "show_not",
                        tr("Dull, garbage, or nothing really broken: on to the next, and this one won't be on again for you. Key: N"), first,
                        [this] { rate(false); });
    not_button->setShortcut(Qt::Key_N);
    keep_button = button("device-floppy", tr("Keep as Recipe"), "show_keep",
                         tr("Save it in the library as a recipe that starts from the same moment and does the same: "
                            "open it in the recipe list and press Corrupt to play it yourself."),
                         first, [this] { keep(); });
    first->addStretch(1);
    layout->addLayout(first);
    auto second = new QHBoxLayout;
    previous_button = button("arrow-back-up", tr("Previous"), "show_previous", tr("The one before this, from its start"), second, [this] {
        auto &was = order.shown();
        if (back + 1 < was.size())
            play(was[was.size() - 1 - ++back]);
    });
    again_button = button("refresh", tr("Again"), "show_again", tr("This one from its start. Key: A"), second, [this] {
        if (on)
            play(*on);
    });
    again_button->setShortcut(Qt::Key_A);
    next_button = button("player-play", tr("Next"), "show_next", tr("On to the next one now. After you took over: go on with the show. Key: Right arrow"),
                         second, [this] { next(); });
    next_button->setShortcut(Qt::Key_Right);
    second->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("End the show. The game is yours from where it is."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    second->addWidget(close_button);
    layout->addLayout(second);

    more_check = new QCheckBox(tr("Look for more when it runs short"), this);
    more_check->setObjectName("show_more");
    more_check->setChecked(true);
    more_check->setToolTip(tr("With three or fewer left, the explorer tries new corruptions of one of your kept moments for five "
                              "minutes, in the background. It uses one processor core. The best are on as soon as they're found."));
    layout->addWidget(more_check);
    search = new QLabel(this);
    search->setObjectName("show_search");
    search->setTextFormat(Qt::PlainText);
    search->setWordWrap(true);
    ui::setTone(search, ui::Tone::Secondary);
    layout->addWidget(search);
    message = new ui::StatusLine(this);
    message->setObjectName("show_message");
    message->hide();
    layout->addWidget(message);

    timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, &ShowWindow::refresh);
    showOne();
}

void ShowWindow::begin()
{
    auto s = control.status();
    message->hide();
    game = s.game.sha256;
    next();
}

// The library's finds, without those that turned out not to play here.
void ShowWindow::readList()
{
    list = control.explorations();
    for (auto &e : list)
        std::erase_if(e.exploration.candidates, [&](const Candidate &c) {
            return std::find(broken.begin(), broken.end(), ShowPick{ e.dir, c.id }) != broken.end();
        });
}

// Somebody who has kept nothing yet: the seconds just played are the first moment.
void ShowWindow::keepFirst()
{
    auto s = control.status();
    if (!s.game_loaded || kept_first || !list.empty() || !control.moments().empty())
        return;
    if (control.libraryRoot().empty())
        say(tr("The show needs a library folder, for the moments and what's found from them. Choose one in Settings first."), false);
    else if (s.keep_seconds >= kEnoughToKeep)
    {
        kept_first = true;
        control.keepMoment();
        say(tr("Kept the last %1 seconds as a moment, to look for corruptions of.").arg(QLocale().toString(s.keep_seconds, 'f', 0)));
    }
    else
        say(tr("Play for ten seconds first, somewhere with something going on, then press Next."), false);
}

void ShowWindow::next()
{
    readList();
    keepFirst();
    back = 0;
    auto pick = order.next(list, control.rater());
    while (pick && !play(*pick)) // each that doesn't play leaves the list, so this ends
    {
        readList();
        pick = order.next(list, control.rater());
    }
    if (!pick)
    {
        on.reset();
        now = Now::Waiting;
        showOne();
    }
    lookForMore();
}

// False: it can't be played here, and won't be asked for again.
bool ShowWindow::play(const ShowPick &pick)
{
    auto [e, c] = find_pick(list, pick);
    if (!c)
    {
        on.reset();
        now = Now::Waiting;
        broken.push_back(pick);
        say(tr("That one is gone from the library."), false);
        showOne();
        return false;
    }
    auto before = control.status(); // before asking: a paused game may start it at once
    auto error = control.playMoment(pick.dir / c->moment_file);
    over = before.moments_over, failed = before.moments_failed, takeovers = before.takeovers;
    on = pick;
    now = error.empty() ? Now::Playing : Now::Waiting;
    if (!error.empty())
    {
        broken.push_back(pick);
        say(qs(error), false);
    }
    showOne();
    return error.empty();
}

void ShowWindow::rate(bool good)
{
    auto [e, c] = on ? find_pick(list, *on) : std::pair<const Library::ExplorationEntry *, const Candidate *>{};
    if (!c)
        return;
    auto it = e->ratings.find(control.rater());
    auto mine = it == e->ratings.end() ? nullptr : rating_of(it->second, c->id);
    bool take_back = good && mine && mine->good;
    auto error = control.rateExplored(on->dir, *c, take_back ? std::nullopt : std::optional<bool>(good));
    if (!error.empty())
        return say(qs(error), false);
    readList();
    message->hide();
    if (good)
        showOne();
    else
        next();
}

void ShowWindow::keep()
{
    auto [e, c] = on ? find_pick(list, *on) : std::pair<const Library::ExplorationEntry *, const Candidate *>{};
    if (!c)
        return;
    auto r = control.keepExplored(on->dir, *c, e->exploration.moment);
    say(r.error.empty() ? tr("Kept as %1 in the recipe list.").arg(qs(r.path.filename().string())) : qs(r.error), r.error.empty());
}

// One search at a time, and only while the show is on.
void ShowWindow::lookForMore()
{
    auto s = control.status();
    if (!more_check->isChecked() || runner.state().running || !s.game_loaded || order.left(list, control.rater()) > kFewLeft)
        return;
    if (started_runner && !runner.state().error.isEmpty()) // it failed: again would fail again
    {
        started_runner = false;
        more_check->setChecked(false);
        return say(runner.state().error, false);
    }
    auto moments = control.moments();
    int i = moment_to_explore(moments, list);
    if (i < 0)
        return;
    auto &m = moments[size_t(i)];
    auto error = runner.start(s.rom_file, m.path, qs(m.name), control.libraryRoot(), qs(control.me()), kSearchMinutes);
    started_runner = error.isEmpty();
    if (!error.isEmpty())
    {
        more_check->setChecked(false); // or it would ask again five times a second
        say(error, false);
    }
}

void ShowWindow::refresh()
{
    if (isVisible() && onPlay) // again each time: a click in the game's window and back would leave it paused
        onPlay(true);
    auto s = control.status();
    if (!s.game_loaded || s.game.sha256 != game) // another game: another show
    {
        order = {};
        on.reset();
        list.clear();
        broken.clear();
        kept_first = false;
        now = Now::Waiting;
        game = s.game.sha256;
    }
    else if (now == Now::Playing && !s.moment_playing)
    {
        if (s.moments_failed != failed && on)
        {
            broken.push_back(*on);
            say(tr("One didn't play: its saved state doesn't load here. It's left out."), false);
            next();
        }
        else if (s.moments_over != over)
            next();
        else // the pad, or Corrupt, a loaded state, Back to Normal: whatever it was, somebody did it
        {
            now = Now::Yours;
            took_over = s.takeovers != takeovers;
            showOne();
        }
    }
    else if (now == Now::Waiting && ++ticks % 10 == 0)
    {
        readList();
        if (order.left(list, control.rater()))
            next();
        else
            lookForMore();
    }
    progress->setRange(0, 1000);
    progress->setValue(now == Now::Playing && s.moment_seconds > 0 ? int(1000 * s.moment_at / s.moment_seconds) : 0);

    auto &r = runner.state();
    size_t left = order.left(list, control.rater());
    QString text = r.running && r.normal_of && r.normal_done < r.normal_of
                       ? tr("Looking for more in “%1”: playing it without corruption first (%2 of %3).").arg(r.moment).arg(r.normal_done).arg(r.normal_of)
                   : r.running ? tr("Looking for more in “%1”: %2 tried.").arg(r.moment, QLocale().toString(r.tried))
                               : QString();
    if (left)
        text += (text.isEmpty() ? "" : " ") + (left == 1 ? tr("1 more is waiting.") : tr("%1 more are waiting.").arg(left));
    search->setText(text);
    if (now == Now::Waiting && ticks % 10 == 0) // it reads the library's folder
        showOne();
}

// The words, the pictures and the buttons for what's on.
void ShowWindow::showOne()
{
    auto [e, c] = on ? find_pick(list, *on) : std::pair<const Library::ExplorationEntry *, const Candidate *>{};
    bool one = c != nullptr;
    good_button->setEnabled(one);
    not_button->setEnabled(one);
    keep_button->setEnabled(one);
    again_button->setEnabled(one);
    previous_button->setEnabled(back + 1 < order.shown().size());
    next_button->setText(now == Now::Yours ? tr("Go On") : tr("Next"));
    if (!one)
    {
        heading->setText(tr("Nothing to show yet"));
        about->setText(runner.state().running
                           ? tr("The first ones come in a minute or two. Play on meanwhile: the show starts by itself.")
                       : control.moments().empty()
                           ? tr("The show is made from moments of your own play. Press F8 when something is going on, then come back.")
                           : tr("Tick the box below, and the explorer looks for corruptions of your kept moments."));
        strip->hide();
        return;
    }
    heading->setText(now == Now::Yours ? tr("Yours from here") : qs(c->what));
    QString text = tr("From “%1”.").arg(qs(e->exploration.moment));
    if (e->exploration.normal.runs)
        text += " " + qs(why_kept(*c, e->exploration.normal));
    if (now == Now::Yours && !took_over)
        text = tr("You went on with something else. Go On when you want the next one.");
    else if (now == Now::Yours)
        text = tr("You took over, with what this one had done to the game: %1. Go On when you've had enough.").arg(qs(c->what));
    if (auto said = ratings_text(e->ratings, c->id, control.rater()); !said.empty())
        text += " " + qs(said);
    about->setText(text);
    auto it = e->ratings.find(control.rater());
    auto mine = it == e->ratings.end() ? nullptr : rating_of(it->second, c->id);
    good_button->setText(mine && mine->good ? tr("Rated Good Find") : tr("Good Find"));
    good_button->setIcon(ui::icon(mine && mine->good ? "circle-check" : "thumb-up"));
    QPixmap picture(qs((on->dir / c->strip_file).string()));
    strip->setVisible(!picture.isNull());
    if (!picture.isNull())
        strip->setPixmap(picture.scaledToWidth(590, Qt::SmoothTransformation));
}

void ShowWindow::say(const QString &text, bool good)
{
    message->setMessage(text, good ? ui::Tone::Ok : ui::Tone::Error);
    message->show();
}

void ShowWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (onPlay)
        onPlay(true);
    timer->start();
}

void ShowWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    if (now == Now::Playing)
        control.stopMoment();
    if (started_runner && runner.state().running)
        runner.stop(); // what it found stays
    started_runner = false;
    now = Now::Waiting;
    if (onPlay)
        onPlay(false);
    QDialog::hideEvent(event);
}
