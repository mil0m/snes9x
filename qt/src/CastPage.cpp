#include "CastPage.hpp"

#include "CastStage.hpp"
#include "FindsWindow.hpp"
#include "UiKit.hpp"
#include "corrupt/chips.h"
#include "corrupt/memory.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{
constexpr int kFace = 64; // a character's picture, at most

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

// Whole times larger, so its pixels stay square; in the middle of a square.
QPixmap face(const Picture &p, double dpr)
{
    QPixmap out(QSize(kFace, kFace) * dpr);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);
    if (p.empty())
        return out;
    QImage image(p.rgb.data(), p.w, p.h, p.w * 3, QImage::Format_RGB888);
    int times = std::max(1, kFace / std::max<int>(p.w, p.h));
    QSize size = QSize(p.w, p.h) * times;
    if (size.width() > kFace || size.height() > kFace)
        size.scale(kFace, kFace, Qt::KeepAspectRatio);
    QPainter painter(&out);
    painter.drawImage(QRect(QPoint((kFace - size.width()) / 2, (kFace - size.height()) / 2), size), image);
    return out;
}

const Mover *best(const std::vector<Mover> &places)
{
    for (auto &m : places)
        if (m.sure)
            return &m;
    return places.empty() ? nullptr : &places.front();
}

QString place(const std::vector<Mover> &places)
{
    auto m = best(places);
    if (!m)
        return QObject::tr("not found");
    QString at = qs(hex_address(m->offset, Target::WRAM));
    if (m->width == 2)
        at += QObject::tr(" (two bytes)");
    return m->sure ? at : QObject::tr("%1, less sure").arg(at);
}
} // namespace

