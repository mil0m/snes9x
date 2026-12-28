#pragma once
#include "corrupt/remote_api.h"
#include "crowd/types.h"

#include <QElapsedTimer>

#include <functional>

// The one place where viewers (#54) meet the corruption: crowd::Game done through the same
// fixed list of actions as the remote page (#53).
class CrowdGame : public crowd::Game
{
  public:
    CrowdGame(corrupt::remote::Control &control, std::function<corrupt::remote::StatusView()> status,
              std::function<bool()> paused)
        : control(control), status(std::move(status)), paused(std::move(paused))
    {
    }
    crowd::GameView look() override; // asked for every command: at most 10 real looks a second
    std::string perform(const crowd::Action &action) override;

  private:
    corrupt::remote::Control &control;
    std::function<corrupt::remote::StatusView()> status;
    std::function<bool()> paused;
    crowd::GameView seen;
    QElapsedTimer since;
};
