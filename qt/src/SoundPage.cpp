#include "SoundPage.hpp"

#include "UiKit.hpp"
#include "corrupt/rule_text.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyleOptionSlider>
#include <QStylePainter>
#include <QAbstractItemView>
#include <QHeaderView>
#include <QLocale>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

using namespace corrupt;

// How loud a voice is: a bar that rises at once and falls slowly.
class VoiceMeter : public QWidget
{
  public:
    explicit VoiceMeter(QWidget *parent) : QWidget(parent)
    {
        setFixedSize(64, 10);
        setAttribute(Qt::WA_AlwaysShowToolTips);
    }
    void setLevel(int now)
    {
        int next = std::max(now, level - 12);
        if (next != level)
        {
            level = next;
            update();
        }
    }
    int shown() const { return level; }

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        QColor groove = palette().color(QPalette::WindowText);
        groove.setAlphaF(0.15f);
        p.setBrush(groove);
        p.drawRoundedRect(rect(), 3, 3);
        if (level > 0)
        {
            // In the active window's colour always: while someone plays, this window isn't it.
            p.setBrush(palette().color(QPalette::Active, QPalette::Highlight));
            p.drawRoundedRect(QRectF(0, 0, std::max(6.0, width() * level / 100.0), height()), 3, 3);
        }
    }

  private:
    int level = 0;
};

namespace
{

// A slider whose middle is "as the game set it": filled from there to where it stands, not
// from the left, which would look like half of something.
class MiddleSlider : public QSlider
{
  public:
    explicit MiddleSlider(QWidget *parent) : QSlider(Qt::Horizontal, parent) {}

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QStylePainter p(this);
        QStyleOptionSlider o;
        initStyleOption(&o);
        int at = o.sliderPosition;
        QRect handle = style()->subControlRect(QStyle::CC_Slider, &o, QStyle::SC_SliderHandle, this);
        QRect groove = style()->subControlRect(QStyle::CC_Slider, &o, QStyle::SC_SliderGroove, this);
        o.sliderPosition = 0;
        int middle = style()->subControlRect(QStyle::CC_Slider, &o, QStyle::SC_SliderHandle, this).center().x();
        o.sliderPosition = o.minimum; // no fill of the style's own, nor the dot it leaves at the end
        o.palette.setColor(QPalette::Highlight, palette().color(QPalette::Button));
        o.subControls = QStyle::SC_SliderGroove;
        p.drawComplexControl(QStyle::CC_Slider, o);
        QColor line = palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText);
        line.setAlphaF(0.45f);
        p.fillRect(QRect(middle, handle.top() + 1, 1, handle.height() - 2), line);
        if (at != 0 && isEnabled())
        {
            int y = groove.center().y(), from = std::min(middle, handle.center().x()), to = std::max(middle, handle.center().x());
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(palette().color(QPalette::Highlight));
            p.drawRoundedRect(QRectF(from, y - 1.5, to - from, 4), 2, 2);
        }
        o.sliderPosition = at;
        o.palette = palette();
        o.subControls = QStyle::SC_SliderHandle;
        p.drawComplexControl(QStyle::CC_Slider, o);
    }
};

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

const ChipSetting &setting(uint32_t offset)
{
    return sound_settings()[offset];
}

QString words(uint32_t offset, int value)
{
    return qs(sound_value_text(offset, value));
}

bool a_bit_a_voice(uint32_t offset)
{
    return offset == sound::AsNoise || offset == sound::BentByNeighbour || offset == sound::NeverLetGo ||
           offset == sound::EchoVoices || offset == sound::Silenced;
}

bool a_choice(uint32_t offset)
{
    return offset == sound::Sides || offset == sound::EchoTone;
}

QLabel *quiet(const QString &text, QWidget *parent)
{
    auto label = new QLabel(text, parent);
    ui::setTone(label, ui::Tone::Secondary);
    return label;
}

// "Echo: time" under the heading Echo is "Time"; "Whole sound: pitch" is "Pitch".
QString short_name(uint32_t offset)
{
    QString name = setting(offset).name;
    for (auto prefix : { "Whole sound: ", "Notes: ", "Echo: ", "Voices " })
        if (name.startsWith(prefix))
            name = name.mid(int(strlen(prefix)));
    if (offset == sound::AsNoise)
        name = QObject::tr("Hiss, no instrument");
    if (offset == sound::NeverLetGo)
        name = QObject::tr("Notes never let go");
    if (offset == sound::EchoVoices)
        name = QObject::tr("Echo turned around");
    name[0] = name[0].toUpper();
    return name;
}

} // namespace