CastPage::CastPage(CorruptionControl &control, QWidget *parent) : QWidget(parent), control(control)
{
    setObjectName("cast_page");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(ui::heading(tr("Characters"), this));
    auto intro = new QLabel(tr("Who is on the screen right now, and where the game keeps each of them. The app moves the "
                               "game's numbers a little, one after the other, unseen, and sees whose sprites come along. "
                               "Then pick somebody up and put them down elsewhere, or make them copy you, freeze or shiver: "
                               "that adds ordinary rules to the recipe."),
                            this);
    intro->setObjectName("cast_intro");
    intro->setWordWrap(true);
    ui::setTone(intro, ui::Tone::Secondary);
    layout->addWidget(intro);

    auto button = [this](const char *icon, const QString &text, const QString &tip, const char *object) {
        auto b = new QPushButton(text, this);
        if (icon)
            b->setIcon(ui::icon(icon));
        b->setObjectName(object);
        b->setAutoDefault(false);
        b->setToolTip(tip);
        return b;
    };
    auto top = new QHBoxLayout;
    look_button = button("search", tr("Who Is Here?"),
                         tr("Look for the characters on the screen as it is now. Takes a second or two; the game plays on. "
                            "Best where you can walk: that is how it knows which one is you."),
                         "cast_look");
    top->addWidget(look_button);
    looks_button = button("brush", tr("Draw Them as Others…"),
                          tr("Pictures of the game with everybody drawn as something else: another pose, another character, a piece of the scenery. "
                             "Only the pictures change, so it doesn't crash. Pick one and the recipe keeps it."),
                          "cast_looks");
    top->addWidget(looks_button);
    connect(looks_button, &QPushButton::clicked, this, [this] {
        if (!looks)
        {
            FindsSource about;
            about.name = "looks_window";
            about.title = tr("Draw Them as Others");
            about.intro = tr("A game sends the pictures of its characters to the screen from its ROM, or from work RAM, as they move. Here they are "
                             "taken from a little further on, or a lot: the next pose, the next character, the scenery, or something that never "
                             "was a picture. The game itself goes on as ever. How far on is under each.");
            about.tip = tr("The part of the screen that changed. Double-click one to have the game drawn like that.");
            about.look = [this](bool more) { return this->control.findLooks(Lens::Drawn, more); };
            about.stop = [this] { this->control.stopLooks(Lens::Drawn); };
            about.state = [this] { return this->control.looks(Lens::Drawn); };
            about.pick = [this](size_t i, bool) { return this->control.lookLike(Lens::Drawn, i); };
            about.undo = [this] { return this->control.lookBack(Lens::Drawn); };
            about.once = tr("Draw It Like This");
            about.once_tip = tr("From now on, and the recipe keeps it: the settings are under Picture on the Memory page. What is on the screen "
                                "already changes when the game draws it anew.");
            about.undo_tip = tr("Back to how it was drawn before the last one");
            looks = new FindsWindow(std::move(about), this);
        }
        looks->onPlay = onPlay;
        looks->look(tr("Everybody drawn as something else"));
        looks->show();
        looks->raise();
    });
    top->addStretch(1);
    layout->addLayout(top);
    count_line = new ui::StatusLine(this);
    count_line->setObjectName("cast_count");
    layout->addWidget(count_line);

    table = new QTableWidget(0, kColumns, this);
    table->setObjectName("cast");
    table->setHorizontalHeaderLabels({ tr("Picture"), tr("Who"), tr("Kept at") });
    table->horizontalHeaderItem(kPicture)->setToolTip(tr("Cut out of the screen when it was looked at, with what stood behind"));
    table->horizontalHeaderItem(kWho)->setToolTip(tr("You, or a number, and how many sprites it is drawn with"));
    table->horizontalHeaderItem(kPlaces)->setToolTip(tr("Where in work RAM its position is: across, and down. Two bytes: finer than a pixel. "
                                                        "Less sure: it could only be moved one way, as if against a wall"));
    table->verticalHeader()->setVisible(false);
    table->verticalHeader()->setDefaultSectionSize(kFace + 8);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setSectionResizeMode(kPicture, QHeaderView::Fixed);
    table->horizontalHeader()->setSectionResizeMode(kWho, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(kPlaces, QHeaderView::Stretch);
    table->setColumnWidth(kPicture, kFace + 24);
    table->setIconSize(QSize(kFace, kFace));
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAccessibleName(tr("The characters found"));
    table->setToolTip(tr("The characters found. Pick one, then what it should do."));
    table->setMinimumHeight(3 * (kFace + 8) + 30);
    auto both = new QHBoxLayout;
    stage = new CastStage(this);
    stage->hide(); // until somebody is found
    both->addWidget(stage, 3);
    both->addWidget(table, 2);
    layout->addLayout(both, 1);
    film = new QTimer(this);
    film->setInterval(33);
    connect(film, &QTimer::timeout, this, &CastPage::scene);
    stage->onSelect = [this](int who) { table->selectRow(who); };
    stage->onGrab = [this](int who) {
        auto err = this->control.castGrab(size_t(who));
        say(err);
        return err.empty();
    };
    stage->onDrag = [this](double dx, double dy) { this->control.castDrag(dx, dy); };
    stage->onDrop = [this](double vx, double vy) { this->control.castDrop(vx, vy); };
    stage->onInside = [this](bool in) {
        if (onPlay)
            onPlay(in);
    };

    auto do_row = new QHBoxLayout;
    auto add = [&](const QString &text, const QString &tip, const char *object, CastDo what, const QString &done) {
        auto b = button(nullptr, text, tip, object);
        doers.push_back({ b, what });
        do_row->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, what, done] { make(what, done); });
    };
    add(tr("Steps With You"), tr("It goes where you go, step for step, from where it stands. Its own walking still counts."),
        "cast_steps", CastDo::Steps, tr("It steps when you step."));
    add(tr("Mirrors You"), tr("The same, but left is right: walk towards it and it comes to meet you."), "cast_mirrors",
        CastDo::Mirrors, tr("It is your mirror image."));
    add(tr("Sticks to You"), tr("It stands exactly where you stand, all the time."), "cast_sticks", CastDo::Sticks,
        tr("It stands where you stand."));
    add(tr("Holds Still"), tr("It never leaves the spot where the rule first finds it, whatever the game wants it to do. Works on you too."),
        "cast_still", CastDo::Still, tr("It stays on the spot."));
    add(tr("Trembles"), tr("It jumps about a few pixels, all the time. Works on you too."), "cast_trembles", CastDo::Trembles,
        tr("It can't stand still."));
    do_row->addStretch(1);
    layout->addLayout(do_row);
    auto place_row = new QHBoxLayout;
    does_button = button("code", tr("What Could It Do?…"),
                         tr("Pictures of what this one does when a line of the game's code is another: stand still, walk through walls, come apart. "
                            "Pick one and it goes into the game and your recipe."),
                         "cast_does");
    place_row->addWidget(does_button);
    connect(does_button, &QPushButton::clicked, this, [this] {
        if (int i = selected(); i >= 0 && onWhatIf)
            onWhatIf(size_t(i));
    });
    selves_button = button("users", tr("What Else Could It Be?…"),
                           tr("Pictures of what this one turns into when the numbers beside its position are others: another pose, another "
                              "person, a monster. Pick one and it happens."),
                           "cast_selves");
    place_row->addWidget(selves_button);
    connect(selves_button, &QPushButton::clicked, this, [this] {
        int i = selected();
        if (i < 0)
            return;
        if (!selves)
        {
            FindsSource about;
            about.name = "selves_window";
            about.title = tr("What Else Could It Be?");
            about.intro = tr("Beside a character's position the game keeps who it is, what it does and how it's drawn. Each of those numbers is tried as "
                             "another, unseen: first what the others here have, then a step up or down, then anything. Each picture is something else that came of it.");
            about.tip = tr("The part of the screen that changed, a moment after one of its numbers did. Double-click one to make it happen.");
            about.look = [this](bool more) { return this->control.castSelves(selves_who, more); };
            about.stop = [this] { this->control.stopSelves(); };
            about.state = [this] { return this->control.selves(); };
            about.pick = [this](size_t i, bool keep) { return this->control.castBecome(i, keep); };
            about.undo = [this] { return this->control.castWasBefore(); };
            about.once_tip = tr("Write that number into the game now. The game goes on from there and may change it again.");
            about.keep_tip = tr("Add a rule to the recipe that holds the number there, each frame. Starts corrupting if it's off.");
            about.undo_tip = tr("Put the number back to what it was before the last one, and take its rule out");
            selves = new FindsWindow(std::move(about), this);
        }
        selves_who = size_t(i);
        selves->onPlay = onPlay;
        selves->look(tr("What else could %1 be?").arg(shown[size_t(i)].you ? tr("you") : tr("character %1").arg(i + 1)));
        selves->show();
        selves->raise();
    });
    follow_button = button("device-gamepad", tr("Follow It…"),
                           tr("Make a rule that ties something else to how far across it is: the picture's lean at first; "
                              "pick anything under Where."),
                           "cast_follow");
    memory_button = button("grid-dots", tr("Show in Memory"), tr("Open the Memory page with its place selected"), "cast_show");
    place_row->addWidget(follow_button);
    place_row->addWidget(memory_button);
    place_row->addStretch(1);
    layout->addLayout(place_row);

    message = new ui::StatusLine(this);
    message->setObjectName("cast_message");
    message->hide();
    layout->addWidget(message);

    timer = new QTimer(this);
    timer->setInterval(100);
    connect(timer, &QTimer::timeout, this, [this] { show(this->control.castState()); });
    connect(look_button, &QPushButton::clicked, this, [this] {
        say(this->control.castLook());
        show(this->control.castState());
    });
    connect(table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            [this] {
                stage->setSelected(selected());
                show(this->control.castState());
            });
    connect(memory_button, &QPushButton::clicked, this, [this] {
        int i = selected();
        if (i < 0 || !onShowInMemory)
            return;
        auto &who = shown[size_t(i)];
        if (auto m = best(who.x.empty() ? who.y : who.x))
            onShowInMemory(m->offset, m->offset + uint32_t(m->width) - 1);
    });
    connect(follow_button, &QPushButton::clicked, this, [this] {
        int i = selected();
        if (i < 0 || !makeRule)
            return;
        auto &who = shown[size_t(i)];
        auto m = best(who.x.empty() ? who.y : who.x);
        if (!m)
            return;
        Rule r;
        r.name = "follow";
        r.region = "Lean";
        r.range = chip_regions(Target::PICTURE).at("Lean");
        r.op = { .type = OpType::Follow, .min = -40, .max = 40, .width = m->width, .amount = 1,
                 .from = AddressRange{ Target::WRAM, m->offset, m->offset + uint32_t(m->width) - 1 } };
        r.when = { .type = TriggerType::EveryFrames, .every = 1 };
        r.pick = Pick::Sticky;
        r.count = 1;
        makeRule(r);
    });
    refresh(control.status());
}

