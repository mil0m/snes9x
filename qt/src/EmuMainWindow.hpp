#ifndef __EMU_MAIN_WINDOW_HPP
#define __EMU_MAIN_WINDOW_HPP

#include <QMainWindow>
#include <QTimer>
#include "EmuCanvas.hpp"
#include "EmuBinding.hpp"
#include <map>

class EmuApplication;
class CheatsDialog;
class CorruptionDock;

class EmuMainWindow : public QMainWindow
{
  Q_OBJECT

  public Q_SLOTS:
    void output(uint8_t *buffer, int width, int height, QImage::Format format, int bytes_per_line, double frame_rate);

  public:
    EmuMainWindow(EmuApplication &app);
    ~EmuMainWindow();

    void toggleFullscreen();
    bool createCanvas();
    void destroyCanvas();
    void recreateCanvas();
    void setBypassCompositor(bool);
    void setCoreActionsEnabled(bool);
    bool event(QEvent *event) override;
    bool eventFilter(QObject *, QEvent *event) override;
    void resizeToMultiple(int multiple);
    void populateRecentlyUsed();
    void chooseState(bool save);
    void pauseContinue();
    // While a rule is being tried (UX-28) the game runs behind the editor, also when it pauses
    // out of focus otherwise. false: as the setting says again. The manual pause stays.
    void runUnfocused(bool on);
    void setPaused(bool paused); // the manual pause, as Emulation > Pause and Run (the panel's button, UX-18)
    void keysChanged();          // the shortcuts changed: the corruption panel shows the new keys
    bool isActivelyDrawing();
    void openFile();
    bool openFile(const std::string &filename);
    void recreateUIAssets();
    void shaderChanged();
    void gameChanging();
    void toggleMouseGrab();
    std::vector<std::string> getDisplayDeviceList();
    EmuApplication &app;
    EmuCanvas *canvas = nullptr;

  private:
    void idle();
    void createWidgets();
    bool keepUnsaved(const QString &action);
    bool letGo(const EmuBinding &binding);
    void letGoOfKeys(); // the keyboard went to another window

    static const size_t recent_menu_size = 10;
    static const size_t state_items_size = 10;

    std::unique_ptr<CheatsDialog> cheats_dialog;
    CorruptionDock *corruption_dock = nullptr;

    std::map<int, EmuBinding> keys_down; // pressed here and not let go yet, as they were pressed

    bool manual_pause = false;
    bool focus_pause = false;
    bool closing = false;
    bool minimized_pause = false;
    bool mouse_grabbed = false;
    QMenu *load_state_menu;
    QMenu *save_state_menu;
    QMenu *recent_menu;
    QTimer mouse_timer;
    bool cursor_visible = true;
    QAction *shader_settings_item;
    std::vector<QAction *> core_actions;
    std::vector<QAction *> recent_menu_items;
};

#endif