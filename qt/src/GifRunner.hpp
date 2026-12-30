#pragma once
#include <QObject>
#include <QString>

#include <filesystem>
#include <functional>

class QProcess;

// Asks snes9x-explore for a kept moment as an animated GIF (#100), in a process of its own so the
// game you play goes on. Lives on the GUI thread.
class GifRunner : public QObject
{
  public:
    explicit GifRunner(QObject *parent = nullptr) : QObject(parent) {}
    ~GifRunner() override;
    void setTool(const QString &path) { tool = path; } // for the tests

    // Error or empty. One at a time. `beside`: with the moment without its changes to its left.
    QString start(const std::filesystem::path &rom, const std::filesystem::path &moment, const QString &file, bool beside);
    bool running() const { return !writing.isEmpty(); }

    // The file, and why it isn't there (empty: it is).
    std::function<void(const QString &file, const QString &error)> done;

  private:
    void finished(bool ok);

    QString tool, writing;
    QProcess *process = nullptr;
};
