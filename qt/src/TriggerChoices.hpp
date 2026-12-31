#pragma once
#include "corrupt/memory_trigger.h"
#include "corrupt/patches.h"

#include <QString>
#include <string>
#include <vector>

class QComboBox;

// The triggers there are to pick from: the game's, and those the recipe's script makes (UX-41).
struct TriggerList
{
    corrupt::MemoryTriggers game;
    std::vector<std::string> scripted;
};

namespace ui
{
// A combo's words for one: "%1" is the trigger's name, in the tips what it says.
struct TriggerWords
{
    QString yes, no, yes_tip, no_tip;
    QString missing_tip; // for one the recipe names and the game doesn't have, which stays listed
};
// Adds each trigger, true and not, the script's first; picks `chosen`. An entry's data is the name,
// "!" before it for not.
void addTriggers(QComboBox *box, const TriggerList &list, const QString &chosen, const TriggerWords &words);
corrupt::Gate gateOf(const QComboBox *box); // what's picked
QString gateKey(const corrupt::Gate &gate);
QString gateText(const corrupt::Gate &gate); // "Airborne", "not Airborne"
} // namespace ui