SoundPage::SoundPage(CorruptionControl &control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("sound_page");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setSpacing(ui::sectionGap(this));

    auto top = new QVBoxLayout;
    top->addWidget(ui::heading(tr("Sound"), this));
    auto intro = quiet(tr("Move a slider and you hear it at once, and the recipe keeps it. The game never notices, so "
                          "nothing here can crash it. A slider at rest leaves things as the game set them; + makes a "
                          "rule that moves it for you."),
                       this);
    intro->setObjectName("sound_intro");
    intro->setWordWrap(true);
    top->addWidget(intro);
    auto line = new QHBoxLayout;
    status_line = new ui::StatusLine(this);
    status_line->setObjectName("sound_status");
    status_line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    line->addWidget(status_line, 1, Qt::AlignVCenter);
    undo_button = new QPushButton(ui::icon("arrow-back-up"), tr("Undo"), this);
    undo_button->setObjectName("sound_undo");
    undo_button->setAutoDefault(false);
    undo_button->setToolTip(tr("Take the last change on this page back"));
    back_button = new QPushButton(ui::icon("restore"), tr("All Back"), this);
    back_button->setObjectName("sound_back");
    back_button->setAutoDefault(false);
    back_button->setToolTip(tr("Every setting back to what the game set, and out of the recipe. Undo brings them "
                               "back. Rules on the sound stay."));
    line->addWidget(undo_button);
    line->addWidget(back_button);
    top->addLayout(line);
    layout->addLayout(top);

    desk = new QWidget(this);
    auto sections = new QVBoxLayout(desk);
    sections->setContentsMargins(0, 0, 0, 0);
    sections->setSpacing(ui::sectionGap(this));
    rows.reserve(kSoundBytes); // rows are pointed at
    std::vector<uint32_t> whole;
    for (uint32_t i = sound::Pitch; i <= sound::Backwards; i++)
        whole.push_back(i);
    sections->addWidget(settings(tr("Whole sound"), whole));
    sections->addWidget(voices());
    sections->addWidget(orders());
    sections->addWidget(settings(tr("Notes"), { sound::SlowStart, sound::DieAway }));
    auto echo = settings(tr("Echo"), { sound::EchoLoudness, sound::EchoTime, sound::EchoComesBack, sound::EchoTone });
    echo_note = quiet({}, echo);
    echo_note->setObjectName("sound_echo_note");
    echo_note->setWordWrap(true);
    static_cast<QVBoxLayout *>(echo->layout())->insertWidget(1, echo_note);
    sections->addWidget(echo);
    layout->addWidget(desk);
    layout->addStretch(1);

    // One set of columns through every section, so the sliders line up.
    int name = 0, value = 0;
    for (auto &r : rows)
        if (r.name)
            name = std::max(name, r.name->sizeHint().width());
    for (uint32_t i = 0; i < kSoundBytes; i++)
        if (!a_bit_a_voice(i))
            for (int v : { 1, 24, 91, 255 })
                value = std::max(value, fontMetrics().horizontalAdvance(tr("%1 (a rule)").arg(words(i, v))));
    value = std::max(value, fontMetrics().horizontalAdvance(tr("a rule moves this")));
    int of_a_voice = fontMetrics().horizontalAdvance(words(sound::Pitch, -127));
    for (auto &r : rows)
    {
        if (r.name)
            r.name->setMinimumWidth(name);
        if (r.value)
            r.value->setMinimumWidth(r.name ? value : of_a_voice);
    }

    connect(undo_button, &QPushButton::clicked, this, [this] {
        this->control.soundUndo();
        look();
    });
    connect(back_button, &QPushButton::clicked, this, [this] {
        this->control.soundBack();
        look();
    });
    timer = new QTimer(this);
    timer->setInterval(80);
    connect(timer, &QTimer::timeout, this, &SoundPage::look);
    look();
}

QPushButton *SoundPage::small(const char *icon, const QString &name, const QString &tip, const QString &object, QWidget *parent)
{
    auto b = new QPushButton(ui::icon(icon), {}, parent);
    b->setObjectName(object);
    b->setAutoDefault(false);
    b->setAccessibleName(name);
    b->setToolTip(tip);
    auto keep = b->sizePolicy(); // hidden, it leaves its room: nothing jumps
    keep.setRetainSizeWhenHidden(true);
    b->setSizePolicy(keep);
    return b;
}

QSlider *SoundPage::slider(uint32_t offset, QWidget *parent)
{
    auto &s = setting(offset);
    auto slider = s.both_ways ? new MiddleSlider(parent) : new QSlider(Qt::Horizontal, parent);
    slider->setObjectName(QString("sound_%1").arg(offset));
    slider->setRange(s.both_ways ? -s.most : 0, s.most);
    slider->setPageStep(std::max(1, s.most / 16));
    slider->setFocusPolicy(Qt::StrongFocus);
    slider->setMinimumWidth(90);
    slider->installEventFilter(this);
    slider->setAccessibleName(s.name);
    slider->setToolTip(tr("%1.\n%2: as the game set it.").arg(tr(s.about), s.both_ways ? tr("In the middle") : tr("All the way left")));
    connect(slider, &QSlider::valueChanged, this, [this, slider, offset](int v) {
        if (filling)
            return;
        dragged = slider->isSliderDown();
        set(offset, uint8_t(v), !dragged); // a drag is one change, done when let go
    });
    connect(slider, &QSlider::sliderPressed, this, [this] { dragged = false; });
    connect(slider, &QSlider::sliderReleased, this, [this, slider, offset] {
        if (std::exchange(dragged, false)) // pressed and let go where it was: nothing was set
            set(offset, uint8_t(slider->value()), true);
    });
    return slider;
}

