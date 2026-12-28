#pragma once
#include "crowd/protocol.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QWebSocket>

#include <functional>
#include <memory>

// One connection to a service viewers speak through (#54): a WebSocket that carries what a
// crowd::Protocol says and reads. The app connects out; nothing listens. It comes back by
// itself when the line drops, waiting longer each time. Lives on the GUI thread.
class CrowdLine : public QObject
{
  public:
    enum class State
    {
        Connecting,
        Entering, // connected, not let in yet
        Ready,
        Waiting, // dropped: again in a while
    };
    struct Times // milliseconds
    {
        int retry = 1000, longest_retry = 60000; // doubled each time in between
        int settled = 30000;                     // up this long, the waits start over
        int ping = 60000, silence = 150000;      // nothing heard for so long: the line is dead
        int entering = 10000;                    // not let in by then: say so
    };

    explicit CrowdLine(std::unique_ptr<crowd::Protocol> protocol, QObject *parent = nullptr);
    CrowdLine(std::unique_ptr<crowd::Protocol> protocol, Times times, QObject *parent = nullptr);
    ~CrowdLine() override;

    void open();
    void answer(const crowd::Message &m, const crowd::Answer &a);
    void news(const crowd::News &n);

    std::string name() const { return protocol->name(); }
    State state() const;
    QString words() const; // the state, for the page

    std::function<void(const crowd::Message &)> heard;
    std::function<void()> entered; // each time it is let in

  private:
    void connected();
    void received(const QString &text);
    void dropped(const QString &why);
    void send(const std::string &text);

    std::unique_ptr<crowd::Protocol> protocol;
    Times times;
    QWebSocket socket;
    QTimer retry, watch;
    QElapsedTimer since_open, since_heard;
    int wait = 0;
    bool up = false, was_ready = false;
    QString trouble;
};
