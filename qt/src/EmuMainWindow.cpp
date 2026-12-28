#include <QTimer>
#include <QMenu>
#include <QMenuBar>
#include <QFileDialog>
#include <QtEvents>
#include <QGuiApplication>

#ifdef Q_OS_WIN
#include <dwmapi.h>
#endif

#include "CheatsDialog.hpp"
#include "CorruptionDock.hpp"
#include "RecipeActions.hpp"
#include "EmuApplication.hpp"
#include "EmuBinding.hpp"
#include "EmuCanvasOpenGL.hpp"
#include "EmuCanvasQt.hpp"
#include "EmuCanvasVulkan.hpp"
#include "EmuMainWindow.hpp"
#include "EmuSettingsWindow.hpp"
#include "UiKit.hpp"

#include <QMessageBox>
#undef KeyPress

static EmuSettingsWindow *g_emu_settings_window = nullptr;

class DefaultBackground
    : public QWidget
{
public:
    explicit DefaultBackground(QWidget *parent)
        : QWidget(parent)
    {
        QPalette p;
        for (auto i = 0; i < QPalette::NColorRoles; i++)
            p.setColor(QPalette::ColorGroup::All, (QPalette::ColorRole)i, Qt::black);
        setPalette(p);
    }

    void paintEvent(QPaintEvent *event) override
    {
        QPainter paint(this);
        QLinearGradient gradient(0.0, 0.0, 0.0, event->rect().toRectF().height());
        gradient.setColorAt(0.0, QColor(0, 0, 128));
        gradient.setColorAt(1.0, QColor(0, 0, 0));

        paint.setBrush(QBrush(gradient));
        paint.drawRect(0, 0, event->rect().width(), event->rect().height());
    }
};

EmuMainWindow::EmuMainWindow(EmuApplication &app)
    : app(app)
{
    createWidgets();
    recreateCanvas();
    setMouseTracking(true);

    app.qtapp->installEventFilter(this);
    mouse_timer.setTimerType(Qt::CoarseTimer);
    mouse_timer.setInterval(1000);
    mouse_timer.callOnTimeout([&] {
        if (cursor_visible && isActivelyDrawing()) {
        if (canvas)
            canvas->setCursor(QCursor(Qt::BlankCursor));
        cursor_visible = false;
        mouse_timer.stop();
        }
    });
}

EmuMainWindow::~EmuMainWindow() = default;

void EmuMainWindow::destroyCanvas()
{
    auto central_widget = centralWidget();
    if (!central_widget)
        return;

    auto widget = (EmuCanvas *)takeCentralWidget();
    widget->deinit();
    delete widget;

    canvas = nullptr;
}

bool EmuMainWindow::createCanvas()
{
#ifdef __APPLE__
    // Only the Qt canvas has a macOS backend so far.
    app.config->display_driver = "qt";
#endif
    if (app.config->display_driver == "vulkan")
    {
        canvas = new EmuCanvasVulkan(app, this);
    }
    else if (app.config->display_driver == "opengl")
    {
        canvas = new EmuCanvasOpenGL(app, this);
    }
    else
    {
        app.config->display_driver = "qt";
        canvas = new EmuCanvasQt(app, this);
    }

    setCentralWidget(canvas);

    if (QGuiApplication::platformName() == "wayland")
    {
        // Qt 6.10+ has a bug with delayed widget repositioning, causing us to get
        // incorrect coordinates respective to the parent on Wayland.
        // This forces widget reflow.
        auto saved_width = width(), saved_height = height();
        resize(width() + 1, height());
        resize(saved_width, saved_height);
    }

    return true;
}

void EmuMainWindow::recreateCanvas()
{
    if (!canvas)
        return;

    app.suspendThread();
    destroyCanvas();
    createCanvas();

    app.unsuspendThread();
}

void EmuMainWindow::setCoreActionsEnabled(bool enable)
{
    for (auto &a : core_actions)
        a->setEnabled(enable);
}