void SoundPage::addRow(QGridLayout *grid, int line, uint32_t offset)
{
    auto parent = grid->parentWidget();
    auto &s = setting(offset);
    rows.push_back({});
    Row &row = rows.back();
    row.offset = offset;
    row.name = new QLabel(short_name(offset), parent);
    row.name->setToolTip(tr(s.about));
    grid->addWidget(row.name, line, 0);
    row.value = new QLabel(parent);
    row.value->setObjectName(QString("sound_value_%1").arg(offset));
    if (a_choice(offset))
    {
        row.choice = new QComboBox(parent);
        row.choice->setObjectName(QString("sound_%1").arg(offset));
        row.choice->setFocusPolicy(Qt::StrongFocus);
        row.choice->installEventFilter(this);
        QStringList tips;
        for (int v = 0; v <= s.most; v++)
        {
            QString text = words(offset, v);
            text[0] = text[0].toUpper();
            row.choice->addItem(text);
        }
        if (offset == sound::Sides)
            tips = { tr("Left and right as the game has them"), tr("What was on the left comes from the right"),
                     tr("Both sides play the same: nothing is off to a side"),
                     tr("What is the same on both sides goes away, often the melody or the bass") };
        else
            tips = { tr("The game's own filter"), tr("Each round loses its high sounds"),
                     tr("Each round loses its low sounds, like an old telephone"),
                     tr("As if from inside a pipe"), tr("A filter no game would use") };
        ui::itemTips(row.choice, tips);
        row.choice->setAccessibleName(s.name);
        row.choice->setToolTip(tr("%1").arg(tr(s.about)));
        grid->addLayout(ui::row(row.choice), line, 1, 1, 2);
        row.value->hide(); // the box says it
        connect(row.choice, &QComboBox::currentIndexChanged, this, [this, offset](int v) {
            if (!filling)
                set(offset, uint8_t(v), true);
        });
    }
    else
    {
        row.slider = slider(offset, parent);
        row.name->setBuddy(row.slider);
        grid->addWidget(row.slider, line, 1);
        grid->addWidget(row.value, line, 2);
    }
    row.back = small("arrow-back-up", tr("%1: back to the game's").arg(s.name), tr("Back to what the game set"),
                     QString("sound_back_%1").arg(offset), parent);
    connect(row.back, &QPushButton::clicked, this, [this, offset] { set(offset, 0, true); });
    grid->addWidget(row.back, line, 3);
    row.rule = small("plus", tr("%1: make a rule").arg(s.name),
                     tr("Make a rule that changes this by itself: on a beat, on a button, or while something is true "
                        "in the game. It starts from what you set here."),
                     QString("sound_rule_%1").arg(offset), parent);
    connect(row.rule, &QPushButton::clicked, this, [this, offset] {
        if (makeRule)
            makeRule(ruleFor(offset, shown.now[offset]));
    });
    grid->addWidget(row.rule, line, 4);
}

QWidget *SoundPage::settings(const QString &title, const std::vector<uint32_t> &offsets)
{
    auto box = new QWidget(desk);
    auto column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(ui::heading(title, box));
    auto fields = new QWidget(box);
    auto grid = new QGridLayout(fields);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(1, 1);
    int line = 0;
    for (auto o : offsets)
    {
        if (o == sound::Quieter || o == sound::CoarseSteps) // pitch, then tone, then what breaks it
            grid->setRowMinimumHeight(line++, ui::sectionGap(this) / 2);
        addRow(grid, line++, o);
    }
    column->addWidget(fields);
    return box;
}

