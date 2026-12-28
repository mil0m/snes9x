#include "crowd/CrowdLine.hpp"

#include <algorithm>

CrowdLine::CrowdLine(std::unique_ptr<crowd::Protocol> protocol, QObject *parent)
    : CrowdLine(std::move(protocol), Times{}, parent)
{
}

CrowdLine::CrowdLine(std::unique_ptr<crowd::Protocol> p, Times times, QObject *parent)
    : QObject(parent), protocol(std::move(p)), times(times), wait(times.retry)
{
    // Chat lines are short; a service that sends more than this isn't one.
    socket.setMaxAllowedIncomingMessageSize(256 * 1024);
    socket.setMaxAllowedIncomingFrameSize(256 * 1024);
    connect(&socket, &QWebSocket::connected, this, [this] { connected(); });
    connect(&socket, &QWebSocket::textMessageReceived, this, [this](const QString &t) { received(t); });
    connect(&socket, &QWebSocket::pong, this, [this] { since_heard.restart(); });
    connect(&socket, &QWebSocket::disconnected, this, [this] { dropped(tr("The connection closed")); });
    connect(&socket, &QWebSocket::errorOccurred, this, [this] { dropped(socket.errorString()); });
    retry.setSingleShot(true);
    connect(&retry, &QTimer::timeout, this, [this] { open(); });
    connect(&watch, &QTimer::timeout, this, [this] {
        if (since_heard.elapsed() > this->times.silence)
            dropped(tr("The line went quiet"));
        else
            socket.ping();
    });
}

CrowdLine::~CrowdLine()
{
    socket.disconnect(this); // closing it below is nobody's news
    socket.abort();
}

void CrowdLine::open()
{
    retry.stop();
    since_open.start();
    socket.open(QUrl(QString::fromStdString(protocol->url())));
}

void CrowdLine::connected()
{
    up = true;
    was_ready = false;
    since_open.restart();
    since_heard.start();
    watch.start(times.ping);
    for (auto &line : protocol->greet())
        send(line);
    if (protocol->ready())
    {
        was_ready = true;
        trouble.clear();
        if (entered)
            entered();
    }
}

void CrowdLine::received(const QString &text)
{
    since_heard.restart();
    auto got = protocol->read(text.toStdString());
    for (auto &line : got.send)
        send(line);
    if (!was_ready && protocol->ready())
    {
        was_ready = true;
        trouble.clear();
        if (entered)
            entered();
    }
    for (auto &m : got.messages)
        if (heard)
            heard(m);
    if (got.reconnect)
        dropped(tr("It asked us to come back"));
}

void CrowdLine::dropped(const QString &why)
{
    if (retry.isActive())
        return; // an error and a close are one drop
    bool settled = up && was_ready && since_open.elapsed() >= times.settled;
    up = was_ready = false;
    watch.stop();
    trouble = why;
    if (settled)
        wait = times.retry;
    retry.start(wait);
    wait = std::min(wait * 2, times.longest_retry);
    socket.abort();
}

void CrowdLine::send(const std::string &text)
{
    if (up && !text.empty())
        socket.sendTextMessage(QString::fromStdString(text));
}

void CrowdLine::answer(const crowd::Message &m, const crowd::Answer &a) { send(protocol->answer(m, a)); }
void CrowdLine::news(const crowd::News &n) { send(protocol->news(n)); }

CrowdLine::State CrowdLine::state() const
{
    if (up)
        return was_ready ? State::Ready : State::Entering;
    return retry.isActive() ? State::Waiting : State::Connecting;
}

QString CrowdLine::words() const
{
    switch (state())
    {
    case State::Ready: return tr("Connected.");
    case State::Entering:
        return since_open.elapsed() > times.entering ? QString::fromStdString(protocol->not_ready()) : tr("Connecting…");
    case State::Connecting: return trouble.isEmpty() ? tr("Connecting…") : tr("%1. Trying again…").arg(trouble);
    case State::Waiting:
        return tr("%1. Trying again in %2 s.").arg(trouble).arg(std::max(1, (retry.remainingTime() + 999) / 1000));
    }
    return {};
}
