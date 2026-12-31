#include "KnobsWindow.hpp"
#include "UiKit.hpp"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

using namespace corrupt;

namespace
{
constexpr int kLeast = -8, kMost = 12; // quarters: the other way round, to four times as much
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

KnobsWindow::KnobsWindow(FunctionSource &source, QWidget *parent) : QDialog(parent), source(source)
{
    setObjectName("knobs_window");
    setWindowTitle(tr("Knobs"));
    resize(760, 640);
    runner = new KnobRunner(this);
    auto layout = new QVBoxLayout(this);
    layout->addWidget(ui::heading(tr("The game's own knobs"), this));
    auto intro = new QLabel(tr("Among the game's numbers are its speeds, its gravity and where things go. The app plays your last eight seconds again, "
                               "unseen, with one number turned up and down at a time: where things go a little further one way and a little less the "
                               "other, it's a knob. Walk, jump and shoot first, then press Find Knobs."),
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
    back_button = button("arrow-back-up", tr("All Back"), "all_back", tr("Every knob here to where the game had it, out of the game and the recipe"), &KnobsWindow::allBack);
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you turned stays turned, and the knobs are here when you come back."));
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
    {
        shown_search = runner->search();
        for (auto &r : rows)
            r->widget->deleteLater();
        rows.clear();
        taken = 0;
    }
    while (taken < runner->found().size())
        take(runner->found()[taken++]);
    int speeds = 0, others = 0;
    bool any_turned = false;
    for (auto &r : rows)
    {
        bool speed = r->parts[0].speed;
        speed ? speeds++ : others++;
        r->widget->setVisible(speed || places->isChecked());
        if (!r->slider->isSliderDown())
        {
            QSignalBlocker quiet(r->slider);
            if (auto at = now(*r))
                r->slider->setValue(*at);
            showValue(*r);
        }
        any_turned |= r->slider->value() != 0;
    }
    places->setText(tr("Also show the %1 that only say where a piece is drawn").arg(others));
    places->setVisible(others > 0);
    back_button->setEnabled(any_turned);
    find_button->setText(runner->running() ? tr("Stop") : rows.empty() ? tr("Find Knobs") : tr("Find Again"));
    find_button->setIcon(ui::icon(runner->running() ? "player-stop" : "search"));
    if (runner->running())
        news->setMessage(runner->of() ? tr("%1 of %2 numbers tried, %3 knobs. Keep playing.").arg(runner->tried()).arg(runner->of()).arg(speeds + others)
                                      : tr("Playing your last seconds again to see which numbers the game used. Keep playing."));
    else if (!runner->error().isEmpty())
        news->setMessage(tr("It stopped: %1").arg(runner->error()), ui::Tone::Warning);
    else if (runner->of())
        news->setMessage(tr("%1 numbers tried: %2 speeds, %3 places.").arg(runner->tried()).arg(speeds).arg(others), speeds ? ui::Tone::Ok : ui::Tone::Normal);
    else
        news->setMessage({});
    none->setVisible(speeds == 0 && (others == 0 || !places->isChecked()));
    none->setText(runner->running() ? tr("The first ones take some seconds.")
                  : !runner->of()   ? tr("Nothing found yet. Do something in the game where a lot moves, then press Find Knobs.")
                                    : tr("No speeds in those seconds. It finds what moved: walk both ways, jump, shoot, then press Find Again."));
}

void KnobsWindow::take(const KnobRunner::Found &f)
{
    for (auto &r : rows)
        if (std::any_of(r->parts.begin(), r->parts.end(), [&](const Knob &k) { return k.at == f.knob.at; }))
            return;
        else if (std::any_of(r->parts.begin(), r->parts.end(), [&](const Knob &k) { return turn_together(k, f.knob); }))
        {
            r->parts.push_back(f.knob);
            fill_in(r->parts, [this](uint32_t at, int width) {
                auto b = source.romClean(at, size_t(width));
                return b.size() < size_t(width) ? 0u : uint32_t(b[0] | (width == 2 ? b[1] << 8 : 0));
            });
            int s = r->slider->value();
            describe(*r);
            if (s) // turned already: the new ones too
                turn(*r, s);
            return;
        }
    addRow(f);
}

void KnobsWindow::addRow(const KnobRunner::Found &f)
{
    auto r = std::make_unique<Row>();
    r->parts = { f.knob };
    r->widget = new QWidget(scroll->widget());
    r->widget->setObjectName("knob_row");
    auto grid = new QGridLayout(r->widget);
    grid->setContentsMargins(0, 4, 0, 4);
    r->picture = new QLabel(r->widget);
    r->picture->setFixedSize(kThumb.width() * 3 + 8, kThumb.height());
    r->picture->setToolTip(tr("The same instant three times: turned down, as it is, turned up"));
    if (auto p = three_of(f.picture, devicePixelRatioF()); !p.isNull())
        r->picture->setPixmap(p);
    r->picture->setAccessibleName(tr("Turned down, as it is, turned up"));
    grid->addWidget(r->picture, 0, 0, 2, 1);
    r->words = new QLabel(r->widget);
    r->words->setWordWrap(true);
    grid->addWidget(r->words, 0, 1, 1, 3);
    r->slider = new QSlider(Qt::Horizontal, r->widget);
    r->slider->setRange(kLeast, kMost);
    r->slider->setPageStep(4);
    r->slider->setTickPosition(QSlider::TicksBelow);
    r->slider->setTickInterval(4);
    grid->addWidget(r->slider, 1, 1);
    r->value = new QLabel(r->widget);
    r->value->setMinimumWidth(fontMetrics().horizontalAdvance("-65536 → -65536 (×-1.75)"));
    grid->addWidget(r->value, 1, 2);
    r->back = new QPushButton(ui::icon("restore"), QString(), r->widget);
    r->back->setFlat(true);
    r->back->setAutoDefault(false);
    r->back->setAccessibleName(tr("Back to the game's number"));
    r->back->setToolTip(tr("Back to the game's own number"));
    grid->addWidget(r->back, 1, 3);
    grid->setColumnStretch(1, 1);
    list->insertWidget(int(rows.size()) + 1, r->widget);
    Row *row = r.get();
    connect(r->slider, &QSlider::valueChanged, this, [this, row](int v) { turn(*row, v); });
    connect(r->back, &QPushButton::clicked, this, [row] { row->slider->setValue(0); });
    describe(*row);
    rows.push_back(std::move(r));
}

void KnobsWindow::describe(Row &r)
{
    auto &k = r.parts[0];
    QStringList where;
    for (auto &p : r.parts)
        if (!p.where.empty())
            where << QString::fromStdString(p.where);
    QString what = k.speed ? tr("How fast something goes") : tr("Where something is drawn");
    QString more = r.parts.size() > 1 ? tr("%1 numbers that belong together, at %2").arg(r.parts.size()).arg(where.join(", ")) : tr("At %1").arg(where[0]);
    r.words->setText("<b>" + what.toHtmlEscaped() + "</b><br>" + more.toHtmlEscaped());
    r.slider->setAccessibleName(what + ", " + where[0]);
    r.slider->setToolTip(tr("Turns it in the running game and your recipe. The middle marks are none at all, the game's own, twice and three times as much; "
                            "all the way left it goes the other way round. Starts corrupting if it's off."));
}

std::optional<int> KnobsWindow::now(const Row &r) const
{
    auto &k = r.parts[0];
    auto b = source.romNow(k.at, size_t(k.width));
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
    r.back->setEnabled(r.slider->value() != 0);
    if (!now(r))
        r.value->setText(tr("changed by something else"));
    else if (!r.slider->value())
        r.value->setText(tr("%1, the game's own").arg(was));
    else
        r.value->setText(was ? tr("%1 → %2 (×%3)").arg(was).arg(is).arg(double(is) / was, 0, 'g', 3) : tr("0 → %1").arg(is));
}

void KnobsWindow::turn(Row &r, int steps)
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
            c.note = k.speed ? "speed" : "place";
        changes.push_back(std::move(c));
    }
    message->hide();
    if (auto err = source.turnTo(changes); !err.empty())
        say(tr("It can't be turned: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    showValue(r);
    back_button->setEnabled(std::any_of(rows.begin(), rows.end(), [](auto &x) { return x->slider->value() != 0; }));
}

void KnobsWindow::allBack()
{
    for (auto &r : rows)
        r->slider->setValue(0);
}

void KnobsWindow::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}
