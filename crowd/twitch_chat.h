#pragma once
#include "protocol.h"

namespace crowd
{

// Twitch chat, read without signing in: its IRC over a WebSocket, by the name anyone may use
// to only read. It can't write in the chat, and there is no key to keep.
class TwitchChat : public Protocol
{
  public:
    // `channel` as channel_name() gives it; `number` makes the reader's name (any will do).
    TwitchChat(std::string channel, unsigned number) : channel(std::move(channel)), number(number) {}
    std::string name() const override { return "Twitch chat (" + channel + ")"; }
    std::string url() const override { return "wss://irc-ws.chat.twitch.tv:443"; }
    std::vector<std::string> greet() override;
    Heard read(std::string_view text) override;
    bool ready() const override { return joined; }
    std::string not_ready() const override { return "Twitch knows no channel named " + channel + ". Is it spelled right?"; }

  private:
    std::string channel;
    unsigned number;
    bool joined = false;
};

} // namespace crowd
