#pragma once
#include <QDialog>

#include <optional>
#include <utility>
#include <vector>

#include "corrupt/chips.h"
#include "corrupt/recipe_json.h"
#include "corrupt/rule.h"

class QCheckBox;
class QComboBox;
class QDialogButtonBox;
class QPushButton;
class QTimer;
class RuleTryer;
namespace ui
{
class StatusLine;
}
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QSpinBox;
class PageStack;

// "wram (work RAM)", "cgram (palette)": a target's name with what it holds.
QString targetLabel(corrupt::Target target);

// What a rule can do, as the editor's What list has it: each op's name and tooltip, in
// groups under headings (Bytes; Areas, like a picture; Code: the ROM only; States: work RAM only). The Memory
// page's + Rule menu offers the same (UX-13).
struct OpGroup
{
    QString heading;
    QString tip;
    std::vector<corrupt::OpType> ops;
};
std::vector<OpGroup> opGroups();
QString opLabel(corrupt::OpType op);
QString opTip(corrupt::OpType op);
// The one memory it works on: the ROM for what changes code, work RAM for state jumps; none: any.
std::optional<corrupt::Target> opMemory(corrupt::OpType op);
// Whether it does anything there.
bool opWorksOn(corrupt::OpType op, corrupt::Target target);

// "64 × 32 at 0x12000, in rows of 64" or "0x12000 to 0x12FFF (4,096 bytes)".
QString placeText(const corrupt::Region &where);
// What each memory holds, for its entry's tooltip (UX-2).
QString targetTip(corrupt::Target target);

// Edits one corruption rule: where (target and range, or a named region), what
// (the op and its settings), when (the trigger) and how much. Every change is
// validated against the game's memory sizes, and OK stays off until the rule is
// valid. It doesn't know the session, so tests can drive it without a game.
class RuleEditor : public QDialog
{
  public:
    RuleEditor(const corrupt::Rule &rule, const corrupt::Regions &regions,
               const corrupt::MemoryAccess &sizes, QWidget *parent = nullptr);

    corrupt::Rule rule() const; // the rule as the form stands
    QString error() const;      // why it isn't valid; empty when it is

    // The recipe's Strength, all rules, so the line under Strength says what the rule
    // really does (#73). 100% when not set.
    void setAllRules(double all_rules);

    // The script engines found in this game (#43), for the script ops' engine choice (#44):
    // each engine's dispatch site (a ROM offset) and how to name it.
    void setScriptEngines(const std::vector<std::pair<uint32_t, QString>> &engines);
    // The same for Jump to another state (#33): each jump a state variable picks for.
    // The words of the game's text, for Change words (#133): how many, and a few of them.
    void setWords(const corrupt::WordsKnown &known);
    void setStateJumps(const std::vector<std::pair<uint32_t, QString>> &jumps);
    // What the game does with each byte of work RAM (#96), a RamKind each; empty: not known yet.
    void setRamKinds(std::vector<uint8_t> kinds);
    // Which bytes do something when they're changed (#114), 1 each; empty: none known yet.
    void setRamShowing(std::vector<uint8_t> showing);

    // The recipe's own areas (UX-14), offered under Where beside the game's named areas. A
    // rule on one is where the area is, and moves when it does.
    void setAreas(const std::vector<corrupt::RecipeArea> &areas);
    // The game's memory triggers (#90), offered under When as "Only while".
    // The game's triggers, and those the recipe's script makes (UX-41).
    void setTriggers(const corrupt::MemoryTriggers &triggers, const std::vector<std::string> &scripted = {});
    // Picks what the rule does, as choosing it in What would (that op's usual settings).
    void setOp(corrupt::OpType op);
    // For a rule made on an area in the Memory page (UX-13): the place is settled, so Where is
    // one line saying which area, and What is only that op's settings.
    void setCompact(bool on);

    // Shows a Try button that fires the rule once in the running game (UX-28); it is told when the
    // editor closes. It must outlive the editor. nullptr: no button.
    void setTryer(RuleTryer *tryer);
    void done(int result) override;

  protected:
    // Fits again once the style has polished everything: the Mac's controls are taller.
    void showEvent(QShowEvent *event) override;

  private:
    struct Built
    {
        corrupt::Rule rule;
        QString error;
    };

    void buildForm();
    void load(const corrupt::Rule &rule);
    Built build() const;
    void refresh();
    void regionChosen();
    void fitToContents();
    void showTryNews();
    RuleTryer *tryer = nullptr;
    bool tried = false;
    QPushButton *try_button = nullptr;
    ui::StatusLine *try_line = nullptr;
    QTimer *try_timer = nullptr; // asks for news while the editor is open after a try

    // The area or named area picked under Where, if one is.
    std::optional<corrupt::Region> chosenPlace() const;

    corrupt::Rule original; // keeps what the form doesn't show (salt)
    // What these fields showed when the rule was filled in: left alone, the rule keeps its own
    // value, which can be finer or further than the field's.
    double kill_back_shown = -1000, follow_times_shown = -1000, levels_shown = -1000, echo_ago_shown = -1000;
    corrupt::Regions regions;
    std::vector<corrupt::RecipeArea> areas;
    QWidget *where_box = nullptr;
    QLabel *where_line = nullptr; // "On title tiles: ..." when compact
    const corrupt::MemoryAccess &sizes;

