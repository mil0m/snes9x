#include "crowd/CrowdHub.hpp"
#include "crowd/backend.h"
#include "crowd/twitch_chat.h"

#include <QPointer>
#include <QRandomGenerator>

CrowdHub::CrowdHub(std::unique_ptr<crowd::Game> g, App a, QObject *parent)
    : QObject(parent), game(std::move(g)), app(std::move(a)), director(*game)
{
    clock.start();
    timer.setInterval(200);
    connect(&timer, &QTimer::timeout, this, [this] { tick(); });
    director.on_done = [this](const std::string &what) {
        if (app.said)
            app.said(what);
    };
}

void CrowdHub::start(const std::string &kept)
{
    settings = crowd::settings_from(kept);
    if (crowd::channel_name(settings.channel).empty())
        settings.twitch = false;
    if (!crowd::backend_problem(settings.backend_url).empty())
        settings.backend = false;
    apply();
}

std::string CrowdHub::setViewers(crowd::Settings s)
{
    s = crowd::within_limits(std::move(s));
    std::string problem;
    if (s.twitch && crowd::channel_name(s.channel).empty())
    {
        s.twitch = false;
        problem = s.channel.empty() ? "Type the channel's name first." : "That isn't a channel's name.";
    }
    if (s.backend)
        if (auto wrong = crowd::backend_problem(s.backend_url); !wrong.empty())
        {
            s.backend = false;
            problem = wrong;
        }
    settings = s;
    if (app.keep)
        app.keep(crowd::to_text(settings));
    apply();
    return problem;
}

void CrowdHub::apply()
{
    director.set(settings);
    auto channel = settings.twitch ? crowd::channel_name(settings.channel) : std::string();
    if (channel != twitch_for)
    {
        twitch.reset();
        twitch_for = channel;
        if (!channel.empty())
            openLine(twitch, std::make_unique<crowd::TwitchChat>(channel, 10000 + QRandomGenerator::global()->bounded(90000)));
    }
    auto address = settings.backend ? QString::fromStdString(settings.backend_url).trimmed().toStdString() : std::string();
    if (address != backend_for)
    {
        backend.reset();
        backend_for = address;
        if (!address.empty())
            openLine(backend, std::make_unique<crowd::Backend>(address));
    }
    if (twitch || backend)
        timer.start();
    else
    {
        timer.stop();
        director.pause(true); // nobody is left to wait for
        director.pause(false);
    }
}

void CrowdHub::openLine(std::unique_ptr<CrowdLine> &line, std::unique_ptr<crowd::Protocol> protocol)
{
    line = std::make_unique<CrowdLine>(std::move(protocol));
    QPointer<CrowdLine> l = line.get();
    line->heard = [this, l](const crowd::Message &m) {
        director.hear(m, now(), [l, m](const crowd::Answer &a) {
            if (l) // it may be gone when a command's turn comes
                l->answer(m, a);
        });
    };
    line->entered = [this, l] { l->news(director.news(now())); };
    line->open();
}

void CrowdHub::tick()
{
    director.tick(now());
    auto news = director.news(now());
    if (crowd::same_news(news, told))
        return;
    told = news;
    if (twitch)
        twitch->news(news);
    if (backend)
        backend->news(news);
}

ViewersState CrowdHub::viewers()
{
    ViewersState s;
    s.settings = settings;
    s.paused = director.paused();
    auto look = [](const std::unique_ptr<CrowdLine> &line) {
        return line ? ViewersLine{ line->state() == CrowdLine::State::Ready, line->words().toStdString() } : ViewersLine{};
    };
    s.twitch = look(twitch);
    s.backend = look(backend);
    s.news = director.news(now());
    return s;
}
