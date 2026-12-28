#pragma once
#include "crowd/settings.h"

#include <string>

// What the Viewers page (#54) sees and does; the hub behind it in the app, a fake in tests.
struct ViewersLine
{
    bool ready = false;
    std::string words; // "Connected."; empty while off
};
struct ViewersState
{
    crowd::Settings settings;
    bool paused = false;
    ViewersLine twitch, backend;
    crowd::News news;
    bool on() const { return settings.twitch || settings.backend; }
};

class ViewersControl
{
  public:
    virtual ViewersState viewers() = 0;
    // Keeps and applies them. Why a service can't be turned on, or empty; it is then left off.
    virtual std::string setViewers(crowd::Settings settings) = 0;
    virtual void pauseViewers(bool on) = 0;
    virtual ~ViewersControl() = default;
};
