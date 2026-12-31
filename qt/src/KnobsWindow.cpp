#include "KnobsWindow.hpp"
#include "UiKit.hpp"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <random>

using namespace corrupt;

namespace
{
constexpr int kLeast = kLeastTurn, kMost = kMostTurn; // quarters
constexpr size_t kSurprise = 8; // knobs turned at once: measured to go on for a minute (#128)
constexpr QSize kThumb{ 92, 80 };

// The three pictures cut to where the first and the last differ, side by side.
QPixmap three_of(const QString &file, double dpr)
{
    QImage all(file);
    constexpr int kGap = 4;
    int w = (all.width() - 2 * kGap) / 3, h = all.height();
    if (all.isNull() || w < 16)
        return {};
    all = all.convertToFormat(QImage::Format_RGB32);
    int left = w, top = h, right = -1, bottom = -1;
    for (int y = 0; y < h; y++)
    {
        auto line = reinterpret_cast<const QRgb *>(all.constScanLine(y));
        for (int x = 0; x < w; x++)
            if (line[x] != line[x + 2 * (w + kGap)])
                left = std::min(left, x), right = std::max(right, x), top = std::min(top, y), bottom = std::max(bottom, y);
    }
    if (right < 0)
        return {};
    // As wide as it is high times the frame's shape, with some room around, and never a few pixels blown up.
    double cw = std::max<double>(right - left + 25, 72), ch = std::max<double>(bottom - top + 25, 62);
    cw = std::max(cw, ch * kThumb.width() / kThumb.height()), ch = std::max(ch, cw * kThumb.height() / kThumb.width());
    if (cw > w || ch > h)
        cw = w, ch = h;
    QRectF cut(std::clamp((left + right) / 2.0 - cw / 2, 0.0, w - cw), std::clamp((top + bottom) / 2.0 - ch / 2, 0.0, h - ch), cw, ch);
    QPixmap out(QSize(kThumb.width() * 3 + 2 * kGap, kThumb.height()) * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    for (int i = 0; i < 3; i++)
        painter.drawImage(QRectF(i * (kThumb.width() + kGap), 0, kThumb.width(), kThumb.height()), all, cut.translated(i * (w + kGap), 0));
    return out;
}
} // namespace

KnobsWindow::KnobsWindow(FunctionSource &source, QWidget *parent) : QDialog(parent), source(source), dice(std::random_device{}())
{
    setObjectName("knobs_window");
    setWindowTitle(tr("Knobs"));
    resize(760, 640);
    runner = new KnobRunner(this);
    auto layout = new QVBoxLayout(this);
    layout->addWidget(ui::heading(tr("The game's own knobs"), this));
    auto intro = new QLabel(tr("Among the game's numbers are its speeds, its gravity and where things go. The app plays your last eight seconds again, "
                               "unseen, with one number turned up and down at a time: where things go a little further one way and a little less the "
                               "other, it's a knob. Walk, jump and shoot first, then press Find Knobs. What's found is kept with the game and shared."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    scroll = new QScrollArea(this);
    scroll->setObjectName("knobs");
    scroll->setAccessibleName(tr("Knobs"));
    scroll->setToolTip(tr("Each knob with three pictures of the same instant: turned down, as it is, turned up"));
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto inside = new QWidget(scroll);
    list = new QVBoxLayout(inside);
    none = new QLabel(inside);
    none->setObjectName("none");
    none->setWordWrap(true);
    none->setAlignment(Qt::AlignCenter);
    ui::setTone(none, ui::Tone::Secondary);
    list->addWidget(none);
    list->addStretch(1);
    scroll->setWidget(inside);
    layout->addWidget(scroll, 1);
    places = new QCheckBox(this);
    places->setObjectName("places");
    places->setToolTip(tr("Knobs that move something by the same distance all the time: where a character's head, a letter or a shadow is drawn. "
                          "Turn a few and it comes apart."));
    connect(places, &QCheckBox::toggled, this, &KnobsWindow::refresh);
    layout->addLayout(ui::row(places));
    message = new ui::StatusLine(this);
    message->setObjectName("message");
    message->hide();
    layout->addWidget(message);

    auto buttons = new QHBoxLayout;
    auto button = [&](const char *icon, const QString &text, const char *name, const QString &tip, auto does) {
        auto b = new QPushButton(ui::icon(icon), text, this);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, does);
        buttons->addWidget(b);
        return b;
    };
    find_button = button("search", tr("Find Knobs"), "find", tr("Look for knobs in what you did in the last eight seconds. About a minute; you can play on, and they come as they're "
                                                                "found. While it looks: stop."),
                         &KnobsWindow::find);
    surprise_button = button("dice-5", tr("Surprise Me"), "surprise", tr("Turn up to eight knobs at random, speeds among them. Again: those go back and others are turned. "
                                                                       "What you turned yourself stays."),
                             &KnobsWindow::surprise);
    back_button = button("arrow-back-up", tr("All Back"), "all_back", tr("Every knob here to where the game had it, out of the game and the recipe"), &KnobsWindow::allBack);
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you turned stays turned."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(close_button);
    layout->addLayout(buttons);

    runner->changed = [this] { refresh(); };
    timer = new QTimer(this);
    timer->setInterval(300);
    connect(timer, &QTimer::timeout, this, &KnobsWindow::refresh);
    refresh();
}

void KnobsWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refresh();
    timer->start();
}

void KnobsWindow::hideEvent(QHideEvent *event)
{
    timer->stop(); // a search goes on
    QDialog::hideEvent(event);
}

void KnobsWindow::find()
{
    message->hide();
    if (runner->running())
        return runner->stop();
    std::filesystem::path moment;
    if (auto err = runner->prepare(moment); !err.isEmpty())
        return say(err, int(ui::Tone::Error));
    JustPlayed p;
    if (auto err = source.justPlayed(moment, p); !err.empty())
        return say(tr("It can't look: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    game = p.game;
    if (auto err = runner->start(p.rom, p.library, QString::fromStdString(p.user)); !err.isEmpty())
        say(err, int(ui::Tone::Error));
    refresh();
}

void KnobsWindow::refresh()
{
    if (auto g = source.gameKey(); !game.empty() && g != game)
    {
        game.clear();
        runner->clear();
        message->hide();
    }
    if (shown_search != runner->search())
        shown_search = runner->search(), taken = fresh = 0;
    for (; taken < runner->found().size(); taken++)
    {
        auto &f = runner->found()[taken];
        auto had = source.knobs();
        fresh += std::none_of(had.begin(), had.end(), [&](const KnobShown &k) { return k.known.knob.at == f.knob.at; });
        if (auto err = source.foundKnob(f.knob, f.picture.toStdString()); !err.empty())
            say(tr("Not kept: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    }
    sync();
    auto kept = source.keptChanges();
    int speeds = 0, others = 0;
    bool any_turned = false;
    for (auto &r : rows)
    {
        bool speed = r->parts[0].speed;
        speed ? speeds++ : others++;
        r->widget->setVisible(speed || places->isChecked() || r->surprised);
        if (!r->slider->isSliderDown())
        {
            QSignalBlocker quiet(r->slider);
            if (auto at = now(*r))
                r->slider->setValue(*at);
            showValue(*r);
        }
        r->in_recipe = std::any_of(r->parts.begin(), r->parts.end(), [&](const Knob &k) { return kept.count(k.data ? k.at : k.at - 1); });
        r->back->setEnabled(r->slider->value() != 0 || r->in_recipe);
        any_turned |= r->back->isEnabled();
    }
    places->setText(tr("Also show the %1 that only say where a piece is drawn").arg(others));
    places->setVisible(others > 0);
    back_button->setEnabled(any_turned);
    surprise_button->setEnabled(!rows.empty());
    find_button->setText(runner->running() ? tr("Stop") : rows.empty() ? tr("Find Knobs") : tr("Find More"));
    find_button->setIcon(ui::icon(runner->running() ? "player-stop" : "search"));
    if (runner->running())
        news->setMessage(runner->of() ? tr("%1 of %2 numbers tried, %3 knobs, %4 of them new. Keep playing.").arg(runner->tried()).arg(runner->of()).arg(runner->found().size()).arg(fresh)
                                      : tr("Playing your last seconds again to see which numbers the game used. Keep playing."));
    else if (!runner->error().isEmpty())
        news->setMessage(tr("It stopped: %1").arg(runner->error()), ui::Tone::Warning);
    else if (runner->of())
        news->setMessage(tr("%1 numbers tried: %2 knobs, %3 of them new.").arg(runner->tried()).arg(runner->found().size()).arg(fresh), fresh ? ui::Tone::Ok : ui::Tone::Normal);
    else
        news->setMessage({});
    none->setVisible(speeds == 0 && (others == 0 || !places->isChecked()));
    none->setText(runner->running() ? tr("The first ones take some seconds.")
                  : !runner->of()   ? tr("Nothing found yet. Do something in the game where a lot moves, then press Find Knobs.")
                                    : tr("No speeds in those seconds. It finds what moved: walk both ways, jump, shoot, then press Find More."));
}

void KnobsWindow::sync()
{
    auto all = source.knobs();
    std::string game_now = source.gameKey(), now = game_now;
    for (auto &k : all)
        now += std::to_string(k.known.knob.at) + '/' + std::to_string(k.known.knob.width) + (k.known.knob.speed ? 's' : 'p') + std::to_string(k.known.knob.value) + (k.known.mine ? 'm' : 't') + (k.known.theirs ? 't' : ' ') + k.known.knob.name + '/' +
               k.known.others_name + '/' + k.known.knob.picture + '\n';
    if (now == shown)
        return;
    shown = now;
    // One found again may be a speed now, or of two bytes: a row of its own then. And another game's are gone.
    bool other_game = std::exchange(rows_of, game_now) != game_now;
    auto known = [&](const Row &r, uint32_t at) {
        auto part = std::find_if(r.parts.begin(), r.parts.end(), [&](const Knob &p) { return p.at == at; });
        return !other_game && part != r.parts.end() && std::any_of(all.begin(), all.end(), [&](const KnobShown &k) {
            auto &n = k.known.knob;
            return n.at == at && n.width == part->width && n.value == part->value && n.speed == part->speed && n.data == part->data;
        });
    };
    std::erase_if(rows, [&](auto &r) {
        std::erase_if(r->known, [&](uint32_t at) { return !known(*r, at); });
        if (r->known.empty())
            r->widget->hide(), r->widget->deleteLater();
        return r->known.empty();
    });
    for (auto &k : all)
    {
        auto has = [&](const Row &r) { return std::find(r.known.begin(), r.known.end(), k.known.knob.at) != r.known.end(); };
        if (std::any_of(rows.begin(), rows.end(), [&](auto &r) { return has(*r); }))
            continue;
        auto with = std::find_if(rows.begin(), rows.end(), [&](auto &r) {
            return std::any_of(r->parts.begin(), r->parts.end(), [&](const Knob &p) { return p.at == k.known.knob.at || turn_together(p, k.known.knob); });
        });
        if (with == rows.end())
        {
            addRow(k);
            continue;
        }
        Row &r = **with;
        std::erase_if(r.parts, [&](const Knob &p) { return p.at == k.known.knob.at; }); // it was filled in
        r.parts.push_back(k.known.knob);
        r.known.push_back(k.known.knob.at);
        fill_in(r.parts, [this](uint32_t at, int width) {
            auto b = source.romClean(at, size_t(width));
            return b.size() < size_t(width) ? 0u : uint32_t(b[0] | (width == 2 ? b[1] << 8 : 0));
        });
        if (int s = r.slider->value()) // turned already: the new ones too
            turn(r, s);
    }
    for (auto &r : rows)
        describe(*r, all);
}

KnobsWindow::Row &KnobsWindow::addRow(const KnobShown &k)
{
    auto r = std::make_unique<Row>();
    r->parts = { k.known.knob };
    r->known = { k.known.knob.at };
    r->widget = new QWidget(scroll->widget());
    r->widget->setObjectName("knob_row");
    auto grid = new QGridLayout(r->widget);
    grid->setContentsMargins(0, 4, 0, 4);
    r->picture = new QLabel(r->widget);
    r->picture->setFixedSize(kThumb.width() * 3 + 8, kThumb.height());
    r->picture->setToolTip(tr("The same instant three times: turned down, as it is, turned up"));
    r->picture->setAccessibleName(tr("Turned down, as it is, turned up"));
    grid->addWidget(r->picture, 0, 0, 3, 1);
    r->name = new QLineEdit(r->widget);
    r->name->setObjectName("name");
    r->name->setToolTip(tr("Your name for it, like \"walking speed\". Kept in the library (knobs.<you>.json), so everyone who shares it sees it."));
    grid->addWidget(r->name, 0, 1, 1, 2);
    r->forget = ui::rowBin(tr("this knob from your list"), r->widget);
    grid->addWidget(r->forget, 0, 3);
    r->words = new QLabel(r->widget);
    r->words->setWordWrap(true);
    ui::setTone(r->words, ui::Tone::Secondary);
    grid->addWidget(r->words, 1, 1, 1, 3);
    r->slider = new QSlider(Qt::Horizontal, r->widget);
    r->slider->setRange(kLeast, kMost);
    r->slider->setPageStep(4);
    r->slider->setTickPosition(QSlider::TicksBelow);
    r->slider->setTickInterval(4);
    grid->addWidget(r->slider, 2, 1);
    r->value = new QLabel(r->widget);
    r->value->setMinimumWidth(fontMetrics().horizontalAdvance("-65536 → -65536 (×-1.75)"));
    grid->addWidget(r->value, 2, 2);
    r->back = new QPushButton(ui::icon("restore"), QString(), r->widget);
    r->back->setObjectName("back");
    r->back->setFlat(true);
    r->back->setAutoDefault(false);
    r->back->setAccessibleName(tr("Back to the game's number"));
    r->back->setToolTip(tr("Back to the game's own number"));
    grid->addWidget(r->back, 2, 3);
    grid->setColumnStretch(1, 1);
    Row *row = r.get();
    connect(r->slider, &QSlider::valueChanged, this, [this, row](int v) { turn(*row, v); });
    connect(r->back, &QPushButton::clicked, this, [this, row] { putBack(*row); });
    connect(r->name, &QLineEdit::editingFinished, this, [this, row] { rename(*row); });
    connect(r->forget, &QPushButton::clicked, this, [this, w = r->widget] { // the bin is in the row it removes
        QTimer::singleShot(0, this, [this, w] {
            for (auto &x : rows)
                if (x->widget == w)
                    return forget(*x);
        });
    });
    // The speeds first, each in the order they were found: nothing moves but what is below.
    auto at = k.known.knob.speed ? std::find_if(rows.begin(), rows.end(), [](auto &x) { return !x->parts[0].speed; }) : rows.end();
    list->insertWidget(int(at - rows.begin()) + 1, r->widget);
    return **rows.insert(at, std::move(r));
}

void KnobsWindow::describe(Row &r, const std::vector<KnobShown> &all)
{
    auto &k = r.parts[0];
    QString others, name;
    bool mine = false, theirs = false;
    QStringList where;
    for (auto &s : all)
    {
        if (std::find(r.known.begin(), r.known.end(), s.known.knob.at) == r.known.end())
            continue;
        mine |= s.known.mine, theirs |= s.known.theirs;
        where << QString::fromStdString(s.known.knob.where);
        if (name.isEmpty())
            name = QString::fromStdString(s.known.knob.name);
        if (others.isEmpty())
            others = QString::fromStdString(s.known.others_name);
        if (!r.has_picture && !s.picture.empty())
            if (auto p = three_of(QString::fromStdString(s.picture.string()), devicePixelRatioF()); !p.isNull())
                r.picture->setPixmap(p), r.has_picture = true;
    }
    r.my_name = name.toStdString();
    if (!r.name->hasFocus() || !r.name->isModified())
        r.name->setText(name);
    QString what = k.speed ? tr("How fast something goes") : tr("Where something is drawn");
    r.name->setPlaceholderText(others.isEmpty() ? what : others);
    QStringList words;
    if (!name.isEmpty() || !others.isEmpty())
        words << what;
    if (!name.isEmpty() && !others.isEmpty())
        words << others;
    words << (r.parts.size() > 1 ? tr("%1 numbers that belong together, at %2").arg(r.parts.size()).arg(where.join(", ")) : tr("At %1").arg(where.value(0)));
    r.words->setTextFormat(Qt::PlainText); // names are anyone's
    r.words->setText(words.join(" · "));
    QString called = !name.isEmpty() ? name : !others.isEmpty() ? others : what;
    r.name->setAccessibleName(tr("Name of the knob at %1").arg(where.value(0)));
    r.slider->setAccessibleName(called + ", " + where.value(0));
    r.slider->setToolTip(tr("Turns it in the running game and your recipe. The marks are the other way round, none at all, the game's own, twice, three and four "
                            "times as much. Starts corrupting if it's off."));
    r.forget->setVisible(mine);
    r.forget->setEnabled(!theirs);
    if (theirs)
        r.forget->setToolTip(tr("Somebody else has it in their list, so it would stay"));
}

void KnobsWindow::rename(Row &r)
{
    auto name = r.name->text().trimmed();
    r.name->setModified(false);
    if (name.toStdString() == r.my_name)
        return;
    r.my_name = name.toStdString();
    if (auto err = source.nameKnob(r.known, r.my_name); !err.empty())
        say(QString::fromStdString(err), int(ui::Tone::Warning));
}

void KnobsWindow::forget(Row &r)
{
    putBack(r); // out of the game too: there would be nothing left to turn it back with
    if (auto err = source.forgetKnob(r.known); !err.empty())
        say(QString::fromStdString(err), int(ui::Tone::Warning));
    refresh();
}

std::optional<int> KnobsWindow::now(const Row &r) const
{
    auto &k = r.parts[0];
    auto b = source.romSoon(k.at, size_t(k.width));
    if (b.size() < size_t(k.width))
        return std::nullopt;
    uint32_t is = uint32_t(b[0] | (k.width == 2 ? b[1] << 8 : 0));
    // Where the slider is counts first: at the ends several places are the same number.
    if (turned(k.value, k.width, r.slider->value()) == is)
        return r.slider->value();
    for (int far = 0; far <= kMost; far++)
        for (int s : { far, -far })
            if (s >= kLeast && turned(k.value, k.width, s) == is)
                return s;
    return std::nullopt;
}

void KnobsWindow::showValue(Row &r)
{
    auto &k = r.parts[0];
    int was = signed_value(k.value, k.width), is = signed_value(turned(k.value, k.width, r.slider->value()), k.width);
    r.back->setEnabled(r.slider->value() != 0 || r.in_recipe);
    if (!now(r))
        r.value->setText(tr("changed by something else"));
    else if (!r.slider->value())
        r.value->setText(tr("%1, the game's own").arg(was));
    else
        r.value->setText(was ? tr("%1 → %2 (×%3)").arg(was).arg(is).arg(double(is) / was, 0, 'g', 3) : tr("0 → %1").arg(is));
}

std::vector<Change> KnobsWindow::changesFor(const Row &r, int steps) const
{
    std::vector<Change> changes;
    for (auto &k : r.parts)
    {
        uint32_t from = k.data ? k.at : k.at - 1;
        auto clean = source.romClean(from, size_t(k.width) + (k.data ? 0 : 1));
        if (clean.size() < size_t(k.width) + (k.data ? 0 : 1))
            continue;
        auto c = turned_change(k, steps, clean);
        if (steps)
            c.note = !r.my_name.empty() ? r.my_name : k.speed ? "speed" : "place";
        changes.push_back(std::move(c));
    }
    return changes;
}

void KnobsWindow::turn(Row &r, int steps)
{
    message->hide();
    if (auto err = source.turnTo(changesFor(r, steps)); !err.empty())
        say(tr("It can't be turned: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    r.in_recipe = steps != 0;
    showValue(r);
    back_button->setEnabled(std::any_of(rows.begin(), rows.end(), [](auto &x) { return x->slider->value() != 0; }));
}

void KnobsWindow::putBack(Row &r)
{
    QSignalBlocker quiet(r.slider);
    r.surprised.reset();
    r.slider->setValue(0);
    turn(r, 0);
}

void KnobsWindow::surprise()
{
    message->hide();
    std::vector<std::pair<Row *, int>> to;
    std::vector<Row *> free;
    std::vector<bool> speeds;
    for (auto &r : rows)
    {
        auto at = now(*r);
        bool ours = r->surprised && at == r->surprised;
        r->surprised.reset();
        if (!at || (*at && !ours)) // somebody's: yours, or another change's
            continue;
        if (ours)
            to.push_back({ r.get(), 0 });
        free.push_back(r.get());
        speeds.push_back(r->parts[0].speed);
    }
    size_t turned = 0;
    for (auto &t : surprise_turns(speeds, kSurprise, dice))
    {
        std::erase_if(to, [&](auto &x) { return x.first == free[t.which]; });
        to.push_back({ free[t.which], t.steps });
    }
    std::vector<Change> all;
    for (auto &[r, steps] : to)
        for (auto &c : changesFor(*r, steps))
            all.push_back(std::move(c));
    std::string why = all.empty() ? "" : source.turnTo(all); // in one frame
    bool one_by_one = !why.empty();                          // another change is in the way of one of them: the others then
    QStringList names;
    for (auto &[r, steps] : to)
    {
        if (one_by_one)
            if (auto err = source.turnTo(changesFor(*r, steps)); !err.empty())
            {
                why = err;
                continue;
            }
        QSignalBlocker quiet(r->slider);
        r->slider->setValue(steps);
        if (!steps)
            continue;
        turned++;
        r->surprised = steps;
        if (!r->my_name.empty())
            names << QString::fromStdString(r->my_name);
    }
    refresh();
    if (!turned)
        say(why.empty() ? tr("Every knob here is turned by you already.") : tr("None could be turned: %1.").arg(QString::fromStdString(why)), int(ui::Tone::Warning));
    else
        say((names.isEmpty() ? tr("%n turned.", nullptr, int(turned)) : tr("%n turned, with %1.", nullptr, int(turned)).arg(names.join(", "))) + ' ' +
                tr("Press again for others, or All Back."),
            int(ui::Tone::Ok));
}

void KnobsWindow::allBack()
{
    for (auto &r : rows)
        if (r->slider->value() || r->in_recipe)
            putBack(*r);
}

void KnobsWindow::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}