void EmuMainWindow::createWidgets()
{
    setWindowTitle("Snes9x");
    if (QIcon::hasThemeIcon("snes9x"))
        setWindowIcon(QIcon::fromTheme("snes9x"));
    else
        setWindowIcon(QIcon(":/icons/snes9x.svg"));

#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    DWM_WINDOW_CORNER_PREFERENCE cornerPref = DWMWCP_DONOTROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &cornerPref,
                          sizeof(cornerPref));
#endif

    auto iconset = app.iconPrefix();

    // File menu
    auto file_menu = new QMenu(tr("&File"));
    auto open_item = file_menu->addAction(QIcon(iconset + "open.svg"), tr("&Open File..."));
    connect(open_item, &QAction::triggered, this, [&] {
        openFile();
    });
    // File->Recent Files submenu
    recent_menu = new QMenu("Recent Files");
    file_menu->addMenu(recent_menu);
    populateRecentlyUsed();

    file_menu->addSeparator();

    // File->Load/Save State submenus
    load_state_menu = new QMenu(tr("&Load State"));
    save_state_menu = new QMenu(tr("&Save State"));
    for  (size_t i = 0; i < state_items_size; i++)
    {
        auto action = load_state_menu->addAction(tr("Slot &%1").arg(i));
        connect(action, &QAction::triggered, [&, i] {
            app.loadState(i);
        });
        core_actions.push_back(action);

        action = save_state_menu->addAction(tr("Slot &%1").arg(i));
        connect(action, &QAction::triggered, [&, i] {
            app.saveState(i);
        });
        core_actions.push_back(action);
    }

    load_state_menu->addSeparator();

    auto load_state_file_item = load_state_menu->addAction(QIcon(iconset + "open.svg"), tr("From &File..."));
    connect(load_state_file_item, &QAction::triggered, [&] {
        this->chooseState(false);
    });
    core_actions.push_back(load_state_file_item);

    load_state_menu->addSeparator();

    auto load_state_undo_item = load_state_menu->addAction(QIcon(iconset + "refresh.svg"), tr("&Undo Load State"));
    connect(load_state_undo_item, &QAction::triggered, [&] {
        app.loadUndoState();
    });
    core_actions.push_back(load_state_undo_item);

    file_menu->addMenu(load_state_menu);

    save_state_menu->addSeparator();
    auto save_state_file_item = save_state_menu->addAction(QIcon(iconset + "save.svg"), tr("To &File..."));
    connect(save_state_file_item, &QAction::triggered, [&] {
        this->chooseState(true);
    });
    core_actions.push_back(save_state_file_item);
    file_menu->addMenu(save_state_menu);

    auto exit_item = new QAction(QIcon(iconset + "exit.svg"), tr("E&xit"));
    connect(exit_item, &QAction::triggered, this, [&](bool checked) {
        close();
    });

    file_menu->addAction(exit_item);
    menuBar()->addMenu(file_menu);

    // Emulation Menu
    auto emulation_menu = new QMenu(tr("&Emulation"));

    auto run_item = emulation_menu->addAction(tr("&Run"));
    connect(run_item, &QAction::triggered, [&] {
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(run_item);

    auto pause_item = emulation_menu->addAction(QIcon(iconset + "pause.svg"), tr("&Pause"));
    connect(pause_item, &QAction::triggered, [&] {
        if (!manual_pause)
        {
            manual_pause = true;
            app.pause();
        }
    });
    core_actions.push_back(pause_item);

    emulation_menu->addSeparator();

    auto reset_item = emulation_menu->addAction(QIcon(iconset + "refresh.svg"), tr("Rese&t"));
    connect(reset_item, &QAction::triggered, [&] {
        app.reset();
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(reset_item);

    auto hard_reset_item = emulation_menu->addAction(QIcon(iconset + "reset.svg"), tr("&Hard Reset"));
    connect(hard_reset_item, &QAction::triggered, [&] {
        app.powerCycle();
        if (manual_pause)
        {
            manual_pause = false;
            app.unpause();
        }
    });
    core_actions.push_back(hard_reset_item);

    emulation_menu->addSeparator();

    auto cheats_item = emulation_menu->addAction(tr("&Cheats"));
    connect(cheats_item, &QAction::triggered, [&] {
        if (!cheats_dialog)
            cheats_dialog = std::make_unique<CheatsDialog>(this, &app);
        cheats_dialog->show();
    });
    core_actions.push_back(cheats_item);

    menuBar()->addMenu(emulation_menu);

    corruption_dock = new CorruptionDock(app, this);
    addDockWidget(Qt::RightDockWidgetArea, corruption_dock);
    corruption_dock->setVisible(app.config->corruption_panel_visible);
    auto corruption_menu = new QMenu(tr("&Corruption"));
    auto panel_item = corruption_dock->toggleViewAction();
    panel_item->setText(tr("Show &Panel"));
    corruption_menu->addAction(panel_item);
    auto workshop_item = corruption_menu->addAction(tr("Open &Workshop"));
    connect(workshop_item, &QAction::triggered, [this] { corruption_dock->openWorkshopAgain(); });
    corruption_menu->addSeparator();
    auto recipe_item = [&](const QString &text, std::function<void(RecipeActions &)> act) {
        connect(corruption_menu->addAction(text), &QAction::triggered,
                [this, act] { act(corruption_dock->recipeActions()); });
    };
    recipe_item(tr("&New Recipe"), [](RecipeActions &a) { a.newRecipe(); });
    recipe_item(tr("Save Recipe &As…"), [](RecipeActions &a) { a.saveAs(); });
    recipe_item(tr("&Share Recipe…"), [](RecipeActions &a) { a.share(); });
    recipe_item(tr("&Import a Shared Recipe…"), [](RecipeActions &a) { a.import(); });
    corruption_menu->addSeparator();
    auto page_item = [&](const QString &text, WorkshopPage page) {
        connect(corruption_menu->addAction(text), &QAction::triggered,
                [this, page] { corruption_dock->openWorkshop(page); });
    };
    page_item(tr("The &ROM (Export, Restore Clean)…"), WorkshopPage::Rom);
    page_item(tr("&Library and Remote Control…"), WorkshopPage::Sharing);
    page_item(tr("Kept &Moments…"), WorkshopPage::Moments);
    corruption_menu->addSeparator();
    auto paused_item = corruption_menu->addAction(tr("Start Games &Paused"));
    paused_item->setCheckable(true);
    paused_item->setChecked(app.config->corruption_start_paused);
    paused_item->setToolTip(tr("A game you open waits before its first frame, so you can paint it first. "
                               "Emulation > Run starts it."));
    connect(paused_item, &QAction::toggled, [&](bool on) { app.config->corruption_start_paused = on; });
    corruption_menu->addSeparator();
    auto guide_item = corruption_menu->addAction(tr("&Guide…"));
    connect(guide_item, &QAction::triggered, [this] {
        corruption_dock->setVisible(true);
        corruption_dock->openGuide({});
    });
    connect(panel_item, &QAction::toggled, [&](bool visible) {
        if (!closing && isVisible()) // the window going takes the panel with it: that isn't a choice
            app.config->corruption_panel_visible = visible;
    });
    menuBar()->addMenu(corruption_menu);

    // View Menu
    auto view_menu = new QMenu(tr("&View"));

    // Set Size Menu
    auto set_size_menu = new QMenu(tr("&Set Size"));
    for (size_t i = 1; i <= 10; i++)
    {
        auto string = (i == 10) ? tr("1&0x") : tr("&%1x").arg(i);
        auto item = set_size_menu->addAction(string);
        connect(item, &QAction::triggered, this, [&, i](bool checked) {
            resizeToMultiple(i);
        });
    }
    view_menu->addMenu(set_size_menu);

    view_menu->addSeparator();

    auto fullscreen_item = new QAction(QIcon(iconset + "fullscreen.svg"), tr("&Fullscreen"));
    view_menu->addAction(fullscreen_item);
    connect(fullscreen_item, &QAction::triggered, [&](bool checked) {
        toggleFullscreen();
    });

    auto on_top_item = view_menu->addAction(tr("Keep Game on &Top"));
    on_top_item->setCheckable(true);
    on_top_item->setChecked(app.config->main_window_on_top);
    QString on_top_tip = tr("Keeps the game window above other apps' windows, also while you work in another "
                            "app. The Workshop, the guide and dialogs stay above it too.");
    on_top_item->setToolTip(on_top_tip);
    on_top_item->setStatusTip(on_top_tip);
    view_menu->setToolTipsVisible(true);
    connect(on_top_item, &QAction::toggled, this, [this](bool on) {
        app.config->main_window_on_top = on;
        // The change makes the window anew, and a Vulkan or OpenGL canvas draws straight to
        // the old one: such a canvas is made again around it, as a display setting does.
        bool remake = canvas && app.config->display_driver != "qt";
        if (remake)
        {
            app.suspendThread();
            destroyCanvas();
        }
        ui::keepOnTop(this, on); // and the windows it owns
        if (remake)
        {
            createCanvas();
            app.unsuspendThread();
        }
    });

    menuBar()->addMenu(view_menu);

    // Options Menu
    auto options_menu = new QMenu(tr("&Options"));



    std::array<QString, 7> setting_panels = { tr("&General..."),
                                              tr("&Display..."),
                                              tr("&Sound..."),
                                              tr("&Emulation..."),
                                              tr("&Controllers..."),
                                              tr("Shortcu&ts..."),
                                              tr("&Files...") };
    const char *setting_icons[] = { "settings.svg",
                                    "display.svg",
                                    "sound.svg",
                                    "emulation.svg",
                                    "joypad.svg",
                                    "keyboard.svg",
                                    "folders.svg" };

    for (int i = 0; i < setting_panels.size(); i++)
    {
        auto action = options_menu->addAction(QIcon(iconset + setting_icons[i]), setting_panels[i]);
        QObject::connect(action, &QAction::triggered, [&, i] {
            if (!g_emu_settings_window)
                g_emu_settings_window = new EmuSettingsWindow(this, &app);
            g_emu_settings_window->show(i);
        });
    }

    options_menu->addSeparator();
    auto shader_settings_item = new QAction(QIcon(iconset + "shader.svg"), tr("S&hader Settings..."));
    QObject::connect(shader_settings_item, &QAction::triggered, [&] {
        if (canvas)
            canvas->showParametersDialog();
    });
    options_menu->addAction(shader_settings_item);

    menuBar()->addMenu(options_menu);

    setCoreActionsEnabled(false);

    if (app.config->main_window_width != 0 && app.config->main_window_height != 0)
        resize(app.config->main_window_width, app.config->main_window_height);

    setCentralWidget(new DefaultBackground(this));

    // Before the window is first shown, so nothing has to be hidden and shown again.
    if (app.config->main_window_on_top)
        ui::keepOnTop(this, true);
}

void EmuMainWindow::resizeToMultiple(int multiple)
{
    double hidpi_height = 224 / devicePixelRatioF();
    resize((hidpi_height * multiple) * app.config->aspect_ratio_numerator / app.config->aspect_ratio_denominator, (hidpi_height * multiple) + menuBar()->height());
}

void EmuMainWindow::setBypassCompositor(bool bypass)
{
#if !defined(_WIN32) && !defined(__APPLE__)
    if (QGuiApplication::platformName() == "xcb")
    {
        uint32_t value = bypass;
        auto iface = app.qtapp->nativeInterface<QNativeInterface::QX11Application>();
        auto display = iface->display();
        auto xid = winId();
        Atom net_wm_bypass_compositor = XInternAtom(display, "_NET_WM_BYPASS_COMPOSITOR", False);
        XChangeProperty(display, xid, net_wm_bypass_compositor, 6, 32, PropModeReplace, (unsigned char *)&value, 1);
    }
#endif
}

void EmuMainWindow::chooseState(bool save)
{
    app.pause();

    QFileDialog dialog(this, tr("Choose a State File"));

    dialog.setDirectory(QString::fromStdString(app.getStateFolder()));
    dialog.setNameFilters({ tr("Save States (*.sst *.oops *.undo *.0?? *.1?? *.2?? *.3?? *.4?? *.5?? *.6?? *.7?? *.8?? *.9*)"), tr("All Files (*)") });

    if (!save)
        dialog.setFileMode(QFileDialog::ExistingFile);
    else
    {
        dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setAcceptMode(QFileDialog::AcceptSave);
    }

    if (!dialog.exec() || dialog.selectedFiles().empty())
    {
        app.unpause();
        return;
    }

    auto filename = dialog.selectedFiles()[0];

    if (!save)
        app.loadState(filename.toStdString());
    else
        app.saveState(filename.toStdString());

    app.unpause();
}

void EmuMainWindow::openFile()
{
    app.pause();
    QFileDialog dialog(this, tr("Open a ROM File"));
    dialog.setFileMode(QFileDialog::ExistingFile);
    dialog.setDirectory(QString::fromStdString(app.config->last_rom_folder));
    dialog.setNameFilters({ tr("ROM Files (*.sfc *.smc *.bin *.fig *.msu *.zip)"), tr("All Files (*)") });

    if (!dialog.exec() || dialog.selectedFiles().empty())
    {
        app.unpause();
        return;
    }

    auto filename = dialog.selectedFiles()[0];
    app.config->last_rom_folder = dialog.directory().canonicalPath().toStdString();

    app.unpause(); // first: the game may be told to start paused
    openFile(filename.toStdString());
}

bool EmuMainWindow::openFile(const std::string &filename)
{
    if (!keepUnsaved(tr("Open another game")))
        return false;
    if (app.openFile(filename))
    {
        auto &ru = app.config->recently_used;
        auto it = std::ranges::find(ru, filename);
        if (it != ru.end())
            ru.erase(it);
        ru.insert(ru.begin(), filename);
        populateRecentlyUsed();
        setCoreActionsEnabled(true);
        if (!isFullScreen() && app.config->fullscreen_on_open)
            toggleFullscreen();

        if (!canvas)
            if (!createCanvas())
                return false;

        QApplication::sync();
        app.startGame();
        // Before its first frame: paint and apply first, then Emulation > Run (#66). A game
        // opened while the last one was paused runs, unless games start paused.
        setPaused(app.config->corruption_start_paused);
        mouse_timer.start();
        return true;
    }
    return false;
}


void EmuMainWindow::populateRecentlyUsed()
{
    recent_menu->clear();

    if (app.config->recently_used.empty())
    {
        auto action = recent_menu->addAction(tr("No recent files"));
        action->setDisabled(true);
        return;
    }

    while (app.config->recently_used.size() > 10)
        app.config->recently_used.pop_back();

    for (int i = 0; i < app.config->recently_used.size(); i++)
    {
        auto &string = app.config->recently_used[i];
        auto action = recent_menu->addAction(QString("&%1: %2")
            .arg(i)
            .arg(QDir::toNativeSeparators(QString::fromStdString(string))));
        connect(action, &QAction::triggered, [&, string] {
            openFile(string);
        });
    }

    recent_menu->addSeparator();
    auto action = recent_menu->addAction(tr("Clear Recent Files"));
    connect(action, &QAction::triggered, [&] {
        app.config->recently_used.clear();
        populateRecentlyUsed();
    });
}

#undef KeyPress
#undef KeyRelease
bool EmuMainWindow::event(QEvent *event)
{
    switch (event->type())
    {
    case QEvent::Close:
        if (!keepUnsaved(tr("Quit")))
        {
            event->ignore();
            return true;
        }
        closing = true;
        app.suspendThread();
        if (isFullScreen())
        {
            toggleFullscreen();
        }
        QGuiApplication::processEvents();
        QGuiApplication::sync();
        app.stopThread();
        if (canvas)
            canvas->deinit();
        QGuiApplication::sync();
        event->accept();
        break;
    case QEvent::Resize:
        if (!isFullScreen() && !isMaximized())
        {
            app.config->main_window_width = ((QResizeEvent *)event)->size().width();
            app.config->main_window_height = ((QResizeEvent *)event)->size().height();
        }
        break;
    case QEvent::WindowActivate:
        if (focus_pause)
        {
            focus_pause = false;
            app.unpause();
        }
        break;
    case QEvent::WindowDeactivate:
        letGoOfKeys(); // their release goes to another window
        if (mouse_grabbed)
            toggleMouseGrab();
        if (app.config->pause_emulation_when_unfocused && !focus_pause)
        {
            focus_pause = true;
            app.pause();
        }
        break;
    case QEvent::WindowStateChange:
    {
        auto scevent = (QWindowStateChangeEvent *)event;
        if (!(scevent->oldState() & Qt::WindowMinimized) && windowState() & Qt::WindowMinimized)
        {
            minimized_pause = true;
            app.pause();
        }
        else if (minimized_pause && !(windowState() & Qt::WindowMinimized))
        {
            minimized_pause = false;
            app.unpause();
        }

        break;
    }
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    {
        if (!mouse_grabbed)
            break;
        auto mouse_event = (QMouseEvent *)event;
        app.reportMouseButton(mouse_event->button(), event->type() == QEvent::MouseButtonPress);
        break;
    }
    case QEvent::MouseMove:
        if (mouse_grabbed)
        {
            auto center = mapToGlobal(rect().center());
            auto pos = QCursor::pos();
            auto delta = pos - center;
            if (delta.x() == 0 && delta.y() == 0)
                break;
            app.reportPointer(delta.x(), delta.y());
            QCursor::setPos(center);
        }
        if (!cursor_visible)
        {
            if (canvas && !mouse_grabbed)
                canvas->setCursor(QCursor(Qt::ArrowCursor));
            cursor_visible = true;
            mouse_timer.start();
        }
        break;
    default:
        break;
    }

    return QMainWindow::event(event);
}

void EmuMainWindow::toggleFullscreen()
{
    if (isFullScreen())
    {
        if (app.config->adjust_for_vrr)
        {
            app.config->setVRRConfig(false);
            app.updateSettings();
        }
        setBypassCompositor(false);
        showNormal();
        menuBar()->setVisible(true);
    }
    else
    {
        if (app.config->adjust_for_vrr)
        {
            app.config->setVRRConfig(true);
            app.updateSettings();
        }
        QCursor::setPos(mapToGlobal(rect().center()));
        showFullScreen();
        menuBar()->setVisible(false);
        setBypassCompositor(true);
    }
}

bool EmuMainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == canvas)
    {
        if (event->type() == QEvent::Resize)
        {
            app.emu_thread->runOnThread([&] {
                canvas->resizeEvent((QResizeEvent *)event);
            }, true);
            event->accept();
            return true;
        }
        else if (event->type() == QEvent::Paint)
        {
            app.emu_thread->runOnThread([&] {
                canvas->paintEvent((QPaintEvent *)event);
            }, true);
            event->accept();
            return true;
        }
    }

    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease)
        return false;

    auto key_event = (QKeyEvent *)event;
    bool ours = watched == this || watched == canvas;

    // A key let go is the one that was pressed, whichever window has the keyboard by now (a
    // click in the panel takes it) and whatever modifiers went down since: "Left" let go with
    // Shift held is still Left, or the game would keep walking.
    if (event->type() == QEvent::KeyRelease)
    {
        if (key_event->isAutoRepeat())
            return false;
        auto held = keys_down.find(key_event->key());
        if (held == keys_down.end())
            return false;
        auto binding = held->second;
        keys_down.erase(held);
        bool bound = letGo(binding);
        if (ours && bound)
            event->accept();
        return ours && bound;
    }

    if (!ours && !app.binding_callback)
        return false;

    if (mouse_grabbed && key_event->key() == Qt::Key_Escape && event->type() == QEvent::KeyPress)
    {
        toggleMouseGrab();
        return true;
    }

    if (isFullScreen() && key_event->key() == Qt::Key_Escape && event->type() == QEvent::KeyPress)
    {
        toggleFullscreen();
        return true;
    }

    auto binding = EmuBinding::keyboard(key_event->key(),
                                        key_event->modifiers().testFlag(Qt::ShiftModifier),
                                        key_event->modifiers().testFlag(Qt::AltModifier),
                                        key_event->modifiers().testFlag(Qt::ControlModifier),
                                        key_event->modifiers().testFlag(Qt::MetaModifier));

    if (!app.binding_callback && !key_event->isAutoRepeat())
    {
        keys_down.insert_or_assign(key_event->key(), binding);
        if (app.input_observer)
            app.input_observer(binding, true); // bound or not (UX-19)
    }

    if ((app.isBound(binding) || app.binding_callback) && !key_event->isAutoRepeat())
    {
        app.reportBinding(binding, true);
        event->accept();
        return true;
    }

    return false;
}

