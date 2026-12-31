#include "Cockpit.hpp"
#include "ButtonsBar.hpp"
#include "IntensitySlider.hpp"
#include "StrengthMapDialog.hpp"
#include "RecipeActions.hpp"
#include "UiKit.hpp"
#include "corrupt/rule_text.h"

#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

using namespace corrupt;

namespace
{

QString qs(const std::string &s)
{
    return QString::fromStdString(s);
}

QString plural(qulonglong n, const QString &one, const QString &many)
{
    return n == 1 ? one : many.arg(QLocale().toString(n));
}

QPushButton *button(const QString &text, QWidget *parent, const char *icon = nullptr)
{
    auto b = new QPushButton(text, parent);
    b->setAutoDefault(false);
    if (icon)
        b->setIcon(ui::icon(icon));
    return b;
}

QString link(const QString &page, const QString &words)
{
    return QString("<a href=\"%1\">%2</a>").arg(page, words.toHtmlEscaped());
}

std::optional<WorkshopPage> pageFor(const QString &name)
{
    if (name == "recipe")
        return WorkshopPage::Recipe;
    if (name == "functions")
        return WorkshopPage::Functions;
    if (name == "memory")
        return WorkshopPage::Memory;
    if (name == "rom")
        return WorkshopPage::Rom;
    if (name == "safety")
        return WorkshopPage::Safety;
    if (name == "sharing")
        return WorkshopPage::Sharing;
    if (name == "moments")
        return WorkshopPage::Moments;
    if (name == "triggers")
        return WorkshopPage::Triggers;
    return std::nullopt;
}

} // namespace

