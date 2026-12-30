#pragma once
#include "corrupt/cause.h"

#include <QObject>
#include <QString>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <utility>

class QProcess;
class QTemporaryDir;

// Asks snes9x-explore --why which of a kept moment's changes did it (#98): a separate, low-priority
// process, like the explorer's. Answers are kept until the app closes, in folders of their own with
// the moment and the recipe the answer came with. Lives on the GUI thread.
class CauseRunner : public QObject
{
  public:
    struct Answer
    {
        corrupt::CauseAnswer answer;
        std::filesystem::path dir;
    };
    explicit CauseRunner(QObject *parent = nullptr);
    ~CauseRunner() override;
    void setTool(const QString &path) { tool = path; } // for the tests

    // Error or empty. One at a time.
    QString start(const std::filesystem::path &rom, const std::filesystem::path &moment,
                  const std::filesystem::path &library, const QString &user);
    void stop(); // it answers with what it has so far
    bool running() const { return !asked.empty(); }
    const std::filesystem::path &moment() const { return asked; } // the one it's working on
    unsigned playbacks() const { return tries; }
    unsigned left() const { return changes_left; }
    const Answer *answer(const std::filesystem::path &moment) const;
    // Why the last one failed, once: then it has been said.
    QString takeError(std::filesystem::path &of) { return of = failed, std::exchange(err, {}); }
    void renamed(const std::filesystem::path &from, const std::filesystem::path &to); // its answer goes along

    std::function<void()> changed;

  private:
    void readLines();
    void finished(bool ok);

    QString tool;
    QProcess *process = nullptr;
    std::filesystem::path asked, failed;
    std::unique_ptr<QTemporaryDir> dir; // where the running one writes
    std::vector<std::unique_ptr<QTemporaryDir>> dirs;
    std::map<std::filesystem::path, Answer> answers;
    unsigned tries = 0, changes_left = 0;
    QByteArray pending;
    QString last_line, err;
};
