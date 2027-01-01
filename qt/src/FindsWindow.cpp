#include "FindsWindow.hpp"
#include "EffectView.hpp"
#include "UiKit.hpp"
#include "corrupt/cpu_chip.h"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
constexpr QSize kPicture{ 144, 126 };

// The part of the picture that differs, with some room around and never a few pixels blown up.
QPixmap around(const FunctionEffect &e, double dpr)
{
    QPixmap out(kPicture * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::black);
    auto &p = e.with;
    if (p.empty())
        return out;
    auto box = differing_box(e.with, e.without);
    double shape = double(kPicture.width()) / kPicture.height();
    double w = std::max<double>(box.right - box.left + 24, 80), h = std::max<double>(box.bottom - box.top + 24, 70);
    w = std::max(w, h * shape), h = std::max(h, w / shape);
    if (box.empty() || w > p.w || h > p.h)
        w = p.w, h = p.h;
    QRectF cut(std::clamp((box.left + box.right) / 2.0 - w / 2, 0.0, p.w - w), std::clamp((box.top + box.bottom) / 2.0 - h / 2, 0.0, p.h - h), w, h);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(QRectF(QPointF(0, 0), QSizeF(kPicture)), QImage(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888), cut);
    return out;
}
} // namespace

FindsWindow::FindsWindow(FindsSource about, QWidget *parent) : QDialog(parent), source(std::move(about))
{
    setObjectName(source.name);
    setWindowTitle(source.title);
    resize(850, 720);
    auto layout = new QVBoxLayout(this);
    heading = ui::heading(source.title, this);
    heading->setObjectName("finds_heading");
    heading->setTextFormat(Qt::PlainText); // a moment's name is anyone's
    heading->setWordWrap(true);
    layout->addWidget(heading);
    auto intro = new QLabel(source.intro, this);
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);
    news = new ui::StatusLine(this);
    news->setObjectName("news");
    layout->addWidget(news);

    pictures = new QListWidget(this);
    pictures->setObjectName("finds");
    pictures->setAccessibleName(tr("What was found"));
    pictures->setToolTip(source.tip);
    pictures->setViewMode(QListView::IconMode);
    pictures->setIconSize(kPicture);
    pictures->setGridSize(QSize(kPicture.width() + 12, kPicture.height() + pictures->fontMetrics().height() + 14));
    pictures->setResizeMode(QListView::Adjust);
    pictures->setMovement(QListView::Static);
    pictures->setUniformItemSizes(true);
    pictures->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    layout->addWidget(pictures, 1);
    view = new EffectView("finds_view", tr("With it"), tr("The same moment with the one you picked"), this);
    view->putTextBeside();
    layout->addWidget(view);
    message = new ui::StatusLine(this);
    message->setObjectName("message");
    message->hide();
    layout->addWidget(message);

    if (source.turn)
    {
        turn_row = new QWidget(this);
        auto row = new QHBoxLayout(turn_row);
        row->setContentsMargins(0, 0, 0, 0);
        auto name = new QLabel(source.turn_name, turn_row);
        row->addWidget(name);
        turn_slider = new QSlider(Qt::Horizontal, turn_row);
        turn_slider->setObjectName("turn");
        turn_slider->setAccessibleName(source.turn_name);
        turn_slider->setToolTip(source.turn_tip);
        turn_slider->setRange(-64, 64);
        turn_slider->setPageStep(8);
        name->setBuddy(turn_slider);
        row->addWidget(turn_slider, 1);
        turn_now = new QLabel(turn_row);
        turn_now->setObjectName("turn_now");
        turn_now->setMinimumWidth(turn_now->fontMetrics().horizontalAdvance(source.turn_text(-64) + "00"));
        row->addWidget(turn_now);
        layout->addWidget(turn_row);
        connect(turn_slider, &QSlider::valueChanged, this, [this](int off) {
            if (auto err = source.turn(off, !turn_slider->isSliderDown()); !err.empty())
                say(tr("It can't be done: %1.").arg(QString::fromStdString(err)), false);
            turn_now->setText(source.turn_text(off));
        });
        connect(turn_slider, &QSlider::sliderReleased, this, [this] { source.turn(turn_slider->value(), true); });
    }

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
    once_button = button("bolt", source.once.isEmpty() ? tr("Do It Once") : source.once, "once", source.once_tip, [this] { become(false); });
    keep_button = button("lock", tr("Keep It So"), "keep", source.keep_tip.isEmpty() ? source.once_tip : source.keep_tip, [this] { become(true); });
    keep_button->setVisible(!source.keep_tip.isEmpty());
    undo_button = button("arrow-back-up", tr("Undo Last"), "undo", source.undo_tip, &FindsWindow::undo);
    more_button = button("eye", tr("Show More"), "more", tr("Go on looking for pictures unlike these, from where you are in the game now. While it looks: stop."), &FindsWindow::more);
    buttons->addStretch(1);
    auto close_button = new QPushButton(tr("Close"), this);
    close_button->setAutoDefault(false);
    close_button->setToolTip(tr("Close the window. What you did stays."));
    connect(close_button, &QPushButton::clicked, this, &QDialog::close);
    buttons->addWidget(close_button);
    layout->addLayout(buttons);

    timer = new QTimer(this);
    timer->setInterval(200);
    connect(timer, &QTimer::timeout, this, &FindsWindow::refresh);
    connect(pictures, &QListWidget::itemSelectionChanged, this, &FindsWindow::selectionChanged);
    connect(pictures, &QListWidget::itemDoubleClicked, this, [this] { become(false); });
    selectionChanged();
    refresh();
}