Cockpit::Cockpit(CorruptionControl &control, RecipeActions &actions, QWidget *parent)
    : QWidget(parent), control(control), actions(actions)
{
    setObjectName("cockpit");
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    auto followLink = [this](const QString &name) {
        if (auto page = pageFor(name); page && openWorkshop)
            openWorkshop(*page);
    };

    // The game's name on a line of its own (shortened in the middle if it must be; the whole
    // name is on hover), then Pause, the Workshop and the guide (UX-18: three buttons beside
    // the name left it a few letters at the panel's narrowest).
    game_label = new ui::ElidedLabel(this);
    game_label->setFullText(tr("No game loaded"));
    game_label->setObjectName("game");
    QFont title_font = game_label->font();
    title_font.setBold(true);
    title_font.setPointSizeF(title_font.pointSizeF() * 1.15);
    game_label->setFont(title_font);
    layout->addWidget(game_label);
    auto top = new QHBoxLayout;
    // The game's own pause (UX-18): the same as Emulation > Pause and Run, and the
    // Pause/Continue key; refresh() says Pause or Play and the key.
    pause_button = button(tr("Pause"), this, "player-pause");
    pause_button->setObjectName("pause");
    top->addWidget(pause_button);
    top->addStretch(1);
    connect(pause_button, &QPushButton::clicked, this, [this] {
        if (setPaused)
            setPaused(!shown_paused);
        refresh();
    });
    auto workshop = button(tr("Workshop"), this, "tool");
    workshop->setObjectName("workshop");
    workshop->setToolTip(tr("Everything else: rules, the game's functions, memory, the ROM, safety and sharing"));
    top->addWidget(workshop);
    auto guide = new QPushButton(this);
    guide->setObjectName("guide");
    guide->setAutoDefault(false);
    guide->setIcon(ui::icon("help-circle"));
    guide->setToolTip(tr("The guide: how everything here works, in plain words"));
    guide->setAccessibleName(tr("Guide"));
    top->addWidget(guide);
    layout->addLayout(top);

    // What's going on, in one bar: the accent colour while corrupting.
    state_label = new QLabel(this);
    state_label->setObjectName("state");
    state_label->setWordWrap(true);
    state_label->setAutoFillBackground(true);
    state_label->setMargin(6);
    QFont state_font = state_label->font();
    state_font.setBold(true);
    state_label->setFont(state_font);
    layout->addWidget(state_label);
    connect(workshop, &QPushButton::clicked, this, [this] {
        if (openWorkshopAgain)
            openWorkshopAgain();
    });
    connect(guide, &QPushButton::clicked, this, [this] {
        if (openGuide)
            openGuide();
    });

    // While no recipe is loaded: where to start.
    start_card = new QLabel(this);
    start_card->setObjectName("start_here");
    start_card->setWordWrap(true);
    start_card->setFrameShape(QFrame::StyledPanel);
    start_card->setMargin(8);
    layout->addWidget(start_card);
    surprise_button = button(tr("Surprise Me"), this, "dice-5");
    surprise_button->setObjectName("surprise");
    surprise_button->setToolTip(tr("Picks one of the starters by chance and starts it at once: something to see or hear within "
                                   "seconds. Back to Normal undoes it."));
    connect(surprise_button, &QPushButton::clicked, this, [this] { this->actions.surprise(); });
    layout->addWidget(surprise_button);

    // The recipe.
    auto recipe_row = new QHBoxLayout;
    recipe_combo = new QComboBox(this);
    recipe_combo->setObjectName("recipe");
    recipe_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    recipe_combo->setMinimumContentsLength(12);
    recipe_combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    recipe_combo->setToolTip(tr("Your recipes for this game, then the starters that come with the app. Choosing "
                                "one loads it."));
    recipe_combo->setAccessibleName(tr("Recipe"));
    recipe_row->addLayout(ui::row(recipe_combo), 1);
    save_button = button(tr("Save"), this, "device-floppy");
    save_button->setObjectName("save");
    save_button->setToolTip(tr("Save the recipe in the library (with its start moment, so this run can be replayed)"));
    recipe_row->addWidget(save_button);
    // The rarer recipe actions, in a menu beside Save (UX-8): the same RecipeActions as the
    // Workshop's Recipe page and the Corruption menu, so they behave alike.
    auto more = new QPushButton(this);
    more->setObjectName("recipe_menu");
    more->setIcon(ui::icon("chevron-down"));
    more->setAutoDefault(false);
    more->setAccessibleName(tr("More recipe actions"));
    more->setToolTip(tr("New Recipe, Surprise Me, Save As, Share and Import"));
    auto menu = new QMenu(more);
    menu->setObjectName("recipe_menu_list");
    menu->setToolTipsVisible(true);
    auto item = [this, menu](const char *name, const QString &text, const char *icon, const QString &tip,
                             std::function<void()> act) {
        auto a = menu->addAction(icon ? ui::icon(icon) : QIcon(), text);
        a->setObjectName(name);
        a->setToolTip(tip);
        connect(a, &QAction::triggered, this, act);
    };
    item("menu_new_recipe", tr("New Recipe"), "file-plus",
         tr("Start an empty, Untitled recipe for this game. Save gives it a name."), [this] { this->actions.newRecipe(); });
    item("menu_surprise", tr("Surprise Me"), "dice-5",
         tr("Picks one of the starters by chance, another than last time, and starts it at once"),
         [this] { this->actions.surprise(); });
    item("menu_save_as", tr("Save As…"), nullptr, tr("Save the recipe under a new name, as a new file; the old one stays"),
         [this] { this->actions.saveAs(); });
    menu->addSeparator();
    item("menu_share", tr("Share…"), nullptr,
         tr("One file with the recipe, its pins and its start moment, to send to a friend"), [this] { this->actions.share(); });
    item("menu_import", tr("Import…"), nullptr, tr("Add a recipe a friend shared (.s9xrecipe) to this game's recipes"),
         [this] { this->actions.import(); });
    connect(more, &QPushButton::clicked, this,
            [more, menu] { menu->popup(more->mapToGlobal(QPoint(0, more->height()))); });
    recipe_row->addWidget(more);
    layout->addLayout(recipe_row);
    connect(recipe_combo, &QComboBox::activated, this, &Cockpit::recipeChosen);
    connect(save_button, &QPushButton::clicked, this, [this] { this->actions.save(); });

    // News from the session: a few words that fade. The area keeps one line's height when
    // empty, so Corrupt doesn't jump under the mouse when a message comes or goes.
    auto message_area = new QWidget(this);
    message_area->setObjectName("message_area");
    auto message_layout = new QVBoxLayout(message_area);
    message_layout->setContentsMargins(0, 0, 0, 0);
    message_line = new ui::StatusLine(message_area);
    message_line->setObjectName("message");
    message_layout->addWidget(message_line);
    message_area->setMinimumHeight(fontMetrics().height());
    layout->addWidget(message_area);
    fade_timer = new QTimer(this);
    fade_timer->setSingleShot(true);
    connect(fade_timer, &QTimer::timeout, this, [this] {
        message_line->setMessage({});
        message_line->setToolTip({});
        showing_error = false;
    });

    // Corrupt (the message area above already leaves a line of space).
    auto run_row = new QGridLayout;
    corrupt_button = button(tr("Corrupt"), this, "bolt");
    corrupt_button->setObjectName("corrupt");
    back_button = button(tr("Back to Normal"), this, "arrow-back-up");
    back_button->setObjectName("back_to_normal");
    back_button->setToolTip(tr("Turn corruption off, put the ROM back to clean, and take the game back to the "
                               "moment the run started, so everything it changed is gone. Normal, Stay Here "
                               "keeps your place instead."));
    // The other way back (#70): the ROM clean and corruption off, the game where it is.
    here_button = button(tr("Normal, Stay Here"), this, "restore");
    here_button->setObjectName("normal_here");
    here_button->setToolTip(tr("Turn corruption off and put the ROM back to clean, but keep playing from where you "
                               "are. What it did to RAM (health, positions) stays until the game writes over it; "
                               "Back to Normal goes back to the run's start instead."));
    // Keep a golden moment (#47): the last 10-20 s, so it plays back exactly. While one plays,
    // the same button stops it.
    keep_button = button(tr("Keep This Moment"), this, "star");
    keep_button->setObjectName("keep_moment");
    run_row->addWidget(corrupt_button, 0, 0);
    run_row->addWidget(back_button, 0, 1);
    run_row->addWidget(keep_button, 1, 0);
    run_row->addWidget(here_button, 1, 1);
    // The seconds before Back to Normal, a load or a rewind (#125): there only when there is
    // something, last in the grid so nothing moves under the mouse.
    left_button = button(tr("Keep What You Left"), this, "history");
    left_button->setObjectName("keep_left");
    left_button->setToolTip(tr("Keeps the seconds from before the last Back to Normal, load or rewind."));
    left_button->hide();
    run_row->addWidget(left_button, 3, 0, 1, 2);
    connect(left_button, &QPushButton::clicked, this, [this] {
        this->control.keepLeft();
        refresh();
    });
    // Normal, but it doesn't stop (UX-33). Each rule has its own in its row.
    reset_button = button(tr("Reset to Normal and Continue Corrupting"), this, "refresh");
    reset_button->setObjectName("reset_and_continue");
    reset_button->setToolTip(tr("Put everything back as Normal, Stay Here does, painted ROM bytes too, but keep the "
                                "corruption running: the rules start messing it up again from clean. The game isn't "
                                "reset, and the strengths stay where they are. What it did to RAM stays until the "
                                "game writes over it."));
    // What presses it by itself (UX-40), as a rule's Map button is for its strength.
    reset_map = new QToolButton(this);
    reset_map->setObjectName("reset_inputs_button");
    reset_map->setText(tr("Map"));
    reset_map->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    reset_map->setAccessibleName(tr("What resets the recipe by itself"));
    auto reset_row = new QHBoxLayout;
    reset_row->addWidget(reset_button, 1);
    reset_row->addWidget(reset_map);
    run_row->addLayout(reset_row, 2, 0, 1, 2);
    connect(reset_map, &QToolButton::clicked, this, [this] { openResetInputs(); });
    run_row->setColumnStretch(0, 1);
    run_row->setColumnStretch(1, 1);
    layout->addLayout(run_row);
    moment_note = new QLabel(this);
    moment_note->setObjectName("moment_note");
    moment_note->setWordWrap(true);
    ui::setTone(moment_note, ui::Tone::Secondary);
    layout->addWidget(moment_note);
    run_controls = new QWidget(this);
    run_controls->setObjectName("run_controls");
    auto run_form = ui::form(run_controls);
    run_form->setContentsMargins(0, 0, 0, 0);
    chaos_slider = new IntensitySlider(this);
    chaos_slider->setObjectName("chaos");
    chaos_slider->setToolTip(tr("Turns every rule's strength up or down together: a rule at 50% with this at 50% "
                                "hits at 25%. Hover a rule's slider to see what that means for it."));
    chaos_slider->setAccessibleName(tr("Strength, all rules"));
    chaos_slider->onChanged = [this](double v) {
        this->control.setIntensity(v);
        all_rules = v;
        for (auto slider : rule_sliders)
            slider->redescribe();
    };
    reset_check = new QCheckBox(tr("Start by resetting the game"), this);
    reset_check->setObjectName("reset_at_start");
    reset_check->setToolTip(tr("This recipe changes the ROM as it starts. Ticked: the game is reset, so it boots from "
                               "the changed ROM. Unticked: it plays on from where you are, and a change in "
                               "something it reads only while booting or loading shows the next time it does. "
                               "Counts from the next start, and is saved with the recipe."));
    connect(reset_check, &QCheckBox::clicked, this, [this](bool on) { this->control.setResetAtStart(on); });
    run_form->addRow(reset_check);
    run_form->addRow(tr("Strength, all rules"), chaos_slider);
    auto seed_row = new QHBoxLayout;
    seed_edit = new QLineEdit(this);
    seed_edit->setObjectName("seed");
    seed_edit->setFrame(false); // a quiet number; click it to type another
    ui::numbersOnly(seed_edit);  // UX-6
    seed_edit->setToolTip(tr("The dice. The same recipe with the same seed, from the same start, does the same "
                             "thing every time. Click and type one, then press Enter to use it (this unticks "
                             "Always new)."));
    reroll_button = button(tr("Re-roll"), this, "dice-5");
    reroll_button->setObjectName("reroll");
    reroll_button->setToolTip(tr("New dice: same recipe, different corruption, starting over."));
    new_seed_check = new QCheckBox(tr("Always new"), this); // beside the seed: the panel has no height to spare
    new_seed_check->setObjectName("new_seed");
    new_seed_check->setAccessibleName(tr("A new seed every start"));
    new_seed_check->setToolTip(tr("Ticked: each time you press Corrupt, or load the recipe, it gets a new seed, so no two runs "
                                  "go the same way. Unticked: every run uses the seed beside it. Seen something good? Untick this "
                                  "and Save, and the recipe keeps the seed of the run you just saw."));
    connect(new_seed_check, &QCheckBox::clicked, this, [this](bool on) { this->control.setNewSeed(on); });
    seed_row->addWidget(seed_edit, 1);
    seed_row->addWidget(new_seed_check);
    seed_row->addWidget(reroll_button);
    auto seed_label = new QLabel(tr("Seed"), this);
    seed_label->setBuddy(seed_edit);
    run_form->addRow(seed_label, seed_row);
    layout->addWidget(run_controls);
    connect(corrupt_button, &QPushButton::clicked, this, [this] {
        this->control.setActive(!this->control.status().engine.active);
        refresh();
    });
    connect(back_button, &QPushButton::clicked, this, [this] { this->control.backToNormal(); });
    connect(keep_button, &QPushButton::clicked, this, [this] {
        if (this->control.status().moment_playing)
            this->control.stopMoment();
        else
            this->control.keepMoment();
        refresh();
    });
    connect(here_button, &QPushButton::clicked, this, [this] { this->control.normalHere(); });
    connect(reset_button, &QPushButton::clicked, this, [this] { this->control.resetAndContinue(); });
    connect(reroll_button, &QPushButton::clicked, this,
            [this] { showSeed(QString::number(this->control.reroll())); });
    connect(seed_edit, &QLineEdit::returnPressed, this, [this] {
        bool ok = false;
        // $1F and 0x1F are hexadecimal; a 0 in front of a number is only a 0 (not octal).
        auto text = seed_edit->text().trimmed();
        bool hex = text.startsWith('$') || text.startsWith("0x", Qt::CaseInsensitive);
        auto seed = hex ? text.mid(text.startsWith('$') ? 1 : 2).toULongLong(&ok, 16) : text.toULongLong(&ok, 10);
        if (ok)
            this->control.setSeed(seed);
        else
            showMessage(tr("The seed must be a number. Type digits, or press Re-roll for a new one."), true);
    });

    // The recipe's buttons.
    buttons_box = new QWidget(this);
    buttons_box->setObjectName("buttons_section");
    auto buttons_layout = new QVBoxLayout(buttons_box);
    buttons_layout->setContentsMargins(0, ui::sectionGap(this) / 2, 0, 0);
    buttons_layout->addWidget(ui::heading(tr("Buttons"), buttons_box));
    buttons_bar = new ButtonsBar(buttons_box);
    buttons_bar->onPress = [this](int key) { this->control.pressButton(key); };
    buttons_layout->addWidget(buttons_bar);
    layout->addWidget(buttons_box);

    // The rules: on, name, strength. The rest is in the Workshop.
    rules_box = new QWidget(this);
    rules_box->setObjectName("rules_section");
    auto rules_layout = new QVBoxLayout(rules_box);
    rules_layout->setContentsMargins(0, ui::sectionGap(this) / 2, 0, 0);
    auto rules_head = new QHBoxLayout;
    rules_head->addWidget(ui::heading(tr("Rules"), rules_box));
    rules_head->addStretch(1);
    // Adding a rule needs no Workshop (UX-8); the Recipe page is one click away beside it.
    auto add_rule = button(tr("Rule"), rules_box, "plus");
    add_rule->setObjectName("add_rule");
    add_rule->setToolTip(tr("Add a rule to the recipe: the rule editor opens"));
    connect(add_rule, &QPushButton::clicked, this, [this] { this->actions.addRule(); });
    rules_head->addWidget(add_rule);
    auto recipe_page = new QPushButton(rules_box);
    recipe_page->setObjectName("recipe_page");
    recipe_page->setIcon(ui::icon("external-link"));
    recipe_page->setAutoDefault(false);
    recipe_page->setAccessibleName(tr("Open the Recipe page"));
    recipe_page->setToolTip(tr("The Workshop's Recipe page: every rule in full, duplicating one, and what else "
                               "the recipe keeps"));
    connect(recipe_page, &QPushButton::clicked, this, [followLink] { followLink("recipe"); });
    rules_head->addWidget(recipe_page);
    rules_layout->addLayout(rules_head);
    rules_table = new QTableWidget(0, kColumns, rules_box);
    rules_table->setObjectName("rules");
    rules_table->setHorizontalHeaderLabels({ tr("On"), tr("Rule"), tr("Strength"), QString(), QString(), QString() });
    rules_table->horizontalHeaderItem(kStrength)->setToolTip(tr("How hard each rule hits, times Strength, all rules. Hover a slider to see what it means for that rule."));
    rules_table->verticalHeader()->setVisible(false);
    auto header = rules_table->horizontalHeader();
    header->setSectionResizeMode(kOn, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kName, QHeaderView::Stretch);
    header->setSectionResizeMode(kStrength, QHeaderView::Fixed);
    header->setSectionResizeMode(kRemove, QHeaderView::Fixed);
    header->setSectionResizeMode(kMap, QHeaderView::ResizeToContents);
    header->setSectionResizeMode(kReset, QHeaderView::ResizeToContents);
    header->setHighlightSections(false);
    rules_table->setColumnWidth(kStrength, fontMetrics().horizontalAdvance("100%") + 72);
    rules_table->setColumnWidth(kRemove, ui::rowBinWidth(rules_table));
    rules_table->setTextElideMode(Qt::ElideRight);
    rules_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rules_table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    rules_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    rules_table->setSelectionMode(QAbstractItemView::SingleSelection);
    rules_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    rules_table->setToolTip(tr("Double-click a rule to change it"));
    rules_table->setAccessibleName(tr("Rules"));
    rules_layout->addWidget(rules_table);
    rules_empty = new QLabel(tr("No rules yet: + Rule adds one, or pick a starter above."), rules_box);
    rules_empty->setObjectName("rules_empty");
    rules_empty->setWordWrap(true);
    ui::setTone(rules_empty, ui::Tone::Secondary);
    rules_layout->addWidget(rules_empty);
    // One line each about a trigger the recipe waits for and the game lacks, the crash guard and the ROM.
    auto line = [this, &followLink](const char *name, QLabel *&icon) {
        icon = new QLabel(this);
        icon->setAlignment(Qt::AlignTop);
        auto label = new QLabel(this);
        label->setObjectName(name);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
        connect(label, &QLabel::linkActivated, this, followLink);
        return label;
    };
    auto missing_row = new QHBoxLayout;
    missing_label = line("missing_triggers", missing_icon);
    missing_row->addWidget(missing_icon, 0, Qt::AlignTop);
    missing_row->addWidget(missing_label, 1);
    rules_layout->addLayout(missing_row);
    layout->addWidget(rules_box);
    connect(rules_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
        if (column != kOn && column != kStrength && column != kMap && column != kReset && column != kRemove)
            this->actions.editRule(row);
    });
    connect(rules_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item->column() == kOn)
            this->control.setRuleEnabled(size_t(item->row()), item->checkState() == Qt::Checked);
    });

    layout->addSpacing(ui::sectionGap(this) / 2);
    auto guard_row = new QHBoxLayout;
    guard_label = line("guard_line", guard_icon);
    guard_row->addWidget(guard_icon, 0, Qt::AlignTop);
    guard_row->addWidget(guard_label, 1);
    auto mark = mark_button = button(tr("It Crashed"), this, "history");
    mark->setObjectName("mark_crash");
    mark->setToolTip(tr("For a crash the guard missed: go back about two seconds and blame what changed."));
    auto soft = soft_lock_button = button(tr("It Soft Locked"), this, "lock");
    soft->setObjectName("mark_soft_lock");
    soft->setToolTip(tr("For a game that still draws but no longer answers to the controller: go back about two "
                        "seconds and blame what changed, as It Crashed does."));
    layout->addLayout(guard_row);
    // The two side by side on their own line: beside the guard's words they'd leave the
    // narrow panel no room for the words.
    auto mark_row = new QHBoxLayout;
    mark_row->addWidget(mark);
    mark_row->addWidget(soft);
    mark_row->addStretch(1);
    layout->addLayout(mark_row);
    connect(mark, &QPushButton::clicked, this, [this] { this->control.markCrash(); });
    connect(soft, &QPushButton::clicked, this, [this] { this->control.markSoftLock(); });
    auto rom_row = new QHBoxLayout;
    rom_label = line("rom_line", rom_icon);
    rom_row->addWidget(rom_icon, 0, Qt::AlignTop);
    rom_row->addWidget(rom_label, 1);
    layout->addLayout(rom_row);
    layout->addStretch(1);

    setToggleKey({});
    timer = new QTimer(this);
    timer->setInterval(250);
    connect(timer, &QTimer::timeout, this, &Cockpit::refresh);
    timer->start();
    refresh();
}