// Tells the game (and the strength maps) a key is up; whether it's bound to anything.
bool EmuMainWindow::letGo(const EmuBinding &binding)
{
    if (app.input_observer)
        app.input_observer(binding, false);
    if (!app.isBound(binding))
        return false;
    app.reportBinding(binding, false);
    return true;
}

void EmuMainWindow::letGoOfKeys()
{
    auto held = std::move(keys_down);
    keys_down.clear();
    for (auto &[key, binding] : held)
        letGo(binding);
}

std::vector<std::string> EmuMainWindow::getDisplayDeviceList()
{
    if (!canvas)
        return { "Default" };
    return canvas->getDeviceList();
}

void EmuMainWindow::runUnfocused(bool on)
{
    if (on && focus_pause)
    {
        focus_pause = false;
        app.unpause();
    }
    else if (!on && !focus_pause && !isActiveWindow() && app.config->pause_emulation_when_unfocused)
    {
        focus_pause = true;
        app.pause();
    }
}

void EmuMainWindow::setPaused(bool paused)
{
    if (paused != manual_pause)
        pauseContinue();
}

void EmuMainWindow::keysChanged()
{
    if (corruption_dock)
        corruption_dock->refreshKeys();
}

void EmuMainWindow::pauseContinue()
{
    if (manual_pause)
    {
        manual_pause = false;
        app.unpause();
    }
    else
    {
        manual_pause = true;
        app.pause();
        if (canvas)
            canvas->paintEvent(nullptr);
    }
}

