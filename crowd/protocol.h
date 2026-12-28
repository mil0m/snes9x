#pragma once
#include "types.h"

namespace crowd
{

// What one piece of text from a service meant.
struct Heard
{
    std::vector<Message> messages;
    std::vector<std::string> send; // to answer it with
    bool reconnect = false;        // it is about to hang up
};

// One service: how to greet it, read it and answer it. No network in here: something else
// carries the text (in the app, CrowdLine). A new service is one more of these.
class Protocol
{
  public:
    virtual std::string name() const = 0; // "Twitch chat (#ann)"
    virtual std::string url() const = 0;  // a WebSocket's address
    virtual std::vector<std::string> greet() = 0; // on connecting, each time
    virtual Heard read(std::string_view text) = 0;
    virtual bool ready() const = 0; // it has let us in: viewers are heard
    virtual std::string not_ready() const { return "It hasn't let us in yet."; } // if that takes long
    // Empty when the service isn't told such things.
    virtual std::string answer(const Message &, const Answer &) { return {}; }
    virtual std::string news(const News &) { return {}; }
    virtual ~Protocol() = default;
};

} // namespace crowd