void Cockpit::setToggleKey(const QString &key)
{
    toggle_key = key;
    shown_active = -1; // the button's words again
    start_card->setText(tr("<b>Start here.</b> 1. Pick a recipe below: the <i>starters</i> come with the app "
                           "(or make your own with <b>+ Rule</b>). "
                           "2. Press <b>Corrupt</b>%1 and watch the game. 3. <b>Back to Normal</b> undoes "
                           "everything. The <b>?</b> explains the rest.")
                            .arg(key.isEmpty() ? QString() : QString(" (%1)").arg(key)));
}

void Cockpit::setPauseKey(const QString &key)
{
    pause_key = key;
    shown_pause.clear(); // the button's words again
}

void Cockpit::setKeepKey(const QString &key)
{
    keep_key = key;
    shown_keep.clear(); // the button's words again
}

void Cockpit::showMessage(const QString &text, bool error)
{
    message_line->setMessage(text, error ? ui::Tone::Error : ui::Tone::Normal);
    message_line->setToolTip({});
    showing_error = error; // the session's news waits until it fades
    startFade();
}

void Cockpit::startFade()
{
    fade_timer->start(fade_ms);
}

void Cockpit::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange)
        shown_state.clear(); // the bar's colours again
}

void Cockpit::showState(const QString &state, const QString &text)
{
    state_label->setText(text);
    if (state == shown_state)
        return;
    shown_state = state;
    state_label->setProperty("state", state);
    QPalette p = palette();
    if (state == "corrupting")
    {
        p.setColor(QPalette::Window, p.color(QPalette::Highlight));
        p.setColor(QPalette::WindowText, p.color(QPalette::HighlightedText));
    }
    else
    {
        // A tint of the text (or the warning colour) over the window: a bar in any style,
        // light or dark, where the Mac's alternate base is as white as the window.
        auto mix = [](QColor a, QColor b, double t) {
            return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                    a.blueF() + (b.blueF() - a.blueF()) * t);
        };
        QColor window = p.color(QPalette::Window);
        QColor tint = state == "stopped" ? ui::toneColor(ui::Tone::Warning, p) : p.color(QPalette::WindowText);
        p.setColor(QPalette::Window, mix(window, tint, state == "stopped" ? 0.18 : 0.07));
    }
    state_label->setPalette(p);
}