void FindsWindow::look(const QString &words)
{
    message->hide();
    heading->setText(words);
    if (auto err = source.look(false); !err.empty())
        say(QString::fromStdString(err), false);
    refresh();
}

void FindsWindow::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    refresh();
    timer->start();
}

void FindsWindow::hideEvent(QHideEvent *event)
{
    timer->stop();
    source.stop();
    if (onPlay)
        onPlay(false);
    QDialog::hideEvent(event);
}

void FindsWindow::more()
{
    message->hide();
    if (state.looking)
        source.stop();
    else if (auto err = source.look(true); !err.empty())
        say(QString::fromStdString(err), false);
    refresh();
}

void FindsWindow::refresh()
{
    if (isVisible() && onPlay)
        onPlay(true);
    state = source.state();
    if (gallery != state.gallery)
    {
        gallery = state.gallery;
        pictures->clear();
    }
    for (size_t i = size_t(pictures->count()); i < state.found.size(); i++)
    {
        auto &p = *state.found[i];
        auto item = new QListWidgetItem(QIcon(around(*p.effect, devicePixelRatioF())), QString::fromStdString(p.caption), pictures);
        item->setToolTip(QString::fromStdString(p.words) + ".\n" + effect_long(*p.effect));
        item->setData(Qt::AccessibleTextRole, QString::fromStdString(p.words) + ", " + effect_short(*p.effect));
    }
    int found = pictures->count();
    if (state.looking)
        news->setMessage(tr("%1 tried, %2 different pictures. The game plays on.").arg(state.tried).arg(found));
    else if (!state.news.empty())
        news->setMessage(QString::fromStdString(state.news), ui::Tone::Warning);
    else
        news->setMessage(tr("%1 different pictures. The rest did nothing, looked like one of these, or broke the game.").arg(found), found ? ui::Tone::Ok : ui::Tone::Normal);
    undo_button->setEnabled(state.in > 0);
    if (turn_row)
    {
        turn_row->setEnabled(state.off.has_value());
        if (!turn_slider->isSliderDown())
        {
            QSignalBlocker quiet(turn_slider);
            turn_slider->setValue(state.off.value_or(0));
        }
        turn_now->setText(state.off ? source.turn_text(turn_slider->value()) : QString());
    }
    more_button->setText(state.looking ? tr("Stop") : tr("Show More"));
    more_button->setIcon(ui::icon(state.looking ? "player-stop" : "eye"));
    selectionChanged();
}

int FindsWindow::selected() const
{
    auto item = pictures->currentItem();
    return item && item->isSelected() ? pictures->row(item) : -1;
}

void FindsWindow::selectionChanged()
{
    int i = selected();
    bool there = i >= 0 && size_t(i) < state.found.size();
    once_button->setEnabled(there);
    keep_button->setEnabled(there);
    if (!there)
        return view->setEffect(nullptr);
    auto &p = *state.found[size_t(i)];
    view->setEffect(p.effect, "<b>" + QString::fromStdString(p.words).toHtmlEscaped() + ".</b> ");
}

