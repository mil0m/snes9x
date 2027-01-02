#pragma once
#include "corrupt/memory_trigger.h"

#include <QString>
#include <string>
#include <vector>

class QComboBox;

// Lists the game's memory triggers in a combo box, each one true and not: the rule window's "each
// time it turns" and the Map window's "Only while".
struct TriggerCombo
{
    const corrupt::MemoryTriggers &game;
    const std::vector<std::string> &scripted; // the script's own (UX-41): first, and before a namesake of the game's
    QString yes, no;         // an entry's words, %1 the name
    QString yes_tip, no_tip; // its tooltip, %1 what the trigger reads

    // Data: the name, "!" before it for not.
    static QString key(const std::string &name, bool negated);
    static std::string name(const QString &key) { return key.mid(key.startsWith('!') ? 1 : 0).toStdString(); }

    // Adds them after what the box has, and picks `chosen`. One the game doesn't have stays listed, saying so.
    void fill(QComboBox *box, const QString &chosen) const;
    bool has(const std::string &name) const;
};