void Cockpit::setLink(QLabel *label, QLabel *icon, const char *icon_name, const QString &page, const QString &text,
                      const QString &where, ui::Tone tone)
{
    // The whole line is the link, in the text's own colour, with a chevron: no word repeated.
    QColor colour = ui::toneColor(tone, palette());
    label->setText(QString("<a href=\"%1\" style=\"color:%2; text-decoration:none\">%3&nbsp;›</a>")
                       .arg(page, colour.name(), text.toHtmlEscaped()));
    label->setAccessibleName(tr("%1: %2").arg(where, text));
    label->setToolTip(tr("Open %1 in the Workshop").arg(where));
    int size = label->fontMetrics().height();
    icon->setPixmap(ui::pixmap(icon_name, colour, size, devicePixelRatioF()));
}

void Cockpit::refresh()
{
    auto status = control.status();

    std::string game_key = status.game_loaded ? status.game.sha256 : "";
    if (game_key != shown_game)
    {
        shown_game = game_key;
        QString title = status.rom_name.empty() ? qs(status.game.title) : qs(status.rom_name);
        game_label->setFullText(status.game_loaded ? title : tr("No game loaded"));
        game_label->setToolTip(status.game_loaded
                                   ? title + "\n" + tr("Its folder in the library: %1")
                                                        .arg(qs(game_folder_name(status.game.title, status.game.sha256)))
                                   : QString());
        refreshRecipes();
    }
    if (status.library_generation != shown_library_generation)
    {
        shown_library_generation = status.library_generation; // someone sharing the library saved one (#62)
        refreshRecipes();
    }
    if (status.recipe_generation != shown_generation || status.rules_generation != shown_rules_generation)
    {
        shown_generation = status.recipe_generation;
        shown_rules_generation = status.rules_generation;
        rebuildRules(status);
    }
    if (status.recipe_generation != shown_choice_generation || status.recipe_path != shown_recipe_path ||
        int(status.blank) != shown_blank)
    {
        shown_choice_generation = status.recipe_generation;
        shown_recipe_path = status.recipe_path;
        shown_blank = int(status.blank);
        syncRecipeChoice(status);
    }
    // An Untitled recipe with nothing in it (#74) is as good as none: the Start card, and
    // nothing to run yet.
    bool usable = status.has_recipe && !status.blank;
    start_card->setVisible(status.game_loaded && !usable);
    surprise_button->setVisible(status.game_loaded && !usable);

    save_button->setEnabled(usable && (status.edited || status.new_moment || status.recipe_path.empty()));
    run_controls->setVisible(usable); // hidden rather than greyed out
    reset_map->setEnabled(usable);
    QStringList resets;
    for (auto &input : status.reset_on)
        if (input.assigned())
            resets << StrengthMapDialog::inputText(input);
    if (int(resets.size()) != shown_resets)
        reset_map->setIcon(resets.isEmpty() ? QIcon() : ui::icon("device-gamepad"));
    shown_resets = int(resets.size());
    reset_map->setToolTip(resets.isEmpty() ? tr("Let a key, a button, the game pad or a trigger do this for you: everything "
                                                "back to normal each time a level loads, say")
                                           : tr("Everything also goes back to normal on: %1").arg(resets.join(", ")));
    reset_check->setVisible(status.rom_at_start); // for the others a start never resets
    reset_check->setChecked(status.reset_at_start);
    new_seed_check->setChecked(status.new_seed);
    mark_button->setVisible(usable);
    soft_lock_button->setVisible(usable);
    chaos_slider->refresh(status.intensity);
    if (status.intensity != all_rules)
    {
        all_rules = status.intensity;
        for (auto slider : rule_sliders)
            slider->redescribe();
    }
    for (size_t i = 0; i < rule_sliders.size() && i < status.rules.size(); i++)
        rule_sliders[i]->refresh(status.rules[i].intensity); // a crash-guard dampen moves it
    {
        // The checkboxes follow the engine too (the guard can turn a rule off).
        QSignalBlocker block(rules_table);
        for (int i = 0; i < rules_table->rowCount() && i < int(status.rules.size()); i++)
            if (auto on = rules_table->item(i, kOn))
                on->setCheckState(status.rules[size_t(i)].enabled ? Qt::Checked : Qt::Unchecked);
    }
    buttons_bar->setButtons(status.buttons);
    buttons_box->setVisible(!status.buttons.empty());
    rules_box->setVisible(status.has_recipe); // a blank one too: + Rule starts it (UX-8)
    rules_empty->setVisible(status.rules.empty());
    // What waits for a trigger the game doesn't have does nothing, and looks broken (UX-26).
    bool missing = status.has_recipe && !status.missing_triggers.empty();
    if (missing)
    {
        QStringList names;
        for (auto &name : status.missing_triggers)
            names << qs(name);
        bool one = names.size() == 1;
        setLink(missing_label, missing_icon, "alert-triangle", "triggers",
                (one ? tr("No trigger called %1 in this game") : tr("No triggers called %1 in this game")).arg(names.join(", ")),
                tr("Triggers"), ui::Tone::Warning);
        missing_label->setToolTip(one ? tr("The recipe waits for it, so that part does nothing. Open Triggers in the "
                                           "Workshop and make one with exactly this name.")
                                      : tr("The recipe waits for them, so those parts do nothing. Open Triggers in the "
                                           "Workshop and make them with exactly these names."));
    }
    missing_label->setVisible(missing);
    missing_icon->setVisible(missing);

    bool on = status.engine.active;
    corrupt_button->setEnabled(usable);
    if (shown_active != int(on) + 2 * int(usable))
    {
        shown_active = int(on) + 2 * int(usable);
        QString key = toggle_key.isEmpty() ? QString() : QString(" (%1)").arg(toggle_key);
        corrupt_button->setText((on ? tr("Stop") : tr("Corrupt")) + key);
        corrupt_button->setIcon(ui::icon(on ? "player-stop" : "bolt"));
        corrupt_button->setDefault(!on && usable); // the obvious next step looks it
        corrupt_button->setToolTip(!usable ? tr("Pick a recipe first, or put something in this one")
                                   : on ? tr("Stop corrupting. What it already changed stays; Back to Normal undoes it.")
                                        : tr("Start the recipe."));
    }
    // Keep This Moment, or Stop Playing (#47); it works corrupting or not.
    keep_button->setVisible(status.game_loaded);
    {
        QString key = keep_key.isEmpty() ? QString() : QString(" (%1)").arg(keep_key);
        QString state = status.moment_playing ? "playing" : status.keep_pending ? "pending" : "ready";
        QString tip = status.moment_playing
                          ? tr("Stop the playback here; the game is yours from this frame. Pressing any button on "
                               "the pad does the same.")
                      : status.keep_seconds >= 1
                          ? tr("Keep the last %1 s: the game from a little before, and every button and change "
                               "since, so it plays back exactly, here or on a friend's machine. It's checked as "
                               "it's kept, and goes to the Workshop's Moments page.")
                                .arg(QLocale().toString(status.keep_seconds, 'f', 0))
                          : tr("Keeps the last 10-20 s of play, once the game has run a moment.");
        if (state + key + tip != shown_keep)
        {
            shown_keep = state + key + tip;
            keep_button->setText(status.moment_playing ? tr("Stop Playing") : tr("Keep This Moment") + key);
            keep_button->setIcon(ui::icon(status.moment_playing ? "player-stop" : "star"));
            keep_button->setToolTip(tip);
        }
        keep_button->setEnabled(status.moment_playing || !status.keep_pending);
        left_button->setVisible(status.game_loaded && status.left_seconds > 0);
        if (status.left_seconds > 0)
        {
            QString secs = QLocale().toString(status.left_seconds, 'f', 0);
            QString what = status.left_recipe.empty() ? tr("the game") : tr("\u201c%1\u201d").arg(qs(status.left_recipe));
            left_button->setText(tr("Keep What You Left (%1 s)").arg(secs));
            left_button->setToolTip(tr("The last %1 s of %2, from before %3. Keeps them on the Workshop's Moments page, as "
                                       "Keep This Moment would have done then. Offered for three minutes of play, or until "
                                       "you leave something else behind. Right after going back, Keep This Moment keeps "
                                       "these too.")
                                        .arg(secs, what, qs(status.left_why)));
            left_button->setEnabled(!status.keep_pending);
        }
    }
    back_button->setEnabled(status.can_go_back || status.engine.active);
    here_button->setEnabled(status.engine.active || status.rom_changed > 0);
    reset_button->setEnabled(on && !status.starting && !status.moment_playing);
    // A rule's own reset: also after Stop, while its changes are still in the game.
    bool changes_in = (on || (status.can_go_back && !status.back_to_normal)) && !status.moment_playing;
    for (size_t i = 0; i < status.rules.size(); i++)
        if (auto reset = qobject_cast<QToolButton *>(rules_table->cellWidget(int(i), kReset)))
            reset->setEnabled(changes_in && revert_suits(status.rules[i].range.target));
    if (!seed_edit->hasFocus())
        showSeed(status.has_recipe ? QString::number(status.engine.seed) : QString());

    // Pause or Play, and the key (UX-18).
    shown_paused = status.game_loaded && status.paused;
    pause_button->setEnabled(status.game_loaded);
    QString key = pause_key.isEmpty() ? QString() : QString(" (%1)").arg(pause_key);
    QString pause_text = (shown_paused ? tr("Play") : tr("Pause")) + key;
    if (pause_text != shown_pause)
    {
        shown_pause = pause_text;
        pause_button->setText(pause_text);
        pause_button->setIcon(ui::icon(shown_paused ? "player-play" : "player-pause"));
        QString does = shown_paused ? tr("Plays the game on from where it is, as Emulation > Run does.")
                                    : tr("Pauses the game where it is, as Emulation > Pause does.");
        pause_button->setToolTip(pause_key.isEmpty()
                                     ? does + " " + tr("No key is set for it: set Pause/Continue in Settings > Shortcuts.")
                                     : does + " " + tr("The key %1 does the same.").arg(pause_key));
    }

    // What's happening, in one bar.
    if (!status.game_loaded)
        showState("idle", tr("Load a game to start"));
    else if (status.paused)
        showState("idle", pause_key.isEmpty() ? tr("Paused · Play starts it") : tr("Paused · Play (%1) starts it").arg(pause_key));
    else if (status.moment_playing)
        showState("normal", tr("Playing a kept moment · %1 of %2 s · any button takes over")
                                .arg(QLocale().toString(status.moment_at, 'f', 1))
                                .arg(QLocale().toString(status.moment_seconds, 'f', 1)));
    else if (!usable)
        showState("idle", tr("Pick a recipe to start"));
    else if (status.starting)
        showState("corrupting", tr("Starting…"));
    else if (on)
    {
        auto seconds = status.engine.frame / 60;
        showState("corrupting", tr("Corrupting · %1:%2 · %3")
                                    .arg(seconds / 60)
                                    .arg(seconds % 60, 2, 10, QChar('0'))
                                    .arg(plural(status.engine.firings, tr("1 change"), tr("%1 changes"))));
    }
    else if (status.normal_here)
        showState("normal", tr("Not corrupting · ROM clean, playing on from here"));
    else if (status.back_to_normal)
        showState("normal", tr("Not corrupting · back to normal"));
    else if (status.can_go_back)
        showState("stopped", tr("Stopped · its changes stay until Back to Normal"));
    else
        showState("idle", tr("Ready · press Corrupt to start"));

    QString moment; // starting from a saved moment is news (the message line), not a note
    if (status.has_recipe && on && status.new_moment)
        moment = tr("This run starts from a new moment: Save keeps it, so the run can be replayed.");
    moment_note->setText(moment);
    moment_note->setVisible(!moment.isEmpty());

    // The crash guard, in one line.
    QString guard;
    if (!status.detection_enabled)
        guard = tr("Crash guard off: crashes aren't caught");
    else if (status.crashes == 0)
        guard = tr("Crash guard on · no crashes yet");
    else
        guard = tr("Crash guard on · %1").arg(plural(status.crashes, tr("1 crash caught"), tr("%1 crashes caught")));
    setLink(guard_label, guard_icon, "shield", "safety", guard, tr("Safety"),
            status.detection_enabled ? ui::Tone::Normal : ui::Tone::Warning);
    if (!status.last_crash.empty())
        guard_label->setToolTip(tr("Last: %1").arg(qs(status.last_crash)));

    // The ROM, in one line.
    QStringList rom;
    if (status.game_loaded)
    {
        rom << (status.rom_changed == 0 ? tr("ROM clean")
                                        : tr("ROM: %1").arg(plural(status.rom_changed, tr("1 byte changed"),
                                                                   tr("%1 bytes changed"))));
        if (status.functions_off)
            rom << plural(status.functions_off, tr("1 function off"), tr("%1 functions off"));
        if (status.pins)
            rom << plural(status.pins, tr("1 pinned"), tr("%1 pinned"));
    }
    if (!rom.isEmpty())
        setLink(rom_label, rom_icon, "cpu", "rom", rom.join(" · "), tr("The ROM"), ui::Tone::Normal);
    rom_label->setVisible(!rom.isEmpty());
    rom_icon->setVisible(!rom.isEmpty());

    if (status.message != shown_message && !showing_error)
    {
        shown_message = status.message;
        message_line->setMessage(qs(status.message));
        message_line->setToolTip(qs(status.message_detail));
        startFade();
    }
}

