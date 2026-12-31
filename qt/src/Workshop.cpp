#include "Workshop.hpp"

#include <QHideEvent>
#include "ExploreRunner.hpp"
#include "FindPage.hpp"
#include "WritersWindow.hpp"
#include "RecipeActions.hpp"
#include "ScriptPage.hpp"
#include "SoundPage.hpp"
#include "FunctionsPage.hpp"
#include "MemoryViewer.hpp"
#include "SurvivorsPanel.hpp"
#include "TriggersPage.hpp"
#include "CastPage.hpp"
#include "crowd/ViewersPage.hpp"
#include "UiKit.hpp"
#include "WorkshopPages.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>

namespace
{
// A text page at a readable width, left-aligned; the window's spare width stays empty.
QWidget *capped(QWidget *page, QWidget *parent)
{
    auto box = new QWidget(parent);
    auto layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(page, 1);
    layout->addStretch(0);
    page->setMaximumWidth(Workshop::readableWidth(page));
    return box;
}

// A page that can grow taller than the window scrolls; the wide ones (Functions, Memory)
// fill it and scroll inside.
// A scroll area hides its content's minimum width (it would let the window cut a page off
// at the right): it gets the page's, plus room for its scroll bar.
void fitWidth(QScrollArea *scroll, QWidget *page)
{
    scroll->setMinimumWidth(page->minimumSizeHint().width() + scroll->verticalScrollBar()->sizeHint().width());
}

// The Memory page: its picture keeps a usable height and the page scrolls in a short
// window, instead of the view shrinking to a sliver under the sections below it.
QWidget *scrollingTall(QWidget *page, QWidget *parent)
{
    auto scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    // Through a holder: the scroll area asks a page's layout for a height, and one with wrapped
    // text answers with all it would like, so the page scrolled although it fits (UX-32).
    auto holder = new QWidget(scroll);
    auto inside = new QVBoxLayout(holder);
    inside->setContentsMargins(0, 0, 0, 0);
    inside->addWidget(page);
    scroll->setWidget(holder);
    fitWidth(scroll, page);
    return scroll;
}

QWidget *scrolling(QWidget *page, QWidget *parent)
{
    auto scroll = new QScrollArea(parent);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(capped(page, scroll));
    fitWidth(scroll, scroll->widget());
    return scroll;
}

// The sidebar's rows: the icon and name as usual, and the page's note right-aligned in the
// quiet colour (the warning colour for a warning), so names stay where they are.
class NoteDelegate : public QStyledItemDelegate
{
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::paint(painter, option, index);
        QString note = index.data(Workshop::NoteRole).toString();
        if (note.isEmpty())
            return;
        bool selected = option.state & QStyle::State_Selected;
        bool warning = index.data(Workshop::NoteWarningRole).toBool();
        QColor colour = selected  ? option.palette.color(option.state & QStyle::State_Active ? QPalette::Active : QPalette::Inactive,
                                                             QPalette::HighlightedText)
                        : warning ? ui::toneColor(ui::Tone::Warning, option.palette)
                                  : ui::toneColor(ui::Tone::Secondary, option.palette);
        painter->save();
        painter->setPen(colour);
        painter->setFont(option.font);
        QRect r = option.rect.adjusted(0, 0, -10, 0);
        painter->drawText(r, Qt::AlignRight | Qt::AlignVCenter, note);
        painter->restore();
    }
};
} // namespace

int Workshop::readableWidth(const QWidget *page)
{
    return std::max(100 * page->fontMetrics().averageCharWidth(), page->minimumSizeHint().width());
}

