#pragma once
#include "corrupt/knobs.h"

#include <QObject>
#include <QString>

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

class QProcess;
class QTemporaryDir;

// Asks snes9x-explore --knobs which of the game's numbers are knobs (#126): a few separate, low-priority
// processes that share the numbers out, told as they're found. Lives on the GUI thread.
class KnobRunner : public QObject
{
  public:
    struct Found
    {
        corrupt::Knob knob;
        QString picture; // the file: turned down, as it is, turned up; may be empty
    };
    explicit KnobRunner(QObject *parent = nullptr);
    ~KnobRunner() override;
    void setTool(const QString &path) { tool = path; } // for the tests

    // Where the moment to look in goes: write it there, then start(). A new search forgets the last one.
    // Error or empty.
    QString prepare(std::filesystem::path &moment);
    QString start(const std::filesystem::path &rom, const std::filesystem::path &library, const QString &user, int parts = 3);
    void stop();
    void clear(); // another game
    bool running() const { return !working.empty(); }
    int search() const { return searches; } // counts them
    unsigned tried() const;
    unsigned of() const;
    const std::vector<Found> &found() const { return all; }
    const QString &error() const { return err; } // why the last one failed

    std::function<void()> changed;

  private:
    struct Part
    {
        QProcess *process = nullptr;
        QByteArray pending;
        QString last_line;
        unsigned tried = 0, of = 0;
    };
    void readLines(Part &p);
    void finished(Part *p, bool ok);
    void kill();

    QString tool;
    std::vector<std::unique_ptr<Part>> working, done;
    std::unique_ptr<QTemporaryDir> dir; // the moment and the pictures, until the next search
    std::vector<Found> all;
    int searches = 0;
    QString err;
};
