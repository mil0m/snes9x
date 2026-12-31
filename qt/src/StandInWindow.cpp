#include "StandInWindow.hpp"
#include "EffectView.hpp"
#include "UiKit.hpp"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

using namespace corrupt;

namespace
{
constexpr QSize kPicture{ 160, 140 };

QString hex(uint32_t v, int digits) { return QString("%1").arg(v, digits, 16, QChar('0')).toUpper(); }

QString label_of(const FunctionRow &r)
{
    if (!r.label.empty())
        return QString::fromStdString(r.label);
    return r.address ? "$" + hex(*r.address >> 16, 2) + ":" + hex(*r.address & 0xFFFF, 4) : "0x" + hex(r.f.entry, 6);
}

QPixmap whole_picture(const Picture &p, double dpr)
{
    QPixmap out(kPicture * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::black);
    if (p.empty())
        return out;
    QImage image(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRect(QPoint(0, 0), kPicture), image);
    return out;
}

bool same_effect(const FunctionEffect &a, const FunctionEffect &b)
{
    return a.kind == b.kind && a.apart == b.apart && a.from == b.from;
}
} // namespace

StandInWindow::StandInWindow(FunctionSource &source, const FunctionRow &row, QWidget *parent) : QDialog(parent), source(source), function(row)
{
    setObjectName("stand_in_window");
    setWindowTitle(tr("Instead of %1").arg(label_of(row)));
    resize(760, 700);
    auto layout = new QVBoxLayout(this);
    layout->addWidget(ui::heading(tr("What if another one ran instead of %1?").arg(label_of(row)), this));
    auto intro = new QLabel(tr("Each time the game calls this function, another of its functions runs. The app tries some of them unseen, "
                               "while you play on, and shows what comes of those that do something of their own. Pick a picture and put it in."),
                            this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    pictures = new QListWidget(this);
    pictures->setObjectName("pictures");
    pictures->setAccessibleName(tr("What comes of each function"));
    pictures->setToolTip(tr("The game a moment ahead with another function in this one's place, where it was furthest from the game as it is. "
                            "Double-click one to put it in."));
    pictures->setViewMode(QListView::IconMode);
    pictures->setIconSize(kPicture);
    pictures->setGridSize(QSize(kPicture.width() + 14, kPicture.height() + pictures->fontMetrics().height() * 2 + 14));
    pictures->setResizeMode(QListView::Adjust);
    pictures->setMovement(QListView::Static);
    pictures->setUniformItemSizes(true);
    pictures->setWordWrap(true);
    layout->addWidget(pictures, 1);
    view = new EffectView("stand_in_view", tr("With the other one"), tr("The same moment with the picked function in this one's place"), this);
    view->putTextBeside();
    layout->addWidget(view);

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
    use_button = button("bolt", tr("Put It In"), "use", tr("From the next frame the picked function runs in this one's place. Another one takes its place whole."),
                        &StandInWindow::use);
    back_button = button("restore", tr("Put Back"), "back", tr("The game's own function runs again, and what you kept for it here goes out of the recipe"), &StandInWindow::putBack);
    keep_button = button("bookmark", tr("Keep in Recipe"), "keep",
                         tr("Keep the picked one in the recipe. It's in from the start of each run, or with a button: in and out as you press it."),
                         &StandInWindow::keep);
    hotkey = new QComboBox(this);
    hotkey->setObjectName("hotkey");
    hotkey->setAccessibleName(tr("Button"));
    hotkey->setToolTip(tr("Which of the panel's buttons, and which key, puts it in and takes it out once it's kept"));
    QStringList tips{ tr("It's in from the start of each run") };
    hotkey->addItem(tr("No button"));
    for (int i = 1; i <= 9; i++)
    {
        hotkey->addItem(tr("Button %1").arg(i));
        tips << tr("Out until you press button %1, and out again at the next press").arg(i);
    }
    ui::itemTips(hotkey, tips);
    buttons->addWidget(hotkey);
    more_button = button("refresh", tr("Try Others"), "more", tr("Try another set of the game's functions, from where you are in the game now"), &StandInWindow::start);
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you put in stays in."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(close_button);
    layout->addLayout(buttons);

    timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, &StandInWindow::refresh);
    connect(pictures, &QListWidget::itemSelectionChanged, this, &StandInWindow::selectionChanged);
    connect(pictures, &QListWidget::itemDoubleClicked, this, &StandInWindow::use);
    selectionChanged();
}