void FindsWindow::become(bool keep)
{
    int i = selected();
    if (i < 0 || size_t(i) >= state.found.size() || source.state().gallery != gallery)
        return refresh();
    auto words = QString::fromStdString(state.found[size_t(i)]->words);
    if (auto err = source.pick(size_t(i), keep); !err.empty())
        return say(tr("It can't be done: %1.").arg(QString::fromStdString(err)), false);
    say(keep ? tr("%1, and a rule in the recipe keeps it so.").arg(words) : tr("%1.").arg(words), true);
    refresh();
}

void FindsWindow::undo()
{
    if (auto err = source.undo(); !err.empty())
        say(tr("Not undone: %1.").arg(QString::fromStdString(err)), false);
    else
        say(tr("The last one is out again."), true);
    refresh();
}

void FindsWindow::say(const QString &text, bool good)
{
    message->setMessage(text, good ? ui::Tone::Ok : ui::Tone::Warning);
    message->show();
}

// Both windows on what the processor gets wrong differ in what they try and say.
static FindsWindow *cpuWindow(CorruptionControl &control, QWidget *parent, Lens lens, FindsSource about)
{
    auto tr = [](const char *text) { return QCoreApplication::translate("FindsWindow", text); };
    about.look = [&control, lens](bool more) { return control.findLooks(lens, more); };
    about.stop = [&control, lens] { control.stopLooks(lens); };
    about.state = [&control, lens] { return control.looks(lens); };
    about.pick = [&control, lens](size_t i, bool) { return control.lookLike(lens, i); };
    about.undo = [&control, lens] { return control.lookBack(lens); };
    about.once = tr("Use This One");
    return new FindsWindow(std::move(about), parent);
}

FindsWindow *wornWindow(CorruptionControl &control, QWidget *parent)
{
    auto tr = [](const char *text) { return QCoreApplication::translate("FindsWindow", text); };
    FindsSource about;
    about.name = "worn_window";
    about.title = tr("Worn CPU");
    about.intro = tr("The game's own code runs, and not a byte of it is changed. But in some places the processor adds or compares wrong, by one or a few, always "
                     "in the same ones. Each picture is the next four seconds with other places wrong. What gets wrong is under each.");
    about.tip = tr("The part of the screen that changed. Double-click one to play on with that processor.");
    about.once_tip = tr("The game goes on with this processor, and the recipe keeps it: the settings are under cpu on the Memory page. It may crash later. "
                        "Then the guard takes it back, and other places go wrong instead.");
    about.undo_tip = tr("Back to the processor there was before the last one. What came of it in the game stays.");
    return cpuWindow(control, parent, Lens::Worn, std::move(about));
}

FindsWindow *oneSumWindow(CorruptionControl &control, QWidget *parent)
{
    auto tr = [](const char *text) { return QCoreApplication::translate("FindsWindow", text); };
    FindsSource about;
    about.name = "one_sum_window";
    about.title = tr("One Sum at a Time");
    about.intro = tr("Every place where the game adds, compares or counts in the next four seconds, wrong by one or by eight, one place at a time. All the rest is "
                     "right. Pick as many as you like: each goes on top of those before, up to eight.");
    about.tip = tr("The part of the screen that changed. Double-click one to play on with that sum wrong.");
    about.once_tip = tr("That sum is wrong from now on, beside those you picked before, and the recipe keeps it: under cpu on the Memory page. If the game crashes, "
                        "the guard goes back and takes the last one out.");
    about.undo_tip = tr("The last one is right again. What came of it in the game stays.");
    about.turn = [&control](int off, bool done) { return control.turnSum(off, done); };
    about.turn_name = tr("How far off:");
    about.turn_tip = tr("Turn the last sum you picked while the game plays: further off, right in the middle, or off the other way. The recipe keeps where you leave it.");
    about.turn_text = [](int off) { return QString::fromStdString(cpu_value_text(cpu::SumsOff, off)); };
    return cpuWindow(control, parent, Lens::OneSum, std::move(about));
}
