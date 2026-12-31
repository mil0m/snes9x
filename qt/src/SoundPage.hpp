#pragma once
#include <QWidget>

#include <array>
#include <functional>
#include <vector>

#include "CorruptionControl.hpp"

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QPushButton;
class QSlider;
class QSpinBox;
class QTimer;
class QTableWidget;
class VoiceMeter;
namespace ui
{
class StatusLine;
}

// Sound (#93): the sound chip's settings as a mixing desk. A slider moved is heard at once and
// kept in the recipe; its value is said in words. The eight voices show what they play, and
// Only plays one by itself, to find out which is the bass. Any setting can become a rule, and
// what a rule writes moves the sliders here.
class SoundPage : public QWidget
{
  public:
    explicit SoundPage(CorruptionControl &control, QWidget *parent = nullptr);
    // From the Workshop's timer: what the page says about the game (paused, normal...).
    void refresh(const PanelStatus &status);
    // Several times a second while the page shows: the meters, and the values as they are.
    void look();

    // Make a rule with these in it (the rule editor, then into the recipe).
    std::function<void(const corrupt::Rule &rule)> makeRule;
    // The rule a setting's + starts with: between the game's own value and the one set here, or
    // among the values worth trying when it isn't set.
    static corrupt::Rule ruleFor(uint32_t offset, uint8_t value);
    static corrupt::Rule voiceSwitchRule(int voice); // turns one voice off and on

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override; // a wheel over a slider scrolls the page

  private:
    // One setting with its controls; which of them it has depends on what it is.
    struct Row
    {
        uint32_t offset = 0;
        QLabel *name = nullptr;
        QSlider *slider = nullptr;
        QSpinBox *spin = nullptr;                 // a voice's instrument
        QComboBox *choice = nullptr;              // a few named values
        std::array<QCheckBox *, 8> voices{};      // a bit a voice
        QLabel *value = nullptr;                  // in words
        QPushButton *back = nullptr, *rule = nullptr;
    };
    struct Voice
    {
        VoiceMeter *meter = nullptr;
        QLabel *playing = nullptr;
        QCheckBox *on = nullptr, *only = nullptr;
        QPushButton *back = nullptr, *rule = nullptr;
    };

    QWidget *settings(const QString &title, const std::vector<uint32_t> &offsets);
    QWidget *voices();
    QWidget *orders();
    void showOrders();
    void choose(uint8_t port, uint8_t asked, uint8_t plays);
    void addRow(QGridLayout *grid, int line, uint32_t offset);
    QSlider *slider(uint32_t offset, QWidget *parent);
    void set(uint32_t offset, uint8_t value, bool done);
    void showRow(Row &row, const SoundState &state);
    QPushButton *small(const char *icon, const QString &name, const QString &tip, const QString &object, QWidget *parent);

    CorruptionControl &control;
    std::vector<Row> rows; // by offset where there is one
    std::array<Voice, corrupt::kVoices> voice_rows;
    ui::StatusLine *status_line;
    QLabel *echo_note = nullptr;
    // The sounds the game asks for (#136), and which plays for each.
    QTableWidget *orders_table = nullptr;
    QLabel *orders_note = nullptr;
    QPushButton *orders_mix = nullptr, *orders_back = nullptr;
    std::vector<std::pair<uint8_t, uint8_t>> listed; // port and number of each row
    QPushButton *undo_button, *back_button;
    QWidget *desk; // everything that needs a game
    QTimer *timer;
    SoundState shown;
    uint8_t before_only = 0; // the voices silenced before Only, to put back
    bool filling = false;
    bool dragged = false; // the slider held now has moved
    bool paused = false, normal = false;
    int recipe_sets = 0;
    std::string problem;
};
