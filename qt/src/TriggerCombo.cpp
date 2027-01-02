#include "TriggerCombo.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <algorithm>

using namespace corrupt;

static QString tr(const char *text) { return QCoreApplication::translate("TriggerCombo", text); }

QString TriggerCombo::key(const std::string &name, bool negated)
{
    return name.empty() ? QString() : (negated ? "!" : "") + QString::fromStdString(name);
}

bool TriggerCombo::has(const std::string &name) const
{
    return game.count(name) || std::find(scripted.begin(), scripted.end(), name) != scripted.end();
}

void TriggerCombo::fill(QComboBox *box, const QString &chosen) const
{
    auto add = [&](const std::string &name, bool negated, const QString &tip, bool missing) {
        QString text = (negated ? no : yes).arg(QString::fromStdString(name));
        box->addItem(missing ? tr("%1 (this game has no such trigger)").arg(text) : text, key(name, negated));
        box->setItemData(box->count() - 1, tip, Qt::ToolTipRole);
    };
    for (auto &name : scripted) // first: made for this recipe
    {
        QString what = tr("the recipe's script has %1 on").arg(QString::fromStdString(name));
        add(name, false, yes_tip.arg(what), false);
        add(name, true, no_tip.arg(what), false);
    }
    for (auto &[name, t] : game)
    {
        if (std::find(scripted.begin(), scripted.end(), name) != scripted.end())
            continue; // the script's goes before the game's
        QString what = QString::fromStdString(describe_memory_trigger(t));
        add(name, false, yes_tip.arg(what), false);
        add(name, true, no_tip.arg(what), false);
    }
    if (chosen.isEmpty())
        return;
    if (!has(name(chosen)))
        add(name(chosen), chosen.startsWith('!'),
            tr("The rule names a trigger this game doesn't have: it never fires. Make it on the Triggers page or in "
               "the script, or pick another."),
            true);
    if (int i = box->findData(chosen); i >= 0)
        box->setCurrentIndex(i);
}