QString StandInWindow::nameOf(uint32_t entry) const
{
    for (auto &r : source.functions())
        if (r.f.entry == entry)
            return label_of(r);
    return "0x" + hex(entry, 6);
}

void StandInWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    if (asked.empty())
        start();
    timer->start();
}

void StandInWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    if (std::exchange(looking, false) && source.triedEach().ask == ask)
        source.stopTrying();
    QDialog::hideEvent(event);
}

void StandInWindow::start()
{
    message->hide();
    if (function.stand_in)
        return say(tr("Put the game's own back first: what's tried would be measured against the one that runs now."), int(ui::Tone::Warning));
    std::string why;
    auto next = source.standIns(function.f.entry, ++seed, kAtOnce, why);
    if (next.empty())
        return news->setMessage(tr("None can: %1.").arg(QString::fromStdString(why)), ui::Tone::Warning);
    std::vector<FunctionToTry> patches{ { function.f.entry, { return_byte(function.f.type) } } }; // off, to tell them from
    for (auto &s : next)
        patches.push_back({ s.change.at, s.change.value });
    if (auto err = source.tryEach(std::move(patches)); !err.empty())
        return news->setMessage(tr("They can't be tried: %1.").arg(QString::fromStdString(err)), ui::Tone::Warning);
    asked = std::move(next);
    ask = source.triedEach().ask;
    state = {};
    taken = 0, same = broke = 0;
    looking = true;
    pictures->clear();
    refresh();
}

// One more answer: a picture, or one of the counts.
void StandInWindow::take(size_t i)
{
    if (i == 0)
        return; // off
    auto &e = *state.found[i];
    auto &off = *state.found[0];
    if (e.kind == FunctionEffect::Freezes || e.kind == FunctionEffect::Crashes || e.lands)
    {
        broke++;
        return;
    }
    bool seen = false;
    for (int row = 0; row < pictures->count(); row++)
        seen |= same_effect(*state.found[pictures->item(row)->data(Qt::UserRole).toUInt() + 1], e);
    if (!another_way(e, off) || seen)
    {
        same++;
        return;
    }
    auto item = new QListWidgetItem(QIcon(whole_picture(e.with, devicePixelRatioF())), nameOf(asked[i - 1].other) + "\n" + effect_short(e), pictures);
    item->setData(Qt::UserRole, uint32_t(i - 1));
    item->setToolTip(tr("%1 in this one's place. %2").arg(nameOf(asked[i - 1].other), effect_long(e)));
}

void StandInWindow::refresh()
{
    bool here = false;
    for (auto &r : source.functions())
        if (r.f.entry == function.f.entry)
            function = r, here = true;
    if (!here) // another game
    {
        close();
        return;
    }
    if (looking)
    {
        auto now = source.triedEach();
        if (now.ask != ask)
        {
            looking = false;
            news->setMessage(tr("Stopped: another window is trying something now."), ui::Tone::Warning);
        }
        else
        {
            state = std::move(now);
            for (; taken < state.found.size() && taken <= asked.size(); taken++)
                take(taken);
            looking = state.looking;
            int found = pictures->count();
            if (looking)
                news->setMessage(tr("Trying %1 of %2. %3").arg(std::max<size_t>(taken, 1)).arg(asked.size())
                                     .arg(found ? tr("%1 found so far.").arg(found) : source.paused() ? tr("The game is paused, and it goes on anyway.") : tr("Keep playing.")));
            else if (taken < 2)
                news->setMessage(state.news.empty() ? tr("The game goes wrong by itself in the next seconds, so nothing can be told. Try again in another place.")
                                                    : QString::fromStdString(state.news),
                                 ui::Tone::Warning);
            else
                news->setMessage(tr("%1 of %2 do something of their own. %3 did the same as this one being off, or as another. %4 broke the game.")
                                     .arg(found).arg(asked.size()).arg(same).arg(broke),
                                 found ? ui::Tone::Ok : ui::Tone::Normal);
        }
    }
    more_button->setEnabled(!looking);
    back_button->setEnabled(function.stand_in.has_value());
    for (int row = 0; row < pictures->count(); row++)
    {
        auto item = pictures->item(row);
        auto &s = asked[item->data(Qt::UserRole).toUInt()];
        QString text = (function.stand_in == s.other ? tr("%1, in now") : QString("%1")).arg(nameOf(s.other)) + "\n" +
                       effect_short(*state.found[item->data(Qt::UserRole).toUInt() + 1]);
        if (item->text() != text)
            item->setText(text);
    }
}

