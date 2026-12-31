#include "MomentPictures.hpp"
#include "ExploreRunner.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include <utility>

namespace
{
constexpr int kPictures = 6, kGap = 4; // as snes9x-explore --strip writes them
constexpr qint64 kUnusedDays = 60;

QString text_of(const std::filesystem::path &p) { return QString::fromStdU16String(p.u16string()); }
} // namespace

MomentPictures::~MomentPictures()
{
    if (process)
    {
        process->disconnect(this);
        process->kill(); // the file is written whole at the end, or not at all
        process->waitForFinished(2000);
    }
}

QString MomentPictures::fileFor(const std::filesystem::path &moment) const
{
    // A moment written again (renamed, say) is another one: its pictures are made again.
    QFileInfo info(text_of(moment));
    if (folder.isEmpty() || !info.isFile())
        return {};
    auto key = QString("%1 %2 %3").arg(text_of(moment.parent_path())).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
    return QDir(folder).filePath(QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + ".png");
}

void MomentPictures::want(const std::filesystem::path &of, std::vector<std::filesystem::path> moments)
{
    rom = of;
    queue = std::move(moments);
    if (!process)
        next();
}

void MomentPictures::next()
{
    if (folder.isEmpty() || rom.empty())
        return queue.clear();
    QString program = tool.isEmpty() ? ExploreRunner::findTool() : tool;
    if (program.isEmpty())
        return queue.clear();
    while (!queue.empty())
    {
        now = queue.front();
        queue.erase(queue.begin());
        now_file = fileFor(now);
        if (now_file.isEmpty() || failed.contains(now_file) || QFileInfo::exists(now_file))
            continue;
        if (!QDir().mkpath(folder))
            return queue.clear();
        // Pictures of moments long gone make room.
        for (auto &old : QDir(folder).entryInfoList({ "*.png" }, QDir::Files))
            if (std::max(old.lastModified(), old.lastRead()).daysTo(QDateTime::currentDateTime()) > kUnusedDays)
                QFile::remove(old.filePath());
        QStringList args{ text_of(rom), text_of(now), "--strip", now_file };
        if (QFileInfo("/usr/bin/nice").isExecutable() && tool.isEmpty()) // the game you play comes first
        {
            args = QStringList{ "-n", "10", program } + args;
            program = "/usr/bin/nice";
        }
        process = new QProcess(this);
        process->setProcessChannelMode(QProcess::MergedChannels);
        connect(process, &QProcess::finished, this,
                [this](int code, QProcess::ExitStatus status) { finished(status == QProcess::NormalExit && code == 0); });
        connect(process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart)
                finished(false);
        });
        process->start(program, args);
        return;
    }
}

void MomentPictures::finished(bool ok)
{
    if (!process)
        return;
    std::exchange(process, nullptr)->deleteLater();
    if (!ok || !QFileInfo::exists(now_file))
        failed.insert(now_file);
    else if (ready)
        ready(now);
    if (!process) // `ready` may have asked for more
        next();
}

QPixmap MomentPictures::strip(const std::filesystem::path &moment)
{
    auto file = fileFor(moment);
    if (file.isEmpty())
        return {};
    if (auto it = strips.constFind(file); it != strips.constEnd())
        return *it;
    QPixmap p(file);
    if (!p.isNull())
        strips.insert(file, p);
    return p;
}

QPixmap MomentPictures::last(const std::filesystem::path &moment)
{
    auto p = strip(moment);
    int w = (p.width() - (kPictures - 1) * kGap) / kPictures;
    if (p.isNull() || w <= 0)
        return {};
    // A game that went black at the end says nothing: the last one with something in it.
    for (int i = kPictures - 1; i > 0; i--)
    {
        auto one = p.copy(i * (w + kGap), 0, w, p.height());
        auto few = one.toImage().scaled(16, 14);
        for (int y = 0; y < few.height(); y++)
            for (int x = 0; x < few.width(); x++)
                if (few.pixel(x, y) != few.pixel(0, 0))
                    return one;
    }
    return p.copy((kPictures - 1) * (w + kGap), 0, w, p.height());
}