QWidget *SoundPage::orders()
{
    auto box = new QWidget(desk);
    auto column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(ui::heading(tr("Which sound plays for which"), box));
    auto about = quiet(tr("A game asks for each sound and tune by a number. The ones it has asked for are listed as they "
                          "come, and any can play instead of another: the jump sounds like the door. Do something in the "
                          "game and see which line lights up."),
                       box);
    about->setWordWrap(true);
    column->addWidget(about);
    auto line = new QHBoxLayout;
    orders_mix = new QPushButton(ui::icon("arrows-shuffle"), tr("Mix Up"), box);
    orders_mix->setObjectName("sound_mix");
    orders_mix->setAutoDefault(false);
    orders_mix->setToolTip(tr("Every sound in the list plays another one's place, each once. Press again for another mix. "
                              "A sound that turns up later plays as it is until you mix again."));
    orders_back = new QPushButton(ui::icon("restore"), tr("As the Game Asks"), box);
    orders_back->setObjectName("sound_unmix");
    orders_back->setAutoDefault(false);
    orders_back->setToolTip(tr("Every sound plays for itself again, and the recipe keeps none of this"));
    line->addWidget(orders_mix);
    line->addWidget(orders_back);
    orders_note = quiet({}, box);
    orders_note->setObjectName("sound_orders_note");
    line->addWidget(orders_note, 1);
    column->addLayout(line);
    orders_table = new QTableWidget(0, 3, box);
    orders_table->setObjectName("sound_orders");
    orders_table->setAccessibleName(tr("Which sound plays for which"));
    orders_table->setToolTip(tr("The sounds the game has asked for since it was loaded"));
    orders_table->setHorizontalHeaderLabels({ tr("The game asks for"), tr("Times"), tr("You hear") });
    orders_table->horizontalHeaderItem(0)->setToolTip(tr("The number the game uses. Bold: it asked for it just now"));
    orders_table->horizontalHeaderItem(1)->setToolTip(tr("How often it asked since the game was loaded"));
    orders_table->horizontalHeaderItem(2)->setToolTip(tr("The sound that plays instead"));
    orders_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    orders_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    orders_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    orders_table->verticalHeader()->hide();
    orders_table->setSelectionMode(QAbstractItemView::NoSelection);
    orders_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    orders_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    column->addWidget(orders_table);
    connect(orders_mix, &QPushButton::clicked, this, [this] {
        problem = control.mixSounds();
        look();
    });
    connect(orders_back, &QPushButton::clicked, this, [this] {
        problem = control.setSoundSwaps({});
        look();
    });
    return box;
}

void SoundPage::choose(uint8_t port, uint8_t asked, uint8_t plays)
{
    auto swaps = shown.swaps.empty() ? shown.recipe_swaps : shown.swaps; // with corruption off the recipe's wait
    std::erase_if(swaps, [&](const SoundSwap &s) { return s.port == port && s.asked == asked; });
    if (plays != asked)
        swaps.push_back({ port, asked, plays });
    problem = control.setSoundSwaps(std::move(swaps));
    look();
}

void SoundPage::showOrders()
{
    // A line for each the game asked for, and for each the recipe swaps though it hasn't come yet.
    std::map<std::pair<uint8_t, uint8_t>, const SoundOrder *> all;
    for (auto &o : shown.orders)
        all[{ o.port, o.number }] = &o;
    for (auto &s : shown.swaps)
        for (uint8_t n : { s.asked, s.plays })
            all.try_emplace({ s.port, n }, nullptr);
    std::vector<std::pair<uint8_t, uint8_t>> want;
    std::set<uint8_t> ports;
    for (auto &[at, o] : all)
    {
        want.push_back(at);
        ports.insert(at.first);
    }
    auto name = [&](uint8_t port, uint8_t n) {
        return ports.size() > 1 ? tr("Sound %1 on line %2").arg(n).arg(port + 1) : tr("Sound %1").arg(n);
    };
    bool open = false; // somebody is choosing: the list waits
    for (int i = 0; i < orders_table->rowCount(); i++)
        if (auto c = static_cast<QComboBox *>(orders_table->cellWidget(i, 2)); c && c->view()->isVisible())
            open = true;
    if (open)
        return;
    if (want != listed)
    {
        listed = want;
        orders_table->setRowCount(int(want.size()));
        int row_height = 0;
        for (size_t i = 0; i < want.size(); i++)
        {
            auto [port, n] = want[i];
            for (int c = 0; c < 2; c++)
                orders_table->setItem(int(i), c, new QTableWidgetItem);
            orders_table->item(int(i), 0)->setText(name(port, n));
            orders_table->item(int(i), 1)->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            auto combo = new QComboBox;
            combo->setObjectName(QString("sound_plays_%1_%2").arg(port).arg(n));
            combo->setFocusPolicy(Qt::StrongFocus);
            combo->installEventFilter(this);
            QStringList tips;
            for (auto [p, other] : want)
                if (p == port)
                {
                    combo->addItem(other == n ? tr("itself") : name(p, other), other);
                    tips += other == n ? tr("As the game asks") : tr("%1 plays each time the game asks for %2").arg(name(p, other), name(port, n));
                }
            ui::itemTips(combo, tips);
            combo->setAccessibleName(tr("What plays for %1").arg(name(port, n)));
            combo->setToolTip(tr("What you hear when the game asks for %1").arg(name(port, n)));
            connect(combo, &QComboBox::activated, this, [this, combo, port, n] { choose(port, n, uint8_t(combo->currentData().toInt())); });
            orders_table->setCellWidget(int(i), 2, combo);
            row_height = std::max(row_height, combo->sizeHint().height() + 2);
        }
        for (int i = 0; i < orders_table->rowCount(); i++)
            orders_table->setRowHeight(i, row_height);
        int rows = std::min(8, orders_table->rowCount());
        orders_table->setFixedHeight(orders_table->horizontalHeader()->sizeHint().height() + rows * row_height + 2 * orders_table->frameWidth());
    }
    orders_table->setVisible(!want.empty());
    size_t swapped = 0;
    for (size_t i = 0; i < want.size(); i++)
    {
        auto [port, n] = want[i];
        auto *o = all[want[i]];
        auto it = std::find_if(shown.swaps.begin(), shown.swaps.end(), [&](auto &s) { return s.port == port && s.asked == n; });
        bool other = it != shown.swaps.end();
        swapped += other;
        auto first = orders_table->item(int(i), 0);
        auto font = orders_table->font();
        font.setBold(o && o->ago < 30);
        if (first->font() != font)
            first->setFont(font);
        QString times = o ? QLocale().toString(o->times) : tr("not yet");
        if (auto t = orders_table->item(int(i), 1); t->text() != times)
            t->setText(times);
        auto combo = static_cast<QComboBox *>(orders_table->cellWidget(int(i), 2));
        combo->setCurrentIndex(combo->findData(other ? it->plays : n));
    }
    orders_mix->setEnabled(shown.orders.size() > 1);
    orders_back->setEnabled(swapped || !shown.recipe_swaps.empty());
    orders_note->setText(!shown.game_loaded          ? QString()
                         : want.empty()              ? tr("None yet: play on, and they come.")
                         : swapped                   ? tr("%1 of %2 play as another").arg(swapped).arg(want.size())
                         : !shown.recipe_swaps.empty() ? tr("The recipe's come back when you press Corrupt.")
                                                     : QString());
}