int CastPage::selected() const
{
    auto rows = table->selectionModel()->selectedRows();
    return rows.isEmpty() || size_t(rows.front().row()) >= shown.size() ? -1 : rows.front().row();
}

void CastPage::say(const std::string &error, const QString &done)
{
    if (error.empty() && done.isEmpty())
        return message->hide();
    message->setMessage(error.empty() ? done : qs(error), error.empty() ? ui::Tone::Normal : ui::Tone::Error);
    message->show();
}

void CastPage::make(CastDo what, const QString &done)
{
    int i = selected();
    if (i < 0)
        return;
    bool running = control.status().engine.active;
    say(control.castDo(size_t(i), what),
        done + ' ' + (running ? tr("The rules are in the recipe.") : tr("The rules are in the recipe: press Corrupt.")));
}

void CastPage::refresh(const PanelStatus &status)
{
    game_loaded = status.game_loaded;
    show(control.castState());
}

void CastPage::fill(const CastState &state)
{
    shown = state.cast;
    QSignalBlocker quiet(table->selectionModel());
    table->clearSelection();
    table->setRowCount(int(shown.size()));
    for (size_t i = 0; i < shown.size(); i++)
    {
        auto &c = shown[i];
        auto picture = new QTableWidgetItem;
        picture->setData(Qt::DecorationRole, face(c.picture, devicePixelRatioF()));
        QString who = c.you ? tr("You") : tr("Character %1").arg(i + 1);
        picture->setData(Qt::AccessibleTextRole, who);
        table->setItem(int(i), kPicture, picture);
        table->setItem(int(i), kWho,
                       new QTableWidgetItem(who + '\n' + (c.sprites == 1 ? tr("1 sprite") : tr("%1 sprites").arg(c.sprites))));
        table->setItem(int(i), kPlaces, new QTableWidgetItem(tr("across: %1\ndown: %2").arg(place(c.x), place(c.y))));
        for (int col = 0; col < kColumns; col++)
            table->item(int(i), col)->setToolTip(c.you ? tr("This one moved with the d-pad") : tr("One of the characters found"));
    }
    int first = -1; // somebody else is the usual pick
    for (size_t i = 0; i < shown.size() && first < 0; i++)
        if (!shown[i].you)
            first = int(i);
    if (first >= 0)
        table->selectRow(first);
    stage->setSelected(selected());
    stage->setVisible(!shown.empty());
    scene();
}