void Cockpit::refreshRecipes()
{
    auto status = control.status();
    auto &entries = actions.refreshEntries();
    QSignalBlocker block(recipe_combo);
    recipe_combo->clear();
    recipe_combo->addItem(tr("Choose a recipe…"), QString("none"));
    recipe_combo->setItemData(0, tr("No recipe: the game runs as it is"), Qt::ToolTipRole);
    for (size_t i = 0; i < entries.size(); i++)
    {
        auto &e = entries[i];
        QString label = qs(e.name);
        if (!e.recipe)
            label += tr("  (broken)");
        else if (e.sha_mismatch)
            label += tr("  (made for another version of this ROM)");
        recipe_combo->addItem(label, QString("mine:%1").arg(i));
        // Its notes, or else what it is (UX-2).
        QString tip = !e.recipe              ? tr("This file can't be read as a recipe")
                      : !e.recipe->notes.empty() ? qs(e.recipe->notes)
                                                 : tr("Your recipe, with %n rule(s)", nullptr, int(e.recipe->rules.size()));
        recipe_combo->setItemData(recipe_combo->count() - 1, tip, Qt::ToolTipRole);
    }
    recipe_combo->insertSeparator(recipe_combo->count());
    auto &starters = actions.starters();
    for (size_t i = 0; i < starters.size(); i++)
    {
        recipe_combo->addItem(tr("Starter: %1").arg(qs(starters[i].recipe.name)), QString("starter:%1").arg(i));
        auto &notes = starters[i].recipe.notes;
        recipe_combo->setItemData(recipe_combo->count() - 1,
                                  notes.empty() ? tr("A starter that comes with the app") : qs(notes), Qt::ToolTipRole);
    }
    syncRecipeChoice(status);
}