QWidget *SoundPage::voices()
{
    auto box = new QWidget(desk);
    auto column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->addWidget(ui::heading(tr("Voices"), box));
    auto about = quiet(tr("The chip plays eight sounds at a time. Tick Only on a voice to hear it by itself and "
                          "find out what it is; games move the music and the effects between them."),
                       box);
    about->setWordWrap(true);
    column->addWidget(about);

    auto table = new QWidget(box);
    auto grid = new QGridLayout(table);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setVerticalSpacing(4);
    grid->setColumnStretch(5, 1);
    int at = 0;
    for (auto &[title, tip] : std::initializer_list<std::pair<QString, QString>>{
             { QString(), QString() },
             { tr("Plays now"), tr("How loud the voice is, and which of the game's sounds it plays") },
             { QString(), QString() },
             { tr("On"), tr("Whether you hear the voice") },
             { tr("Only"), tr("Hear this voice by itself") },
             { tr("Pitch"), tr("The voice alone higher or lower") },
             { QString(), QString() },
             { tr("Instrument"), tr("Another of the sounds the game has loaded") } })
    {
        if (!title.isEmpty())
        {
            auto head = quiet(title, table);
            head->setToolTip(tip);
            grid->addWidget(head, 0, at);
        }
        at++;
    }
    for (int v = 0; v < kVoices; v++)
    {
        Voice &voice = voice_rows[size_t(v)];
        int line = v + 1;
        QString who = tr("Voice %1").arg(v + 1);
        grid->addWidget(new QLabel(who, table), line, 0);
        voice.meter = new VoiceMeter(table);
        voice.meter->setObjectName(QString("sound_meter_%1").arg(v + 1));
        voice.meter->setToolTip(tr("How loud voice %1 is now").arg(v + 1));
        grid->addWidget(voice.meter, line, 1);
        voice.playing = quiet({}, table);
        voice.playing->setObjectName(QString("sound_playing_%1").arg(v + 1));
        voice.playing->setMinimumWidth(fontMetrics().horizontalAdvance(tr("sound 255")));
        grid->addWidget(voice.playing, line, 2);
        voice.on = new QCheckBox(table);
        voice.on->setObjectName(QString("sound_on_%1").arg(v + 1));
        voice.on->setAccessibleName(tr("%1 on").arg(who));
        voice.on->setToolTip(tr("Untick to silence voice %1").arg(v + 1));
        grid->addWidget(voice.on, line, 3);
        voice.only = new QCheckBox(table);
        voice.only->setObjectName(QString("sound_only_%1").arg(v + 1));
        voice.only->setAccessibleName(tr("Only %1").arg(who));
        voice.only->setToolTip(tr("Silence every other voice, to hear what voice %1 is. Untick to bring them back.").arg(v + 1));
        grid->addWidget(voice.only, line, 4);
        connect(voice.on, &QCheckBox::toggled, this, [this, v](bool on) {
            if (filling)
                return;
            uint8_t now = shown.now[sound::Silenced];
            set(sound::Silenced, uint8_t(on ? now & ~(1 << v) : now | (1 << v)), true);
        });
        connect(voice.only, &QCheckBox::toggled, this, [this, v](bool on) {
            if (filling)
                return;
            uint8_t now = shown.now[sound::Silenced];
            bool one_alone = false;
            for (int o = 0; o < kVoices; o++)
                one_alone = one_alone || now == uint8_t(~(1 << o));
            if (on && !one_alone)
                before_only = now;
            set(sound::Silenced, on ? uint8_t(~(1 << v)) : before_only, true);
        });

        uint32_t pitch = uint32_t(sound::Voice1Pitch + v), instrument = uint32_t(sound::Voice1Instrument + v);
        rows.push_back({});
        Row &p = rows.back();
        p.offset = pitch;
        p.slider = slider(pitch, table);
        grid->addWidget(p.slider, line, 5);
        p.value = new QLabel(table);
        p.value->setObjectName(QString("sound_value_%1").arg(pitch));
        grid->addWidget(p.value, line, 6);

        rows.push_back({});
        Row &i = rows.back();
        i.offset = instrument;
        i.spin = new QSpinBox(table);
        i.spin->setObjectName(QString("sound_%1").arg(instrument));
        i.spin->setRange(0, 255);
        i.spin->setPrefix("+");
        i.spin->setSpecialValueText(tr("Its own"));
        i.spin->setAccessibleName(setting(instrument).name);
        i.spin->setToolTip(tr("%1. It changes at the next note, or as the sound starts over.").arg(tr(setting(instrument).about)));
        i.spin->setFocusPolicy(Qt::StrongFocus);
        i.spin->installEventFilter(this);
        i.spin->setKeyboardTracking(false);
        grid->addWidget(i.spin, line, 7);
        connect(i.spin, &QSpinBox::valueChanged, this, [this, instrument](int n) {
            if (!filling)
                set(instrument, uint8_t(n), true);
        });

        voice.back = small("arrow-back-up", tr("%1: back to the game's").arg(who),
                           tr("Voice %1's pitch and instrument back to what the game set").arg(v + 1),
                           QString("sound_voice_back_%1").arg(v + 1), table);
        grid->addWidget(voice.back, line, 8);
        connect(voice.back, &QPushButton::clicked, this, [this, pitch, instrument] {
            set(pitch, 0, false); // one change, one Undo
            set(instrument, 0, true);
        });
        voice.rule = small("plus", tr("%1: make a rule").arg(who),
                           tr("Make a rule for voice %1: its pitch, its instrument, or turning it off and on").arg(v + 1),
                           QString("sound_voice_rule_%1").arg(v + 1), table);
        grid->addWidget(voice.rule, line, 9);
        connect(voice.rule, &QPushButton::clicked, this, [this, v, pitch, instrument, button = voice.rule] {
            QMenu menu(this);
            menu.setObjectName("sound_voice_rule_menu");
            menu.setToolTipsVisible(true);
            auto add = [&](const QString &text, const QString &tip, const Rule &rule) {
                auto a = menu.addAction(text);
                a->setToolTip(tip);
                connect(a, &QAction::triggered, this, [this, rule] {
                    if (makeRule)
                        makeRule(rule);
                });
            };
            add(tr("Its Pitch…"), tr("A rule that bends this voice"), ruleFor(pitch, shown.now[pitch]));
            add(tr("Its Instrument…"), tr("A rule that gives this voice another sound"), ruleFor(instrument, shown.now[instrument]));
            add(tr("Off and On…"), tr("A rule that silences this voice, and brings it back the next time"), voiceSwitchRule(v));
            menu.exec(button->mapToGlobal(QPoint(0, button->height())));
        });
    }
    column->addWidget(table);

    // What each voice does, a box a voice.
    auto marks = new QWidget(box);
    auto boxes = new QGridLayout(marks);
    boxes->setContentsMargins(0, ui::sectionGap(this) / 2, 0, 0);
    boxes->setVerticalSpacing(4);
    boxes->setColumnStretch(11, 1);
    boxes->addWidget(quiet(tr("For voice"), marks), 0, 0);
    for (int v = 0; v < kVoices; v++)
        boxes->addWidget(quiet(QString::number(v + 1), marks), 0, v + 1, Qt::AlignHCenter);
    int line = 1;
    for (uint32_t offset : { sound::AsNoise, sound::BentByNeighbour, sound::NeverLetGo, sound::EchoVoices })
    {
        rows.push_back({});
        Row &row = rows.back();
        row.offset = offset;
        auto name = new QLabel(short_name(offset), marks);
        name->setToolTip(tr(setting(offset).about));
        boxes->addWidget(name, line, 0);
        for (int v = 0; v < kVoices; v++)
        {
            auto check = new QCheckBox(marks);
            row.voices[size_t(v)] = check;
            check->setObjectName(QString("sound_%1_%2").arg(offset).arg(v + 1));
            check->setAccessibleName(tr("%1, voice %2").arg(name->text()).arg(v + 1));
            static const char *const tips[] = { QT_TR_NOOP("Voice %1 hisses instead of playing its instrument"),
                                                QT_TR_NOOP("Voice %1's pitch follows what the voice before it plays: it growls and rings"),
                                                QT_TR_NOOP("Voice %1's notes ring on until its next one"),
                                                QT_TR_NOOP("Voice %1 gets the echo if it had none, and loses it if it had") };
            check->setToolTip(tr(tips[line - 1]).arg(v + 1));
            if (offset == sound::BentByNeighbour && v == 0)
            {
                check->setEnabled(false);
                check->setToolTip(tr("Greyed: voice 1 has no voice before it to follow"));
            }
            boxes->addWidget(check, line, v + 1, Qt::AlignHCenter);
            connect(check, &QCheckBox::toggled, this, [this, offset, v](bool on) {
                if (filling)
                    return;
                uint8_t now = shown.now[offset];
                set(offset, uint8_t(on ? now | (1 << v) : now & ~(1 << v)), true);
            });
        }
        row.rule = small("plus", tr("%1: make a rule").arg(setting(offset).name),
                         tr("Make a rule that picks voices for this by itself. With voices ticked, it ticks those."),
                         QString("sound_rule_%1").arg(offset), marks);
        connect(row.rule, &QPushButton::clicked, this, [this, offset] {
            if (makeRule)
                makeRule(ruleFor(offset, shown.now[offset]));
        });
        boxes->addWidget(row.rule, line, 10);
        line++;
    }
    column->addWidget(marks);
    auto noise = new QWidget(box);
    auto grid2 = new QGridLayout(noise);
    grid2->setContentsMargins(0, 0, 0, 0);
    grid2->setColumnStretch(1, 1);
    addRow(grid2, 0, sound::NoisePitch);
    column->addWidget(noise);
    return box;
}