Workshop::Workshop(CorruptionControl &control, RecipeActions &actions, FunctionSource &function_source,
                   SurvivorSource &survivor_source, MemorySource &memory_source, QWidget *parent)
    : QWidget(parent, Qt::Window), control(control)
{
    setObjectName("workshop");
    setWindowTitle(tr("Corruption Workshop"));
    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    sidebar = new QListWidget(this);
    sidebar->setObjectName("workshop_pages");
    sidebar->setAccessibleName(tr("Workshop pages"));
    sidebar->setToolTip(tr("The Workshop's pages: pick one to show it"));
    sidebar->setIconSize(QSize(18, 18));
    sidebar->setFrameShape(QFrame::NoFrame);
    struct Entry
    {
        const char *icon;
        QString name;
        QString tip;
    };
    const Entry entries[] = {
        { "list-details", tr("Recipe"), tr("Its rules, what else it keeps, saving and sharing it") },
        { "power", tr("Functions"), tr("The game's functions: turn off, change, protect, name") },
        { "grid-dots", tr("Memory"), tr("Look inside the game's memory, paint it, make rules from it") },
        { "cpu", tr("ROM"), tr("What changed in the game itself, what's learned, survivors and pins") },
        { "shield", tr("Safety"), tr("The crash guard and your game's save backups") },
        { "users", tr("Sharing"), tr("The library and who's in it, and remote control") },
        { "star", tr("Moments"), tr("Kept moments: play them back, rename, share, explore") },
        { "compass", tr("Explored"), tr("What the explorer found from a kept moment: play it, keep it as a recipe") },
        { "search", tr("Find"), tr("Find where the game keeps a number (lives, money), and name the place") },
        { "volume", tr("Sound"), tr("A mixing desk for the game's sound: pitch, echo, voices, and rules from any of them") },
        { "bolt", tr("Triggers"), tr("Names for what the game's memory says (Airborne, Nearly dead), for rules and strengths to follow") },
        { "users", tr("Viewers"), tr("The people watching your stream run the corruption: Twitch chat, votes, who may do what") },
        { "code", tr("Script"), tr("Count, compare and combine triggers: a small script with variables and triggers of its own") },
        { "device-gamepad", tr("Characters"), tr("Who is on the screen: make them copy you, hold still, tremble") },
    };
    int widest = 0;
    for (auto &e : entries)
    {
        auto item = new QListWidgetItem(ui::icon(e.icon), e.name, sidebar);
        item->setToolTip(e.tip);
        widest = std::max(widest, sidebar->fontMetrics().horizontalAdvance(e.name));
    }
    sidebar->setItemDelegate(new NoteDelegate(sidebar));
    // A name and the longest note it can have ("1,234 off", "1 rule · unsaved" is Recipe's).
    int note = std::max(sidebar->fontMetrics().horizontalAdvance(tr("1,234 off")),
                        sidebar->fontMetrics().horizontalAdvance(tr("12 rules · unsaved")) -
                            (widest - sidebar->fontMetrics().horizontalAdvance(tr("Recipe"))));
    sidebar->setFixedWidth(widest + note + 18 + 48);

    // Above the pages: the recipe they change (#74), so it's never a guess whether there is one.
    auto column = new QWidget(this);
    column->setObjectName("sidebar_column");
    column->setBackgroundRole(QPalette::Base); // one surface with the list below
    column->setAutoFillBackground(true);
    auto column_layout = new QVBoxLayout(column);
    column_layout->setContentsMargins(0, 0, 0, 0);
    column_layout->setSpacing(0);
    auto header = new QWidget(column);
    header->setObjectName("recipe_header");
    header->setToolTip(tr("The recipe the Workshop changes. Rules, switches, guards, changes, paint and pins all "
                          "land in it; Save keeps it."));
    auto header_layout = new QVBoxLayout(header);
    header_layout->setContentsMargins(12, 10, 12, 8);
    header_layout->setSpacing(1);
    recipe_name = new QLabel(header);
    recipe_name->setObjectName("workshop_recipe");
    QFont bold = recipe_name->font();
    bold.setBold(true);
    recipe_name->setFont(bold);
    recipe_name->setTextFormat(Qt::PlainText);
    recipe_status = new QLabel(header);
    recipe_status->setObjectName("workshop_recipe_state");
    ui::setTone(recipe_status, ui::Tone::Secondary);
    header_layout->addWidget(recipe_name);
    header_layout->addWidget(recipe_status);
    column_layout->addWidget(header);
    column_layout->addWidget(sidebar, 1);
    column->setFixedWidth(sidebar->width());
    layout->addWidget(column);

    stack = new QStackedWidget(this);
    recipe = new RecipePage(control, actions);
    functions = new FunctionsPage(function_source);
    memory = new MemoryViewer(memory_source);
    rom = new RomPage(control, survivor_source);
    safety = new SafetyPage(control);
    sharing = new SharingPage(control);
    runner = new ExploreRunner(this);
    moments = new MomentsPage(control, runner);
    explored = new ExploredPage(control, *runner);
    stack->addWidget(scrolling(recipe, stack));
    stack->addWidget(functions);
    stack->addWidget(scrollingTall(memory, stack));
    stack->addWidget(capped(rom, stack));
    stack->addWidget(scrolling(safety, stack));
    stack->addWidget(scrolling(sharing, stack));
    stack->addWidget(scrolling(moments, stack));
    find = new FindPage(control);
    stack->addWidget(scrolling(explored, stack));
    stack->addWidget(scrolling(find, stack));
    sound = new SoundPage(control);
    stack->addWidget(scrolling(sound, stack));
    sound->makeRule = [&actions](const corrupt::Rule &rule) { actions.addRule(rule, tr("Add Rule")); };
    triggers = new TriggersPage(control);
    stack->addWidget(scrolling(triggers, stack));
    viewers = new ViewersPage(control.viewers());
    stack->addWidget(scrolling(viewers, stack));
    script = new ScriptPage(control);
    stack->addWidget(scrollingTall(script, stack));
    cast = new CastPage(control);
    stack->addWidget(scrolling(cast, stack));
    text_pages = { recipe, rom, safety, sharing, moments, explored, find, sound, triggers, viewers, cast };
    layout->addWidget(stack, 1);

    functions->onShowInRom = [this](uint32_t first, uint32_t last) {
        showPage(WorkshopPage::Memory);
        memory->showRange(corrupt::Target::ROM, first, last, "functions");
    };
    find->makeRule = [&actions](const corrupt::Rule &rule) { actions.addRule(rule, tr("Add Rule")); };
    cast->makeRule = find->makeRule;
    cast->onShowInMemory = [this](uint32_t first, uint32_t last) {
        showPage(WorkshopPage::Memory);
        memory->showRange(corrupt::Target::WRAM, first, last);
    };
    find->onShowInMemory = [this](uint32_t first, uint32_t last) {
        showPage(WorkshopPage::Memory);
        memory->showRange(corrupt::Target::WRAM, first, last);
    };
    find->onWhoSets = [this, &function_source](uint32_t first, uint32_t last) {
        delete writers_window.data(); // one place at a time
        auto window = new WritersWindow(function_source, first, last, this);
        writers_window = window;
        window->setAttribute(Qt::WA_DeleteOnClose);
        window->show();
    };
    triggers->onShowInMemory = [this](corrupt::Target target, uint32_t first, uint32_t last) {
        showPage(WorkshopPage::Memory);
        memory->showRange(target, first, last);
    };
    connect(sidebar, &QListWidget::currentRowChanged, this, [this](int row) {
        stack->setCurrentIndex(row);
        if (WorkshopPage(row) == WorkshopPage::Rom)
            rom->survivors()->refresh();
        refresh();
    });
    sidebar->setCurrentRow(0);

    timer = new QTimer(this);
    timer->setInterval(500);
    connect(timer, &QTimer::timeout, this, &Workshop::refresh);
    // As wide as its widest page needs (Memory's toolbar), or a page is cut off at the right.
    resize(std::max(1000, minimumSizeHint().width()), 720);
}

