#include "KnobRunner.hpp"
#include "ExploreRunner.hpp"

#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>

KnobRunner::KnobRunner(QObject *parent) : QObject(parent) {}

KnobRunner::~KnobRunner()
{
    changed = nullptr;
    kill();
}

void KnobRunner::kill()
{
    for (auto &p : working)
        if (p->process->state() != QProcess::NotRunning)
        {
            p->process->disconnect(this);
            p->process->kill();
            p->process->waitForFinished(2000);
        }
    for (auto *list : { &working, &done })
    {
        for (auto &p : *list)
            p->process->deleteLater();
        list->clear();
    }
}

void KnobRunner::clear()
{
    kill();
    all.clear();
    err.clear();
    dir.reset();
    searches++;
    if (changed)
        changed();
}

QString KnobRunner::prepare(std::filesystem::path &moment)
{
    kill();
    all.clear();
    err.clear();
    searches++;
    dir = std::make_unique<QTemporaryDir>();
    if (!dir->isValid())
        return tr("There's no room for what it finds: %1").arg(dir->errorString());
    moment = std::filesystem::path(dir->path().toStdString()) / "moment.s9xmoment";
    return {};
}

QString KnobRunner::start(const std::filesystem::path &rom, const std::filesystem::path &library, const QString &user, int parts)
{
    QString program = tool.isEmpty() ? ExploreRunner::findTool() : tool;
    if (program.isEmpty())
        return tr("The explorer (snes9x-explore) wasn't found beside the app. Build it with ./build-mac.sh test, "
                  "or set SNES9X_EXPLORE to where it is.");
    if (rom.empty() || !dir)
        return tr("No game loaded");
    for (int i = 0; i < parts; i++)
    {
        auto p = std::make_unique<Part>();
        auto *part = p.get();
        part->process = new QProcess(this);
        part->process->setProcessChannelMode(QProcess::MergedChannels);
        QString run = program;
        QStringList args = { QString::fromStdString(rom.string()), dir->path() + "/moment.s9xmoment", "--knobs", dir->path(), "--part",
                             QString("%1/%2").arg(i).arg(parts), "--seconds", "8", "--minutes", "3", "--user", user };
        if (!library.empty())
            args << "--library" << QString::fromStdString(library.string());
#ifndef _WIN32
        if (QFileInfo("/usr/bin/nice").isExecutable() && tool.isEmpty()) // the game you play comes first
        {
            args = QStringList{ "-n", "10", program } + args;
            run = "/usr/bin/nice";
        }
#endif
        connect(part->process, &QProcess::readyRead, this, [this, part] {
            readLines(*part);
            if (changed)
                changed();
        });
        connect(part->process, &QProcess::finished, this,
                [this, part](int code, QProcess::ExitStatus status) { finished(part, status == QProcess::NormalExit && code == 0); });
        connect(part->process, &QProcess::errorOccurred, this, [this, part](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
            {
                part->last_line = part->process->errorString();
                finished(part, false);
            }
        });
        working.push_back(std::move(p));
        part->process->start(run, args);
    }
    if (changed)
        changed();
    return {};
}

void KnobRunner::stop()
{
    for (auto &p : working)
        if (p->process->state() != QProcess::NotRunning)
            p->process->terminate();
}

unsigned KnobRunner::tried() const
{
    unsigned n = 0;
    for (auto *list : { &working, &done })
        for (auto &p : *list)
            n += p->tried;
    return n;
}

unsigned KnobRunner::of() const
{
    unsigned n = 0;
    for (auto *list : { &working, &done })
        for (auto &p : *list)
            n += p->of;
    return n;
}

void KnobRunner::readLines(Part &p)
{
    p.pending += p.process->readAll();
    for (int nl; (nl = int(p.pending.indexOf('\n'))) >= 0;)
    {
        QString line = QString::fromUtf8(p.pending.left(nl)).trimmed();
        p.pending.remove(0, nl + 1);
        if (line.startsWith("progress "))
        {
            auto w = line.split(' ');
            if (w.size() >= 3)
                p.tried = w[1].toUInt(), p.of = w[2].toUInt();
        }
        else if (line.startsWith("knob "))
        {
            if (auto k = corrupt::decode_knob(line.mid(5).toStdString()))
            {
                auto name = QFileInfo(QString::fromStdString(k->picture)).fileName();
                all.push_back({ *k, name.isEmpty() ? QString() : dir->path() + "/" + name });
            }
        }
        else if (!line.isEmpty())
            p.last_line = line;
    }
}

void KnobRunner::finished(Part *p, bool ok)
{
    auto it = std::find_if(working.begin(), working.end(), [&](auto &w) { return w.get() == p; });
    if (it == working.end())
        return;
    readLines(*p);
    if (ok)
        p->tried = std::max(p->tried, std::min(p->of, p->tried + 9)); // it says every tenth
    else if (err.isEmpty())
        err = p->last_line.isEmpty() ? tr("It stopped unexpectedly") : p->last_line;
    done.push_back(std::move(*it));
    working.erase(it);
    if (changed)
        changed();
}
