#include "CauseRunner.hpp"
#include "ExploreRunner.hpp"

#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>

#include <fstream>
#include <iterator>

CauseRunner::CauseRunner(QObject *parent) : QObject(parent) {}

CauseRunner::~CauseRunner()
{
    changed = nullptr;
    if (process && process->state() != QProcess::NotRunning)
    {
        process->disconnect(this);
        process->kill(); // nothing of its is kept
        process->waitForFinished(2000);
    }
}

QString CauseRunner::start(const std::filesystem::path &rom, const std::filesystem::path &moment,
                           const std::filesystem::path &library, const QString &user)
{
    if (running())
        return tr("It's still working on another moment.");
    QString program = tool.isEmpty() ? ExploreRunner::findTool() : tool;
    if (program.isEmpty())
        return tr("The explorer (snes9x-explore) wasn't found beside the app. Build it with ./build-mac.sh test, "
                  "or set SNES9X_EXPLORE to where it is.");
    if (rom.empty())
        return tr("No game loaded");
    dir = std::make_unique<QTemporaryDir>();
    if (!dir->isValid())
        return tr("There's no room for its answer: %1").arg(dir->errorString());
    tries = changes_left = 0;
    pending.clear();
    last_line.clear();
    err.clear();
    if (process)
        process->deleteLater();
    process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    QStringList args = { QString::fromStdString(rom.string()), QString::fromStdString(moment.string()), "--why", dir->path(),
                         "--user", user };
    if (!library.empty())
        args << "--library" << QString::fromStdString(library.string());
#ifndef _WIN32
    if (QFileInfo("/usr/bin/nice").isExecutable() && tool.isEmpty()) // the game you play comes first
    {
        args = QStringList{ "-n", "10", program } + args;
        program = "/usr/bin/nice";
    }
#endif
    connect(process, &QProcess::readyRead, this, &CauseRunner::readLines);
    connect(process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) { finished(status == QProcess::NormalExit && code == 0); });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
        {
            last_line = process->errorString();
            finished(false);
        }
    });
    asked = moment;
    process->start(program, args);
    if (changed)
        changed();
    return {};
}

void CauseRunner::stop()
{
    if (process && process->state() != QProcess::NotRunning)
        process->terminate();
}

const CauseRunner::Answer *CauseRunner::answer(const std::filesystem::path &moment) const
{
    auto it = answers.find(moment);
    return it == answers.end() ? nullptr : &it->second;
}

void CauseRunner::renamed(const std::filesystem::path &from, const std::filesystem::path &to)
{
    if (from == to)
        return;
    if (auto node = answers.extract(from))
    {
        node.key() = to;
        answers.insert(std::move(node));
    }
    if (asked == from)
        asked = to; // it read the file when it began
}

void CauseRunner::readLines()
{
    pending += process->readAll();
    for (int nl; (nl = int(pending.indexOf('\n'))) >= 0;)
    {
        QString line = QString::fromUtf8(pending.left(nl)).trimmed();
        pending.remove(0, nl + 1);
        auto p = line.split(' ');
        if (p[0] == "progress" && p.size() >= 3)
        {
            tries = p[1].toUInt();
            changes_left = p[2].toUInt();
        }
        else if (!line.isEmpty())
            last_line = line;
    }
    if (changed)
        changed();
}

void CauseRunner::finished(bool ok)
{
    if (asked.empty())
        return;
    readLines();
    auto moment = std::exchange(asked, {});
    std::filesystem::path at = dir->path().toStdString();
    std::ifstream in(at / "why.json", std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()), why;
    auto a = ok ? corrupt::decode_cause(text, why) : std::nullopt;
    if (a)
    {
        answers[moment] = { std::move(*a), at };
        dirs.push_back(std::move(dir)); // the files stay until the app closes
    }
    else
        failed = moment, err = last_line.isEmpty() ? tr("It stopped unexpectedly") : last_line;
    dir.reset();
    if (changed)
        changed();
}