void CastPage::scene()
{
    std::vector<QString> names;
    for (size_t i = 0; i < shown.size(); i++)
        names.push_back(shown[i].you ? tr("You") : tr("Character %1").arg(i + 1));
    bool on = isVisible() && !shown.empty() && game_loaded;
    if (on != film->isActive())
        on ? film->start() : film->stop();
    if (on && onPlay && (stage->underMouse() || stage->held() >= 0))
        onPlay(true); // a press put this window in front, which pauses the game
    if (on)
        stage->setScene(control.castScene(), names);
}

void CastPage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    scene();
}

void CastPage::hideEvent(QHideEvent *event)
{
    film->stop();
    QWidget::hideEvent(event);
}

void CastPage::show(const CastState &state)
{
    if (state.looks != shown_looks)
    {
        shown_looks = state.looks;
        fill(state);
        if (!state.looking)
            message->hide();
    }
    if (state.looking != timer->isActive())
        state.looking ? timer->start() : timer->stop();
    look_button->setEnabled(game_loaded && !state.looking);
    looks_button->setEnabled(game_loaded);
    look_button->setText(state.looks && !shown.empty() ? tr("Look Again") : tr("Who Is Here?"));
    int i = selected();
    bool known = false; // which one is you
    for (auto &c : shown)
        known |= c.you;
    for (auto [b, what] : doers)
        b->setEnabled(game_loaded && i >= 0 && !state.looking && (!cast_needs_you(what) || (known && !shown[size_t(i)].you)));
    does_button->setEnabled(game_loaded && i >= 0 && !state.looking);
    selves_button->setEnabled(game_loaded && i >= 0 && !state.looking);
    follow_button->setEnabled(game_loaded && i >= 0);
    memory_button->setEnabled(game_loaded && i >= 0);

    if (!game_loaded)
        count_line->setMessage(tr("Load a game first."));
    else if (state.looking)
        count_line->setMessage(tr("Looking… %1%").arg(int(state.done * 100)));
    else if (!state.news.empty())
        count_line->setMessage(qs(state.news), ui::Tone::Warning);
    else if (shown.empty())
        count_line->setMessage(tr("Nobody looked for yet. Play until somebody is on the screen, then press Who Is Here?"));
    else
        count_line->setMessage(tr("%1 found. A place belongs to whoever the game puts there: in another room, look again.")
                                   .arg(shown.size()));
}
