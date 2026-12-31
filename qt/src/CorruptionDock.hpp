#pragma once
#include <QDockWidget>

#include <memory>

#include "WorkshopPage.hpp"

class Cockpit;
class EmuApplication;
class GuideWindow;
class RuleTryer;
class RecipeActions;
class CrowdHub;
class RemoteControl;
class SessionControl;
class Workshop;
struct FunctionSource;
struct MemorySource;
struct SurvivorSource;

// The corruption panel (#63): the cockpit for playing, and the way to the Workshop (one
// window for everything else), the guide and the remote server. The Corruption menu calls
// the actions here.
class CorruptionDock : public QDockWidget
{
    Q_OBJECT

  public:
    CorruptionDock(EmuApplication &app, QWidget *parent);
    ~CorruptionDock() override;

    void openGuide(const QString &section); // a "## heading" of the guide, or empty for the top
    void openWorkshop(WorkshopPage page);
    void openWorkshopAgain(); // on the page it was on when last closed
    RecipeActions &recipeActions() { return *actions; }
    void refreshRecipes();
    void refreshKeys(); // the shortcuts changed: the panel's buttons show the new keys

  private:
    void say(const QString &text, bool error);
    QString toggleKey() const; // the Corrupt/Stop shortcut, or empty
    QString keepKey() const;   // Keep This Moment's (#47), or empty
    QString pauseKey() const;  // Pause/Continue's (UX-18), or empty

    // SNES9X_UI_TOUR=<dir>: screenshots of the cockpit and every Workshop page, for UX work
    // (see docs/corruption/README.md, "Developing").
    void tour(const QString &dir);

    EmuApplication &app;
    RemoteControl *remote = nullptr;
    CrowdHub *crowd = nullptr; // viewers (#54)
    std::unique_ptr<RuleTryer> tryer; // before what points at it
    std::unique_ptr<SessionControl> control;
    std::unique_ptr<RecipeActions> actions;
    std::unique_ptr<FunctionSource> function_source;
    std::unique_ptr<SurvivorSource> survivor_source;
    std::unique_ptr<MemorySource> memory_source;
    Cockpit *cockpit = nullptr;
    Workshop *workshop = nullptr;
    class FindsWindow *worn = nullptr, *one_sum = nullptr; // the Worn CPU windows, once asked for (#138, #140)
    GuideWindow *guide = nullptr;
};
