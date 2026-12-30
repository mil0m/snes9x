#include "GifRunner.hpp"
#include "ExploreRunner.hpp"

#include <QProcess>

#include <utility>

GifRunner::~GifRunner()
{
    if (process && process->state() != QProcess::NotRunning)
    {
        process->disconnect(this);
        process->kill(); // the file is written whole at the end, or not at all
        process->waitForFinished(2000);
    }
}

QString GifRunner::start(const std::filesystem::path &rom, const std::filesystem::path &moment, const QString &file, bool beside)
{
    if (running())
        return tr("It's still making another GIF.");
    QString program = tool.isEmpty() ? ExploreRunner::findTool() : tool;
    if (program.isEmpty())
        return tr("The explorer (snes9x-explore) wasn't found beside the app. Build it with ./build-mac.sh test, "
                  "or set SNES9X_EXPLORE to where it is.");
    if (rom.empty())
        return tr("No game loaded");
    if (process)
        process->deleteLater();
    process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    connect(process, &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status) { finished(status == QProcess::NormalExit && code == 0); });
    connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finished(false);
    });
    writing = file;
    process->start(program, { QString::fromStdString(rom.string()), QString::fromStdString(moment.string()),
                              beside ? "--gif-beside" : "--gif", file });
    return {};
}

void GifRunner::finished(bool ok)
{
    if (!running())
        return;
    auto file = std::exchange(writing, {});
    QString error;
    if (!ok)
    {
        auto lines = QString::fromUtf8(process->readAll()).trimmed().split('\n');
        error = lines.back().isEmpty() ? process->errorString() : lines.back();
    }
    if (done)
        done(file, error);
}