void Cockpit::showSeed(const QString &seed)
{
    if (seed_edit->text() == seed)
        return;
    // A fresh seed has up to 20 digits: show its start, not its end (a narrow panel cuts it).
    seed_edit->setText(seed);
    seed_edit->setCursorPosition(0);
}

void Cockpit::syncRecipeChoice(const PanelStatus &status)
{
    QSignalBlocker block(recipe_combo);
    // A recipe that's loaded but isn't in the list (new, or a starter) gets a line of its own.
    for (int i = recipe_combo->count() - 1; i >= 0; i--)
        if (recipe_combo->itemData(i).toString() == "loaded")
            recipe_combo->removeItem(i);
    if (!status.has_recipe || status.blank)
        return recipe_combo->setCurrentIndex(0);
    auto &entries = actions.entries();
    for (size_t i = 0; i < entries.size(); i++)
        if (!status.recipe_path.empty() && entries[i].path == status.recipe_path)
            return recipe_combo->setCurrentIndex(recipe_combo->findData(QString("mine:%1").arg(i)));
    recipe_combo->insertItem(1, (status.untitled ? tr("%1 (not saved)") : tr("%1 (new)")).arg(qs(status.engine.recipe_name)),
                             QString("loaded"));
    recipe_combo->setItemData(1, status.untitled ? tr("The recipe you're making; Save keeps it in your library")
                                                 : tr("The recipe that's loaded; it isn't in your library"),
                              Qt::ToolTipRole);
    recipe_combo->setCurrentIndex(1);
}

