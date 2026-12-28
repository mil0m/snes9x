#pragma once
#include "crowd/CrowdLine.hpp"
#include "crowd/ViewersControl.hpp"
#include "crowd/director.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <functional>
#include <memory>

// Viewers run the corruption (#54): the services that are on, the director that decides, and
// the game. Nothing else in the app knows about any of them. Off, it does nothing at all.
class CrowdHub : public QObject, public ViewersControl
{
  public:
    // `keep`: the settings as one line, for the settings file. `said`: "Ann pressed Swap".
    struct App
    {
        std::function<void(const std::string &)> keep;
        std::function<void(const std::string &)> said;
    };
    CrowdHub(std::unique_ptr<crowd::Game> game, App app, QObject *parent = nullptr);
    void start(const std::string &kept); // with the settings kept last time

    ViewersState viewers() override;
    std::string setViewers(crowd::Settings settings) override;
    void pauseViewers(bool on) override { director.pause(on); }

  private:
    void apply();
    void openLine(std::unique_ptr<CrowdLine> &line, std::unique_ptr<crowd::Protocol> protocol);
    void tick();
    double now() const { return double(clock.elapsed()) / 1000.0; }

    std::unique_ptr<crowd::Game> game;
    App app;
    crowd::Director director;
    crowd::Settings settings;
    std::unique_ptr<CrowdLine> twitch, backend;
    std::string twitch_for, backend_for; // what each line was opened with
    crowd::News told;
    QTimer timer;
    QElapsedTimer clock;
};