Rule SoundPage::ruleFor(uint32_t offset, uint8_t value)
{
    auto &s = setting(offset);
    Rule r = default_rule();
    r.name = s.name;
    for (auto &c : r.name)
        c = char(std::tolower(static_cast<unsigned char>(c)));
    set_place(r, sound_regions().at(s.name));
    r.region = s.name;
    int now = chip_shown_value(Target::SOUND, offset, value);
    if (value && (a_choice(offset) || a_bit_a_voice(offset)))
        r.op = { .type = OpType::Fill, .value = value };
    else if (value)
        r.op = { .type = OpType::Random, .min = std::min(0, now), .max = std::max(0, now) };
    else
        r.op = { .type = OpType::Random, .min = s.lowest, .max = s.highest };
    r.count = 1;
    return r;
}

Rule SoundPage::voiceSwitchRule(int voice)
{
    Rule r = ruleFor(sound::Silenced, 0);
    r.name = "voice " + std::to_string(voice + 1) + " off and on";
    r.op = { .type = OpType::Bitflip, .mask = uint8_t(1 << voice) };
    return r;
}

void SoundPage::set(uint32_t offset, uint8_t value, bool done)
{
    problem = control.setSound(offset, value, done);
    shown.now[offset] = value; // until the next look
    if (done)
        look();
    else
        for (auto &r : rows)
            if (r.offset == offset)
                showRow(r, shown);
}