void Cockpit::recipeChosen(int index)
{
    auto choice = recipe_combo->itemData(index).toString();
    if (choice.startsWith("mine:") || choice.startsWith("starter:"))
        actions.choose(choice);
    syncRecipeChoice(control.status());
}

void Cockpit::rebuildRules(const PanelStatus &status)
{
    QSignalBlocker block(rules_table);
    rule_sliders.clear(); // the table owns and deletes them
    rules_table->setRowCount(0);
    rules_table->setRowCount(int(status.rules.size()));
    for (int i = 0; i < int(status.rules.size()); i++)
    {
        auto &r = status.rules[size_t(i)];
        auto on = new QTableWidgetItem;
        on->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled);
        on->setCheckState(r.enabled ? Qt::Checked : Qt::Unchecked);
        rules_table->setItem(i, kOn, on);
        auto name = new QTableWidgetItem(qs(r.name));
        // A strength map (UX-19): the icon says the strength moves with inputs; hover says which.
        QStringList inputs;
        for (auto &e : r.strength_map)
            if (e.input.assigned())
                inputs << StrengthMapDialog::inputText(e.input);
        name->setToolTip(qs(describe_rule(r)) +
                         (inputs.isEmpty() ? QString() : "\n" + tr("Its strength moves with: %1").arg(inputs.join(", "))));
        if (!inputs.isEmpty())
            name->setIcon(ui::icon("device-gamepad"));
        rules_table->setItem(i, kName, name);
        auto slider = new IntensitySlider;
        slider->describe = [this, r](double v) {
            auto rule = r;
            rule.intensity = v;
            return qs(describe_strength(rule, all_rules));
        };
        slider->setIntensity(r.intensity);
        slider->setAccessibleName(tr("Strength of %1").arg(qs(r.name)));
        slider->onChanged = [this, i](double v) { control.setRuleIntensity(size_t(i), v); };
        rules_table->setCellWidget(i, kStrength, slider);
        rule_sliders.push_back(slider);
        auto map = new QToolButton(rules_table); // compact: the rule's name keeps its room
        map->setText(tr("Map"));
        map->setObjectName(QString("map_rule_%1").arg(i));
        map->setToolTip(inputs.isEmpty()
                            ? tr("Strength Map: keys, buttons or the game pad that set, raise or lower this rule's strength while you play")
                            : inputs.size() == 1 ? tr("Strength Map: 1 input moves this rule's strength")
                                                 : tr("Strength Map: %1 inputs move this rule's strength").arg(inputs.size()));
        connect(map, &QToolButton::clicked, this, [this, i] { openStrengthMap(i); }, Qt::QueuedConnection);
        rules_table->setCellWidget(i, kMap, map);
        // UX-33: this rule's changes back to normal, and on it goes.
        auto reset = new QToolButton(rules_table);
        reset->setIcon(ui::icon("refresh"));
        reset->setObjectName(QString("reset_rule_%1").arg(i));
        reset->setAccessibleName(tr("Reset what %1 changed").arg(qs(r.name)));
        reset->setToolTip(revert_suits(r.range.target)
                              ? tr("Reset to normal and continue: what \"%1\" has changed goes back, and the rule goes on "
                                   "from there").arg(qs(r.name))
                              : tr("Can't be reset: \"%1\" changes RAM, where putting an old value back can crash the "
                                   "game").arg(qs(r.name)));
        connect(reset, &QToolButton::clicked, this, [this, i] { control.resetRule(size_t(i)); }, Qt::QueuedConnection);
        rules_table->setCellWidget(i, kReset, reset);
        // UX-5: its own bin; the question is RecipeActions'.
        auto bin = ui::rowBin(tr("Remove the rule \"%1\" from the recipe (asks first)").arg(qs(r.name)), rules_table);
        bin->setObjectName(QString("remove_rule_%1").arg(i));
        connect(bin, &QPushButton::clicked, this, [this, i] { actions.removeRule(i); }, Qt::QueuedConnection);
        rules_table->setCellWidget(i, kRemove, bin);
    }
    fitRulesTable();
    rules_table->setVisible(!status.rules.empty());
}