WorkshopPage Workshop::page() const
{
    return WorkshopPage(stack->currentIndex());
}

void Workshop::showPage(WorkshopPage page)
{
    sidebar->setCurrentRow(int(page));
    show();
    raise();
    activateWindow();
}

void Workshop::refresh()
{
    auto status = control.status();
    refreshNotes(status);
    switch (page())
    {
    case WorkshopPage::Recipe: recipe->refresh(status); break;
    case WorkshopPage::Rom: rom->refresh(status); break;
    case WorkshopPage::Safety: safety->refresh(status); break;
    case WorkshopPage::Sharing: sharing->refresh(status); break;
    case WorkshopPage::Moments: moments->refresh(status); break;
    case WorkshopPage::Explored: explored->refresh(status); break;
    case WorkshopPage::Find: find->refresh(status); break;
    case WorkshopPage::Sound: sound->refresh(status); break;
    case WorkshopPage::Triggers: triggers->refresh(status); break;
    case WorkshopPage::Viewers: viewers->refresh(); break;
    case WorkshopPage::Script: script->refresh(status); break;
    case WorkshopPage::Cast: cast->refresh(status); break;
    case WorkshopPage::Functions:
    case WorkshopPage::Memory: break; // they keep themselves fresh while shown
    }
}

void Workshop::refreshNotes(const PanelStatus &status)
{
    // The recipe it changes: above the pages, and the window's title with the edited mark.
    QString name = status.has_recipe ? QString::fromStdString(status.engine.recipe_name) : QString();
    recipe_name->setText(name.isEmpty() ? tr("No recipe") : recipe_name->fontMetrics().elidedText(
                                                                 name, Qt::ElideRight, recipe_name->parentWidget()->width() - 24));
    recipe_name->setToolTip(name);
    recipe_status->setText(recipe_state(status));
    setWindowTitle(name.isEmpty() ? tr("Corruption Workshop") : tr("%1[*] — Corruption Workshop").arg(name));
    setWindowModified(status.has_recipe && status.edited && !status.blank);

    if (ticks++ % 10 == 0) // the library's folder is read every five seconds, not every tick
    {
        auto me = control.me();
        others = 0;
        for (auto &p : control.players())
            others += p.who != me;
    }
    auto notes = sidebar_notes(status, others, control.remote().enabled);
    if (runner->state().running) // the explorer runs whichever page is shown
        notes[size_t(WorkshopPage::Explored)].text = tr("exploring");
    if (auto v = control.viewers(); v && v->viewers().on())
        notes[size_t(WorkshopPage::Viewers)].text = v->viewers().paused ? tr("paused") : tr("listening");
    for (size_t i = 0; i < notes.size() && int(i) < sidebar->count(); i++)
    {
        auto item = sidebar->item(int(i));
        if (item->data(NoteRole).toString() == notes[i].text && item->data(NoteWarningRole).toBool() == notes[i].warning)
            continue;
        item->setData(NoteRole, notes[i].text);
        item->setData(NoteWarningRole, notes[i].warning);
        // A screen reader hears the note with the name.
        item->setData(Qt::AccessibleTextRole,
                      notes[i].text.isEmpty() ? item->text() : tr("%1, %2").arg(item->text(), notes[i].text));
    }
}

void Workshop::capPages()
{
    // Again once shown (the Mac's controls are bigger after polish): no page cut off at the right.
    for (auto scroll : stack->findChildren<QScrollArea *>(QString(), Qt::FindDirectChildrenOnly))
        if (scroll->widget())
            fitWidth(scroll, scroll->widget());
    // Again once shown: the Mac's controls are bigger after polish, and a cap below what a
    // page needs would cut it off.
    for (auto page : text_pages)
        page->setMaximumWidth(readableWidth(page));
}

void Workshop::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    capPages();
    refresh();
    timer->start();
}

void Workshop::hideEvent(QHideEvent *event)
{
    timer->stop();
    if (onClosed && !event->spontaneous()) // not when the app is hidden or minimised
        onClosed(page(), size());
    QWidget::hideEvent(event);
}