int StandInWindow::selected() const
{
    auto item = pictures->currentItem();
    return item && item->isSelected() ? int(item->data(Qt::UserRole).toUInt()) : -1;
}

void StandInWindow::selectionChanged()
{
    int i = selected();
    use_button->setEnabled(i >= 0);
    keep_button->setEnabled(i >= 0);
    hotkey->setEnabled(i >= 0);
    view->setEffect(i < 0 ? nullptr : state.found[size_t(i) + 1],
                    i < 0 ? QString() : tr("<b>%1</b> in its place. ").arg(nameOf(asked[size_t(i)].other).toHtmlEscaped()));
}

void StandInWindow::use()
{
    int i = selected();
    if (i < 0)
        return;
    if (auto err = source.applyChange(asked[size_t(i)].change, true); !err.empty())
        return say(err == "corruption is off" ? tr("Corruption is off: press Corrupt first, then put it in.") : tr("It can't be put in: %1.").arg(QString::fromStdString(err)),
                   int(ui::Tone::Warning));
    say(tr("%1 runs in its place from the next frame. Put Back undoes it.").arg(nameOf(asked[size_t(i)].other)), int(ui::Tone::Ok));
    refresh();
}

void StandInWindow::putBack()
{
    size_t n = function.f.type == CallType::Long ? 4 : 3;
    Change c;
    c.function = c.at = function.f.entry;
    c.kind = ChangeKind::StandIn;
    c.value = source.romNow(c.at, n);
    c.was = source.romClean(c.at, n);
    if (c.value == c.was)
        return;
    if (auto err = source.applyChange(c, false); !err.empty())
        return say(err == "corruption is off" ? tr("Corruption is off: press Corrupt first, then put it back.") : tr("It can't be put back: %1.").arg(QString::fromStdString(err)),
                   int(ui::Tone::Warning));
    if (std::any_of(function.changes.begin(), function.changes.end(), [](const Change &k) { return k.kind == ChangeKind::StandIn; }))
        source.forgetChange(c.at);
    say(tr("The game's own function is back at the next frame."), int(ui::Tone::Ok));
    refresh();
}

void StandInWindow::keep()
{
    int i = selected();
    if (i < 0)
        return;
    auto c = asked[size_t(i)].change;
    c.note = tr("%1 instead of %2").arg(nameOf(asked[size_t(i)].other), label_of(function)).toStdString();
    c.hotkey = hotkey->currentIndex();
    c.start_on = !c.hotkey;
    if (auto err = source.keepChange(c); !err.empty())
        return say(tr("It can't be kept: %1.").arg(QString::fromStdString(err)), int(ui::Tone::Warning));
    say(c.hotkey ? tr("Kept in the recipe on button %1. Save the recipe to keep it.").arg(c.hotkey) : tr("Kept in the recipe. Save the recipe to keep it."), int(ui::Tone::Ok));
    refresh(); // Put Back takes it out again
}

void StandInWindow::say(const QString &text, int tone)
{
    message->setMessage(text, ui::Tone(tone));
    message->show();
}