void Cockpit::openStrengthMap(int row)
{
    auto status = control.status();
    if (row < 0 || row >= int(status.rules.size()))
        return;
    if (strength_map)
        strength_map->close();
    auto &rule = status.rules[size_t(row)];
    strength_map = new StrengthMapDialog(qs(rule.name), rule.strength_map, rule.strength_reset,
                                         int(std::lround(rule.intensity * 100)), rule.range.target, this);
    strength_map->setAttribute(Qt::WA_DeleteOnClose);
    strength_map->setTriggers(control.triggers(), status.script_triggers); // Map to a Trigger (#92)
    strength_map->listen = listenForInput;
    strength_map->stopListening = stopListening;
    strength_map->onChanged = [this, row](const std::vector<corrupt::StrengthMapEntry> &map, int reset) {
        auto err = control.setStrengthMap(size_t(row), map, reset);
        if (!err.empty())
            showMessage(qs(err), true);
    };
    strength_map->open(); // over the panel, so the rules can't move under it
}

void Cockpit::openResetInputs()
{
    if (strength_map)
        strength_map->close();
    strength_map = new StrengthMapDialog(control.status().reset_on, this);
    strength_map->setAttribute(Qt::WA_DeleteOnClose);
    strength_map->setTriggers(control.triggers(), control.status().script_triggers);
    strength_map->listen = listenForInput;
    strength_map->stopListening = stopListening;
    strength_map->onInputs = [this](const std::vector<corrupt::MapInput> &inputs) {
        auto err = control.setResetInputs(inputs);
        if (!err.empty())
            showMessage(qs(err), true);
    };
    strength_map->open();
}

StrengthMapDialog *Cockpit::strengthMap() const
{
    return strength_map;
}

void Cockpit::fitRulesTable()
{
    // Exactly as tall as its rows: no blank strip that looks like an empty rule.
    rules_table->resizeRowsToContents();
    int height = rules_table->horizontalHeader()->sizeHint().height() + 2 * rules_table->frameWidth();
    for (int r = 0; r < rules_table->rowCount(); r++)
        height += rules_table->rowHeight(r);
    rules_table->setFixedHeight(height);
}