void SoundPage::showRow(Row &row, const SoundState &state)
{
    uint8_t byte = state.now[row.offset];
    int value = chip_shown_value(Target::SOUND, row.offset, byte);
    bool was = filling;
    filling = true;
    if (row.slider && !row.slider->isSliderDown())
        row.slider->setValue(value);
    if (row.spin && !row.spin->hasFocus())
    {
        // One less than there are: that many on is its own again.
        row.spin->setMaximum(std::max({ 1, state.instruments - 1, int(byte) }));
        row.spin->setValue(value);
    }
    if (row.choice)
        row.choice->setCurrentIndex(std::min<int>(value, row.choice->count() - 1));
    for (size_t v = 0; v < row.voices.size(); v++)
        if (row.voices[v])
            row.voices[v]->setChecked(byte >> v & 1);
    filling = was;
    if (row.value)
    {
        // At rest it says nothing: what is changed stands out.
        QString text = byte ? words(row.offset, byte) : QString();
        if (text.isEmpty() && state.ruled[row.offset])
            text = row.name ? tr("a rule moves this") : tr("a rule");
        else if (state.ruled[row.offset] && row.name) // a voice's row has no room for it: its tooltip says it
            text = tr("%1 (a rule)").arg(text);
        if (row.value->text() != text)
        {
            row.value->setText(text);
            ui::setTone(row.value, byte ? ui::Tone::Normal : ui::Tone::Secondary);
        }
        row.value->setToolTip(state.ruled[row.offset] ? tr("A rule in the recipe changes this while corruption is on")
                              : state.kept[row.offset] ? tr("Kept in the recipe: every run starts with it")
                                                       : tr("What this setting does now"));
        if (row.slider)
            row.slider->setAccessibleDescription(words(row.offset, byte));
    }
    if (row.back)
        row.back->setVisible(byte != 0);
}