// Unsaved work in the recipe is asked about before the game goes. False: stay.
bool EmuMainWindow::keepUnsaved(const QString &action)
{
    if (!corruption_dock || !app.isCoreActive() || qApp->property("told_to_quit").toBool()) // a signal: nobody to ask
        return true;
    app.pause();
    bool go = corruption_dock->recipeActions().confirmDiscard(action);
    app.unpause();
    return go;
}

bool EmuMainWindow::isActivelyDrawing()
{
    return (!app.isPaused() && app.isCoreActive());
}

void EmuMainWindow::output(uint8_t *buffer, int width, int height, QImage::Format format, int bytes_per_line, double frame_rate)
{
    if (canvas)
        canvas->output(buffer, width, height, format, bytes_per_line, frame_rate);
}

void EmuMainWindow::recreateUIAssets()
{
    app.emu_thread->runOnThread([&] {
        if (canvas)
            canvas->recreateUIAssets();
    }, true);
}

void EmuMainWindow::shaderChanged()
{
    app.emu_thread->runOnThread([&] {
        if (canvas)
            canvas->shaderChanged();
    });
}

void EmuMainWindow::gameChanging()
{
    if (cheats_dialog)
        cheats_dialog->close();
}

void EmuMainWindow::toggleMouseGrab()
{
    mouse_grabbed = !mouse_grabbed;

    if (mouse_grabbed)
    {
        canvas->setCursor(QCursor(Qt::BlankCursor));
        QCursor::setPos(mapToGlobal(rect().center()));
    }
    else
    {
        canvas->setCursor(QCursor(Qt::ArrowCursor));
    }
}