    QLineEdit *name_edit;
    QComboBox *target_combo;
    QComboBox *region_combo;
    QLabel *place_note; // what the picked chip setting does (#88, #93)
    QWidget *range_fields;
    int region_before = 0; // to step over a heading the way the arrow keys were going
    const corrupt::ChipSetting *chipSetting() const;
    void setRandomRange();
    QLineEdit *first_edit;
    QLineEdit *last_edit;
    QComboBox *shape_combo;
    QSpinBox *rect_row, *rect_width, *rect_height;
    QWidget *rect_fields;
    QComboBox *bits_combo; // which bits of each byte (#90)
    void selectBits(uint8_t bits);

    QComboBox *op_combo;
    QLabel *op_note; // why the op changed when the memory did (#69)
    PageStack *op_pages;
    QSpinBox *add_min, *add_max;
    QCheckBox *add_clamp;
    QSpinBox *random_min, *random_max;
    QLabel *random_words, *fill_words, *freeze_words; // a chip setting's values, said (#93)
    QComboBox *bitflip_mode;
    QSpinBox *bitflip_bits;
    QLineEdit *bitflip_mask;
    QComboBox *swap_mode;
    QLineEdit *swap_a, *swap_b;
    QComboBox *swap_width;
    QComboBox *copy_target;
    QLineEdit *copy_first, *copy_last;
    QSpinBox *copy_length;
    // Follow (#102).
    QFormLayout *follow_form;
    QComboBox *follow_area, *follow_target, *follow_width, *follow_how;
    QLineEdit *follow_at;
    QSpinBox *follow_min, *follow_max, *follow_low, *follow_high;
    QCheckBox *follow_learn;
    QLayout *follow_learn_row;
    QDoubleSpinBox *follow_times;
    QLabel *follow_words;
    QComboBox *freeze_mode;
    QLineEdit *freeze_value;
    QSpinBox *shuffle_window;
    QSpinBox *shift_dx, *shift_dy;
    QCheckBox *shift_wrap;
    QCheckBox *swap_likely;
    QCheckBox *swap_mutual;
    QComboBox *kill_from; // the busiest, any, those that show (#107)
    QDoubleSpinBox *kill_back;
    QLabel *script_none;     // "no engine found yet", on both script pages
    QLabel *nudge_none;
    QComboBox *script_engine; // Swap script commands: which engine
    QComboBox *nudge_engine;  // Nudge script arguments: which engine
    QLabel *words_known;      // Change words: what the game's text is like
    QComboBox *word_how;
    QLineEdit *word_say;
    QLabel *state_none;       // "no state variable found yet"
    QComboBox *state_site;    // Jump to another state: which jump's
    QSpinBox *nudge_min;
    QSpinBox *nudge_max;
    QLineEdit *shift_fill;
    QComboBox *flip_axis;
    QComboBox *levels_curve;
    QDoubleSpinBox *levels_amount;
    QComboBox *filter_kernel;
    QLineEdit *stamp_from;
    QLineEdit *fill_value;
    QDoubleSpinBox *echo_ago;

    QComboBox *when_combo;
    PageStack *when_pages;
    QSpinBox *once_frame, *every_frames, *hotkey, *every_notes, *note_instrument;
    QComboBox *note_voice;
    QDoubleSpinBox *chance;
    QCheckBox *window_enabled;
    QSpinBox *window_start, *window_end;
    QComboBox *while_combo; // a memory trigger as a gate (#90)
    QComboBox *turns_combo; // the one it fires on when that turns (UX-38)
    corrupt::MemoryTriggers triggers;
    std::vector<std::string> scripted; // the script's own
    void fillTriggers(const QString &gate, const QString &turning);

    std::optional<std::array<QString, 4>> filled; // what this window put in the range for an op, and what was there
    QSpinBox *count_spin;
    QComboBox *pick_combo;
    QDoubleSpinBox *intensity_spin;
    QLabel *strength_note;
    double all_rules = 1.0;
    QCheckBox *enabled_check;
    QCheckBox *avoid_check;
    class QLayout *avoid_row;
    QComboBox *test_first_combo;

    class QScrollArea *scroll;
    QWidget *sections;
    QWidget *aim_box;
    QWidget *ram_box; // the aim for work RAM (#96)
    std::vector<std::pair<corrupt::RamKind, QCheckBox *>> kind_checks;
    QLabel *kinds_none;
    std::vector<uint8_t> ram_kinds, ram_showing;
    QCheckBox *showing_check;
    void countKinds(const corrupt::Region &place);
    class QFormLayout *where_form;
    class QFormLayout *how_form = nullptr;
    std::vector<std::pair<int, corrupt::Target>> op_headings; // What's headings for one memory only: row, memory
    int shown_chip = -1; // 1: on a chip, 2: on one of its settings
    int shown_page = -1, shown_when_page = -1;
    QComboBox *role_combo;
    QCheckBox *in_functions;
    QCheckBox *low_risk; // #77
    QComboBox *class_mode;
    std::vector<std::pair<corrupt::OpClass, QCheckBox *>> class_checks;

    QLabel *summary_label;
    QLabel *error_label;
    QLabel *error_icon;
    QDialogButtonBox *buttons;
};