void SoundPage::look()
{
    shown = control.sound();
    desk->setEnabled(shown.game_loaded);
    for (auto &r : rows)
        showRow(r, shown);
    uint8_t silenced = shown.now[sound::Silenced];
    filling = true;
    for (int v = 0; v < kVoices; v++)
    {
        auto &voice = voice_rows[size_t(v)];
        auto &now = shown.playing.voices[size_t(v)];
        voice.on->setChecked(!(silenced >> v & 1));
        voice.only->setChecked(silenced == uint8_t(~(1 << v)));
        voice.back->setVisible(shown.now[size_t(sound::Voice1Pitch + v)] || shown.now[size_t(sound::Voice1Instrument + v)]);
        voice.meter->setLevel(shown.game_loaded ? now.level : 0);
        voice.meter->setAccessibleDescription(tr("%1 %").arg(now.level));
        QString text;
        if (voice.meter->shown() > 0)
            text = now.noise ? tr("noise") : tr("sound %1").arg(now.instrument);
        voice.playing->setToolTip(now.noise || now.instrument == now.own
                                      ? tr("Which sound the voice plays: its number in the game's own list")
                                      : tr("Sound %1 in the game's list. The game asked for sound %2.").arg(now.instrument).arg(now.own));
        if (voice.playing->text() != text)
            voice.playing->setText(text);
    }
    filling = false;
    for (auto &r : rows)
        if (r.offset == sound::WobbleSpeed)
        {
            bool on = shown.now[sound::WobbleAmount] != 0;
            r.slider->setEnabled(on);
            r.slider->setToolTip(on ? tr("%1.\nAll the way left: as the game set it.").arg(tr(setting(r.offset).about))
                                    : tr("Greyed: nothing wobbles. Move Wobble: how far first."));
        }

    showOrders();
    int set_now = int(std::count_if(shown.now.begin(), shown.now.end(), [](uint8_t b) { return b != 0; }));
    recipe_sets = int(std::count(shown.kept.begin(), shown.kept.end(), true));
    undo_button->setEnabled(shown.can_undo);
    back_button->setEnabled(set_now > 0 || recipe_sets > 0);
    echo_note->setText(shown.playing.echo || shown.now[sound::EchoLoudness]
                           ? QString()
                           : tr("The game has no echo now: give it one with Loudness, and the others shape it."));
    echo_note->setVisible(shown.game_loaded && !echo_note->text().isEmpty());

    auto settings = [](int n) { return n == 1 ? tr("1 setting") : tr("%1 settings").arg(n); };
    if (!problem.empty())
        status_line->setMessage(qs(problem), ui::Tone::Error);
    else if (!shown.game_loaded)
        status_line->setMessage(tr("Load a game to change its sound."), ui::Tone::Secondary);
    else if (shown.muted)
        status_line->setMessage(tr("You won't hear this: the app's sound is off (Settings, Sound, Mute)."), ui::Tone::Warning);
    else if (paused)
        status_line->setMessage(tr("Paused: you hear the changes when the game goes on."), ui::Tone::Secondary);
    else if (normal && recipe_sets && !set_now)
        status_line->setMessage(tr("Back to normal. The recipe's %1 come back when you press Corrupt.").arg(settings(recipe_sets)),
                                ui::Tone::Secondary);
    else if (!shown.swaps.empty() && !set_now)
        status_line->setMessage(shown.swaps.size() == 1 ? tr("1 sound plays as another.") : tr("%1 sounds play as others.").arg(shown.swaps.size()),
                                ui::Tone::Normal);
    else if (set_now)
        status_line->setMessage(tr("%1 changed.").arg(settings(set_now)), ui::Tone::Normal);
    else
        status_line->setMessage(tr("As the game plays it."), ui::Tone::Secondary);
}

void SoundPage::refresh(const PanelStatus &status)
{
    paused = status.paused;
    normal = status.back_to_normal;
    look();
}

void SoundPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    look();
    timer->start();
}

void SoundPage::hideEvent(QHideEvent *event)
{
    timer->stop();
    QWidget::hideEvent(event);
}

bool SoundPage::eventFilter(QObject *watched, QEvent *event)
{
    // The page is long: the wheel scrolls it, and only turns a control that was clicked first.
    if (event->type() == QEvent::Wheel)
        if (auto w = qobject_cast<QWidget *>(watched); w && !w->hasFocus())
        {
            event->ignore();
            return true;
        }
    return QWidget::eventFilter(watched, event);
}
