#include "TriggerChoices.hpp"

#include <QComboBox>
#include <QObject>
#include <algorithm>

using namespace corrupt;

namespace ui
{

void addTriggers(QComboBox *box, const TriggerList &list, const QString &chosen, const TriggerWords &words)
{
    auto add = [&](const std::string &name, bool negated, const QString &tip, bool missing) {
        QString text = (negated ? words.no : words.yes).arg(QString::fromStdString(name));
        if (missing)
            text = QObject::tr("%1 (this game has no such trigger)").arg(text);
        box->addItem(text, (negated ? "!" : "") + QString::fromStdString(name));
        box->setItemData(box->count() - 1, tip, Qt::ToolTipRole);
    };
    auto own = [&](const std::string &name) { return std::find(list.scripted.begin(), list.scripted.end(), name) != list.scripted.end(); };
    for (auto &name : list.scripted) // first: made for this recipe
    {
        QString what = QObject::tr("the recipe's script has %1 on").arg(QString::fromStdString(name));
        add(name, false, words.yes_tip.arg(what), false);
        add(name, true, words.no_tip.arg(what), false);
    }
    for (auto &[name, t] : list.game)
    {
        if (own(name))
            continue; // the script's goes before the game's
        QString what = QString::fromStdString(describe_memory_trigger(t));
        add(name, false, words.yes_tip.arg(what), false);
        add(name, true, words.no_tip.arg(what), false);
    }
    bool negated = chosen.startsWith('!');
    std::string name = chosen.mid(negated ? 1 : 0).toStdString();
    if (name.empty())
        return;
    if (!list.game.count(name) && !own(name))
        add(name, negated, words.missing_tip, true);
    box->setCurrentIndex(std::max(0, box->findData(chosen)));
}

Gate gateOf(const QComboBox *box)
{
    QString data = box->currentData().toString();
    bool no = data.startsWith('!');
    return { data.mid(no ? 1 : 0).toStdString(), no };
}

QString gateKey(const Gate &gate) { return gate.empty() ? QString() : (gate.opposite ? "!" : "") + QString::fromStdString(gate.trigger); }

QString gateText(const Gate &gate)
{
    return gate.opposite ? QObject::tr("not %1").arg(QString::fromStdString(gate.trigger)) : QString::fromStdString(gate.trigger);
}

} // namespace ui
