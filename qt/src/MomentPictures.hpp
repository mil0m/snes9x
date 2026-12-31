#pragma once
#include <QHash>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QString>

#include <filesystem>
#include <functional>
#include <vector>

class QProcess;

// Six pictures across each kept moment (#122), made by snes9x-explore in the background, one moment
// at a time, and kept in a folder of this computer's own (not the library: anyone's app can make
// them again). Lives on the GUI thread.
class MomentPictures : public QObject
{
  public:
    explicit MomentPictures(QObject *parent = nullptr) : QObject(parent) {}
    ~MomentPictures() override;
    void setTool(const QString &path) { tool = path; } // for the tests
    void setFolder(const QString &path) { folder = path; } // empty (the default): no pictures

    // Makes the ones not there yet, in this order. What was asked for before is forgotten, but the
    // one being made is finished.
    void want(const std::filesystem::path &rom, std::vector<std::filesystem::path> moments);

    QPixmap strip(const std::filesystem::path &moment); // the six side by side; null: not there (yet)
    QPixmap last(const std::filesystem::path &moment);  // how it ended: the last that isn't one colour
    bool making() const { return process != nullptr; }

    std::function<void(const std::filesystem::path &moment)> ready;

  private:
    QString fileFor(const std::filesystem::path &moment) const;
    void next();
    void finished(bool ok);

    QString tool, folder;
    std::filesystem::path rom, now;
    QString now_file;
    std::vector<std::filesystem::path> queue;
    QHash<QString, QPixmap> strips; // by file
    QSet<QString> failed;           // not tried again until the app starts again
    QProcess *process = nullptr;
};
