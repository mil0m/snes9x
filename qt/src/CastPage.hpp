#pragma once
#include <QWidget>

#include <functional>
#include <vector>

#include "CorruptionControl.hpp"

class QLabel;
class QPushButton;
class QTableWidget;
class QTimer;
namespace ui
{
class StatusLine;
}

// Characters (#104): who is on the screen, found by moving sprites a little, unseen. Each has a
// picture and the places in work RAM it is kept in; one press adds the rules that make it copy
// you, stand still or tremble.
class CastPage : public QWidget
{
  public:
    explicit CastPage(CorruptionControl &control, QWidget *parent = nullptr);
    void refresh(const PanelStatus &status);

    std::function<void(uint32_t first, uint32_t last)> onShowInMemory;
    std::function<void(const corrupt::Rule &)> makeRule; // Follow It…: opens the rule editor on it

  private:
    void show(const CastState &state);
    void fill(const CastState &state);
    void make(corrupt::CastDo what, const QString &done);
    void say(const std::string &error, const QString &done = {});
    int selected() const;

    CorruptionControl &control;
    QTimer *timer; // while it looks, and only then
    QPushButton *look_button;
    ui::StatusLine *count_line, *message;
    QTableWidget *table;
    std::vector<std::pair<QPushButton *, corrupt::CastDo>> doers;
    QPushButton *follow_button, *memory_button;
    std::vector<CastLook> shown;
    unsigned shown_looks = 0;
    bool game_loaded = false;

    enum { kPicture, kWho, kPlaces, kColumns };
};
