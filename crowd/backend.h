#pragma once
#include "protocol.h"

namespace crowd
{

// Any other backend: JSON over a WebSocket, described in the viewers plan. It is told what
// became of each message, and the news (buttons, votes) for an overlay or a page of its own.
class Backend : public Protocol
{
  public:
    explicit Backend(std::string address) : address(std::move(address)) {}
    std::string name() const override { return "Your backend"; }
    std::string url() const override { return address; }
    std::vector<std::string> greet() override { return { R"({"app":"snes9x-corruption","hello":1})" }; }
    Heard read(std::string_view text) override;
    bool ready() const override { return true; }
    std::string answer(const Message &m, const Answer &a) override;
    std::string news(const News &n) override;

  private:
    std::string address;
};

} // namespace crowd
